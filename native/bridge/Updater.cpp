#include "Updater.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "../core/Json.h"
#include "../core/Sha256.h"
#include "../core/Update.h"

#pragma comment(lib, "winhttp.lib")

namespace anishape::bridge {
namespace fs = std::filesystem;
using core::Json;

namespace {
std::wstring W(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
std::string Fail(const std::string& m) { return Json::MakeObject().Set("ok", false).Set("error", m).Dump(); }

/// GET `url` (HTTPS, GitHub hosts only; each redirect hop re-validated). Streams the body to `sink`; false + `err` on any problem.
template <class Sink>
bool HttpGet(std::string url, uint64_t maxBytes, Sink&& sink, std::string* err) {
  HINTERNET ses = WinHttpOpen(L"Anishape-Updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) { *err = "network unavailable"; return false; }
  WinHttpSetTimeouts(ses, 15000, 20000, 30000, 60000);
  struct Closer { HINTERNET h; ~Closer() { if (h) WinHttpCloseHandle(h); } } sc{ses};
  for (int hop = 0; hop < 6; ++hop) {
    if (!update::TrustedUrl(url)) { *err = "refused a non-GitHub or non-HTTPS address"; return false; }
    URL_COMPONENTSW uc{sizeof(uc)};
    wchar_t host[256] = {}, path[4096] = {}, extra[4096] = {};  // release assets redirect to a CDN address with a long signed query string
    uc.lpszHostName = host; uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 4095;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4095;
    const std::wstring wurl = W(url);
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { *err = "bad address"; return false; }
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    if (!con) { *err = "cannot connect"; return false; }
    Closer cc{con};
    const std::wstring target = std::wstring(path) + extra;  // path AND query
    HINTERNET req = WinHttpOpenRequest(con, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { *err = "cannot open the request"; return false; }
    Closer cr{req};
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    const wchar_t* hdr = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
    if (!WinHttpSendRequest(req, hdr, (DWORD)-1, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req, nullptr)) { char b[96]; snprintf(b, sizeof b, "no response (offline?) [hop %d, WinHTTP error %lu]", hop, GetLastError()); *err = b; return false; }
    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
      wchar_t loc[4096] = {};
      DWORD ls = sizeof(loc) - sizeof(wchar_t);
      if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &ls, WINHTTP_NO_HEADER_INDEX)) { *err = "redirect without a target"; return false; }
      const int n = WideCharToMultiByte(CP_UTF8, 0, loc, -1, nullptr, 0, nullptr, nullptr);
      std::string next((size_t)(std::max)(n - 1, 0), '\0');
      WideCharToMultiByte(CP_UTF8, 0, loc, -1, next.data(), n, nullptr, nullptr);
      url = next;
      continue;
    }
    if (status != 200) { *err = "server answered HTTP " + std::to_string(status); return false; }
    uint64_t total = 0;
    for (;;) {
      DWORD avail = 0;
      if (!WinHttpQueryDataAvailable(req, &avail)) { *err = "connection lost"; return false; }
      if (avail == 0) return true;
      std::string chunk(avail, '\0');
      DWORD got = 0;
      if (!WinHttpReadData(req, chunk.data(), avail, &got)) { *err = "connection lost"; return false; }
      chunk.resize(got);
      total += got;
      if (total > maxBytes) { *err = "the download is larger than allowed"; return false; }
      if (!sink(chunk.data(), chunk.size())) { *err = "cannot write the download"; return false; }
    }
  }
  *err = "too many redirects";
  return false;
}
}  // namespace

std::string UpdateCheck(const std::string& currentVersion, bool allowPrerelease) {
  std::string feed = "https://api.github.com/repos/shiwamshoryasharma/Anishape/releases?per_page=20";
  char env[512];
  if (const DWORD n = GetEnvironmentVariableA("ANISHAPE_UPDATE_FEED", env, sizeof env); n > 0 && n < sizeof env) feed = env;  // tests / forks; still must be a GitHub https URL
  std::string body, err;
  if (!HttpGet(feed, 4u << 20, [&](const char* p, size_t n) { body.append(p, n); return true; }, &err)) return Fail(err);
  std::string perr;
  const Json releases = Json::Parse(body, &perr);
  if (!perr.empty() || !releases.IsArray()) return Fail("unexpected answer from the release feed");
  update::Candidate c;
  Json out = Json::MakeObject();
  out.Set("ok", true).Set("current", currentVersion);
  if (!update::PickRelease(releases, currentVersion, allowPrerelease, &c)) return out.Set("available", false).Dump();
  return out.Set("available", true).Set("version", c.version).Set("tag", c.tag).Set("name", c.name).Set("notes", c.notes).Set("installerName", c.installerName)
      .Set("installerUrl", c.installerUrl).Set("hashUrl", c.hashUrl).Set("prerelease", c.prerelease).Dump();
}

std::string UpdateDownload(const std::string& installerUrl, const std::string& hashUrl, const std::string& installerName, const std::string& destDir) {
  if (installerName.rfind("Anishape-Setup-", 0) != 0 || installerName.find_first_of("\\/:") != std::string::npos || installerName.size() < 20 || installerName.compare(installerName.size() - 4, 4, ".exe") != 0)
    return Fail("unexpected installer name");
  std::string err, hashText;
  if (!HttpGet(hashUrl, 4096, [&](const char* p, size_t n) { hashText.append(p, n); return true; }, &err)) return Fail("hash file: " + err);
  const std::string expected = update::ParseSha256File(hashText);
  if (expected.empty()) return Fail("the release's .sha256 file is malformed");
  std::error_code ec;
  const fs::path dir = fs::path(std::u8string(destDir.begin(), destDir.end()));
  fs::create_directories(dir, ec);
  if (ec) return Fail("cannot create the update folder");
  const fs::path part = dir / (installerName + ".part"), file = dir / installerName;
  core::Sha256 sha;
  {
    std::ofstream f(part, std::ios::binary | std::ios::trunc);
    if (!f) return Fail("cannot write into the update folder");
    if (!HttpGet(installerUrl, 400ull << 20, [&](const char* p, size_t n) { sha.Update(p, n); f.write(p, (std::streamsize)n); return (bool)f; }, &err)) { f.close(); fs::remove(part, ec); return Fail(err); }
  }
  const std::string actual = sha.HexDigest();
  if (actual != expected) { fs::remove(part, ec); return Fail("SHA-256 mismatch: the download does not match the release's checksum; it was deleted"); }
  fs::remove(file, ec);
  fs::rename(part, file, ec);
  if (ec) return Fail("cannot finish the download");
  const auto p8 = file.u8string();
  return Json::MakeObject().Set("ok", true).Set("path", std::string(p8.begin(), p8.end())).Set("sha256", actual).Dump();
}

std::string UpdateInstall(const std::string& installerPath) {
  const fs::path p{std::u8string(installerPath.begin(), installerPath.end())};
  std::error_code ec;
  const std::string name = p.filename().string();
  if (name.rfind("Anishape-Setup-", 0) != 0 || !fs::is_regular_file(p, ec)) return Fail("not an Anishape installer");
  std::wstring cmd = L"\"" + p.wstring() + L"\" /Q";
  STARTUPINFOW si{sizeof(si)};
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(p.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, p.parent_path().c_str(), &si, &pi)) return Fail("cannot start the installer");
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return Json::MakeObject().Set("ok", true).Dump();
}

}  // namespace anishape::bridge
