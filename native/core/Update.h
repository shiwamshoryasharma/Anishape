// Release-feed logic for the auto-updater (pure, platform-free, unit tested): semantic-version ordering and choosing the newest
// INSTALLABLE release from the GitHub releases API response. A release qualifies only if it carries an installer asset
// (Anishape-Setup-<version>-win-x64.exe) and the matching SHA-256 file. Nothing here touches the network.
#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "Json.h"

namespace anishape::update {

struct Version {
  int major = 0, minor = 0, patch = 0;
  std::vector<std::string> pre;  // pre-release identifiers, e.g. {"alpha","3"}
  bool ok = false;
};

inline Version ParseVersion(std::string s) {
  Version v;
  if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
  const size_t plus = s.find('+');
  if (plus != std::string::npos) s.erase(plus);
  std::string core = s, pre;
  if (const size_t dash = s.find('-'); dash != std::string::npos) { core = s.substr(0, dash); pre = s.substr(dash + 1); }
  int n[3] = {0, 0, 0};
  size_t pos = 0;
  for (int i = 0; i < 3; ++i) {
    if (pos >= core.size() || !std::isdigit((unsigned char)core[pos])) return v;
    size_t end = pos;
    long val = 0;
    while (end < core.size() && std::isdigit((unsigned char)core[end]) && end - pos < 9) val = val * 10 + (core[end++] - '0');
    if (end < core.size() && std::isdigit((unsigned char)core[end])) return v;  // absurdly long number
    n[i] = (int)val;
    pos = end;
    if (i < 2) { if (pos >= core.size() || core[pos] != '.') return v; ++pos; }
  }
  if (pos != core.size()) return v;
  v.major = n[0]; v.minor = n[1]; v.patch = n[2];
  size_t a = 0;
  while (a <= pre.size() && !pre.empty()) {
    const size_t dot = pre.find('.', a);
    v.pre.push_back(pre.substr(a, dot == std::string::npos ? std::string::npos : dot - a));
    if (dot == std::string::npos) break;
    a = dot + 1;
  }
  v.ok = true;
  return v;
}

/// Semantic-versioning precedence: <0, 0, >0. A release without pre-release identifiers outranks any pre-release of the same core.
inline int Compare(const Version& a, const Version& b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  if (a.pre.empty() != b.pre.empty()) return a.pre.empty() ? 1 : -1;
  for (size_t i = 0; i < (std::min)(a.pre.size(), b.pre.size()); ++i) {
    const std::string &x = a.pre[i], &y = b.pre[i];
    const bool xn = !x.empty() && std::all_of(x.begin(), x.end(), [](unsigned char c) { return std::isdigit(c); });
    const bool yn = !y.empty() && std::all_of(y.begin(), y.end(), [](unsigned char c) { return std::isdigit(c); });
    if (xn && yn) { const long xv = std::stol(x), yv = std::stol(y); if (xv != yv) return xv < yv ? -1 : 1; }
    else if (xn != yn) return xn ? -1 : 1;  // numeric identifiers rank below alphanumeric ones
    else if (x != y) return x < y ? -1 : 1;
  }
  if (a.pre.size() != b.pre.size()) return a.pre.size() < b.pre.size() ? -1 : 1;
  return 0;
}

struct Candidate {
  std::string tag, version, name, notes, installerName, installerUrl, hashUrl;
  bool prerelease = false;
};

/// Only https on GitHub hosts is ever contacted or followed.
inline bool TrustedUrl(const std::string& url) {
  static const char* kPrefixes[] = {"https://api.github.com/", "https://github.com/", "https://objects.githubusercontent.com/", "https://release-assets.githubusercontent.com/"};
  for (const char* p : kPrefixes) if (url.rfind(p, 0) == 0) return true;
  return false;
}

/// Newest non-draft release with a higher version than `current` that has BOTH `Anishape-Setup-<ver>-win-x64.exe` and `<that file>.sha256`.
inline bool PickRelease(const core::Json& releases, const std::string& current, bool allowPrerelease, Candidate* out) {
  const Version cur = ParseVersion(current);
  bool found = false;
  Version best;
  for (const auto& r : releases.AsArray()) {
    if (!r.IsObject() || r["draft"].AsBool()) continue;
    if (r["prerelease"].AsBool() && !allowPrerelease) continue;
    const Version v = ParseVersion(r["tag_name"].AsString());
    if (!v.ok || (cur.ok && Compare(v, cur) <= 0) || (found && Compare(v, best) <= 0)) continue;
    Candidate c;
    for (const auto& a : r["assets"].AsArray()) {
      const std::string name = a["name"].AsString(), url = a["browser_download_url"].AsString();
      if (!TrustedUrl(url)) continue;
      if (name.rfind("Anishape-Setup-", 0) == 0 && name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0 && name.find("-win-x64") != std::string::npos) { c.installerName = name; c.installerUrl = url; }
    }
    if (c.installerName.empty()) continue;
    for (const auto& a : r["assets"].AsArray())
      if (a["name"].AsString() == c.installerName + ".sha256" && TrustedUrl(a["browser_download_url"].AsString())) c.hashUrl = a["browser_download_url"].AsString();
    if (c.hashUrl.empty()) continue;  // never offer an installer that cannot be verified
    c.tag = r["tag_name"].AsString();
    c.version = c.tag[0] == 'v' ? c.tag.substr(1) : c.tag;
    c.name = r["name"].AsString();
    c.notes = r["body"].AsString().substr(0, 4000);
    c.prerelease = r["prerelease"].AsBool();
    *out = std::move(c);
    best = v;
    found = true;
  }
  return found;
}

/// Extracts the hash from a `.sha256` file ("<64 hex>  <name>" or just the hash); empty when malformed.
inline std::string ParseSha256File(const std::string& text) {
  size_t i = 0;
  while (i < text.size() && std::isspace((unsigned char)text[i])) ++i;
  if (text.size() < i + 64) return {};
  std::string h = text.substr(i, 64);
  for (char& ch : h) { if (!std::isxdigit((unsigned char)ch)) return {}; ch = (char)std::tolower((unsigned char)ch); }
  return h;
}

}  // namespace anishape::update
