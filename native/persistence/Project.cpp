#include "Project.h"

#include <windows.h>

#include <algorithm>
#include <fstream>
#include <random>

#include "Archive.h"
#include "../core/Sha256.h"

namespace fs = std::filesystem;

namespace anishape::persist {

using core::Document;
using core::Json;

static std::vector<uint8_t> Bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

std::vector<uint8_t> SerializeProject(const Document& doc) {
  Json manifest = Json::MakeObject();
  manifest.Set("format", "anishape").Set("schemaVersion", kSchemaVersion).Set("appVersion", "0.1.0-alpha.5");
  Json assetList = Json::MakeArray();
  std::vector<ArchiveEntry> entries;
  for (const auto& id : doc.ReferencedAssets()) {
    const auto bytes = doc.assets.at(id)->Serialize();
    assetList.Push(Json::MakeObject().Set("id", id).Set("path", "assets/" + id + ".mesh").Set("kind", "mesh").Set("bytes", (uint64_t)bytes.size()));
    entries.push_back({"assets/" + id + ".mesh", bytes});
  }
  Json imageList = Json::MakeArray();
  for (const auto& id : doc.ReferencedImages()) {
    auto it = doc.images.find(id);
    if (it == doc.images.end()) continue;  // a graph may name an image that is gone; the graph still loads and says so when it is used
    imageList.Push(Json::MakeObject().Set("id", id).Set("path", "assets/" + id + ".img").Set("name", it->second->name).Set("width", (uint64_t)it->second->width).Set("height", (uint64_t)it->second->height).Set("bytes", (uint64_t)it->second->bytes.size()));
    entries.push_back({"assets/" + id + ".img", it->second->bytes});
  }
  manifest.Set("images", std::move(imageList));
  manifest.Set("projectId", doc.meta.projectId).Set("name", doc.meta.name).Set("document", "document.json").Set("assets", std::move(assetList));
  manifest.Set("units", Json::MakeObject().Set("length", "m").Set("angle", "rad").Set("mass", "kg").Set("up", "Z").Set("handedness", "right"));
  entries.insert(entries.begin(), {{"manifest.json", Bytes(manifest.Dump())}, {"document.json", Bytes(doc.ToJson().Dump())}});
  return WriteZip(entries);
}

bool OpenProjectBytes(const std::vector<uint8_t>& bytes, Document* out, std::string* err) {
  auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
  std::vector<ArchiveEntry> entries;
  if (!ReadZip(bytes.data(), bytes.size(), &entries, err)) return false;
  const ArchiveEntry *man = nullptr, *docE = nullptr;
  for (auto& e : entries) {
    if (e.name == "manifest.json") man = &e;
    if (e.name == "document.json") docE = &e;
  }
  if (!man || !docE) return fail("not an Anishape project (manifest.json / document.json missing)");
  std::string perr;
  Json m = Json::Parse(std::string_view((const char*)man->data.data(), man->data.size()), &perr);
  if (!perr.empty() || !m.IsObject()) return fail("manifest.json is invalid: " + perr);
  if (m["format"].AsString() != "anishape") return fail("manifest.format is not 'anishape'");
  if (!m["schemaVersion"].IsNumber()) return fail("manifest.schemaVersion missing");
  const int ver = (int)m["schemaVersion"].AsNumber();
  if (ver > kSchemaVersion) return fail("this project uses schema version " + std::to_string(ver) + " (newer than supported " + std::to_string(kSchemaVersion) + "); update Anishape to open it");
  if (ver < 1) return fail("unsupported schema version " + std::to_string(ver));
  Json d = Json::Parse(std::string_view((const char*)docE->data.data(), docE->data.size()), &perr);
  if (!perr.empty()) return fail("document.json is invalid: " + perr);
  std::map<std::string, std::shared_ptr<const core::MeshAsset>> assets;
  for (const Json& a : m["assets"].AsArray()) {
    const std::string id = a["id"].AsString(), path = a["path"].AsString();
    if (id.size() != 64 || path != "assets/" + id + ".mesh" || id.find_first_not_of("0123456789abcdef") != std::string::npos) return fail("manifest lists an invalid asset entry");
    const ArchiveEntry* ae = nullptr;
    for (auto& e : entries) if (e.name == path) ae = &e;
    if (!ae) return fail("asset " + id + " is listed in the manifest but missing from the archive");
    auto mesh = std::make_shared<core::MeshAsset>();
    std::string merr;
    if (!core::MeshAsset::Deserialize(ae->data.data(), ae->data.size(), mesh.get(), &merr)) return fail("asset " + id + ": " + merr);
    if (mesh->id != id) return fail("asset " + id + " does not match its content hash (corrupt or tampered)");
    assets.emplace(id, std::move(mesh));
  }
  std::map<std::string, std::shared_ptr<const core::ImageAsset>> images;
  for (const Json& a : m["images"].AsArray()) {
    const std::string id = a["id"].AsString(), path = a["path"].AsString();
    if (id.size() != 64 || path != "assets/" + id + ".img" || id.find_first_not_of("0123456789abcdef") != std::string::npos) return fail("manifest lists an invalid image entry");
    const ArchiveEntry* ae = nullptr;
    for (auto& e : entries) if (e.name == path) ae = &e;
    if (!ae) return fail("image " + id + " is listed in the manifest but missing from the archive");
    if (core::Sha256::Hex(ae->data.data(), ae->data.size()) != id) return fail("image " + id + " does not match its content hash (corrupt or tampered)");
    auto img = std::make_shared<core::ImageAsset>();
    img->id = id;
    img->name = a["name"].AsString().substr(0, 120);
    img->bytes = ae->data;
    img->width = (uint32_t)a["width"].AsNumber();
    img->height = (uint32_t)a["height"].AsNumber();
    images.emplace(id, std::move(img));
  }
  Document doc;
  if (!Document::FromJson(d, &doc, &perr, &assets, &images)) return fail("document.json: " + perr);
  if (m["projectId"].AsString() != doc.meta.projectId) return fail("manifest.projectId does not match the document");
  *out = std::move(doc);
  return true;
}

static bool ReadFileBytes(const fs::path& p, std::vector<uint8_t>* out, std::string* err) {
  std::error_code ec;
  auto size = fs::file_size(p, ec);
  if (ec) { if (err) *err = "cannot read " + p.string() + ": " + ec.message(); return false; }
  if (size > (1024ull << 20)) { if (err) *err = "project file is larger than 1 GiB"; return false; }
  std::ifstream f(p, std::ios::binary);
  if (!f) { if (err) *err = "cannot open " + p.string(); return false; }
  out->resize((size_t)size);
  f.read((char*)out->data(), (std::streamsize)size);
  if (!f) { if (err) *err = "short read from " + p.string(); return false; }
  return true;
}

bool OpenProject(const fs::path& path, Document* doc, std::string* err) {
  std::vector<uint8_t> b;
  return ReadFileBytes(path, &b, err) && OpenProjectBytes(b, doc, err);
}

/// Renames `from` over `to` in ONE operation with POSIX semantics (Windows 10 1709+): unlike ReplaceFileW there is no instant in which the
/// target does not exist, so a crash or kill during the replace leaves either the old or the new file. Returns false when unsupported.
static BOOL AtomicRename(const fs::path& from, const fs::path& to) {
  HANDLE h = CreateFileW(from.c_str(), DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return FALSE;
  const std::wstring name = to.wstring();
  std::vector<char> buf(sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t));
  auto* ri = reinterpret_cast<FILE_RENAME_INFO*>(buf.data());
  ri->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
  ri->RootDirectory = nullptr;
  ri->FileNameLength = (DWORD)(name.size() * sizeof(wchar_t));
  memcpy(ri->FileName, name.c_str(), name.size() * sizeof(wchar_t));
  const BOOL ok = SetFileInformationByHandle(h, FileRenameInfoEx, ri, (DWORD)buf.size());
  CloseHandle(h);
  if (ok) {  // make the rename durable
    HANDLE d = CreateFileW(to.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (d != INVALID_HANDLE_VALUE) { FlushFileBuffers(d); CloseHandle(d); }
  }
  return ok;
}

static bool WriteDurable(const fs::path& p, const std::vector<uint8_t>& b, std::string* err) {
  HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
  if (h == INVALID_HANDLE_VALUE) { if (err) *err = "cannot create temp file (error " + std::to_string(GetLastError()) + ")"; return false; }
  bool ok = true;
  size_t off = 0;
  while (ok && off < b.size()) {
    DWORD n = 0, chunk = (DWORD)std::min<size_t>(b.size() - off, 1u << 24);
    ok = WriteFile(h, b.data() + off, chunk, &n, nullptr) && n == chunk;
    off += n;
  }
  ok = ok && FlushFileBuffers(h);
  const DWORD le = GetLastError();
  CloseHandle(h);
  if (!ok && err) *err = "write failed (error " + std::to_string(le) + ")";
  return ok;
}

bool SaveProject(const fs::path& path, const Document& doc, std::string* err) {
  std::string verr;
  if (!doc.Validate(&verr)) { if (err) *err = "refusing to save an invalid document: " + verr; return false; }
  const auto bytes = SerializeProject(doc);
  std::error_code ec;
  const fs::path dir = path.has_parent_path() ? path.parent_path() : fs::path(".");
  fs::create_directories(dir, ec);
  // Temp files left by a process that was killed mid-save. A live writer holds its temp file open exclusively (share mode 0),
  // so removing it fails harmlessly and it is left alone.
  for (auto& entry : fs::directory_iterator(dir, ec)) {
    const std::string n = entry.path().filename().string();
    if (n.rfind(path.filename().string() + ".tmp-", 0) == 0) { std::error_code rec; fs::remove(entry.path(), rec); }
  }
  std::mt19937_64 rng{std::random_device{}()};
  const fs::path tmp =dir / (path.filename().string() + ".tmp-" + std::to_string(rng() % 1000000007ull));
  if (!WriteDurable(tmp, bytes, err)) { fs::remove(tmp, ec); return false; }
  Document back;
  if (!OpenProject(tmp, &back, &verr) || back.Hash() != doc.Hash()) {  // verify before replacing anything
    if (err) *err = "verification of the temporary file failed: " + (verr.empty() ? std::string("content mismatch") : verr);
    fs::remove(tmp, ec);
    return false;
  }
  BOOL ok = AtomicRename(tmp, path);  // one filesystem operation: the target is never absent, not even if the process dies inside it
  if (!ok) {                           // older Windows / unusual filesystem: the previous (two-step) replace
    if (fs::exists(path, ec)) ok = ReplaceFileW(path.c_str(), tmp.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr);
    else ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH);
  }
  if (!ok) {
    if (err) *err = "could not replace " + path.string() + " (error " + std::to_string(GetLastError()) + "); the previous file is unchanged";
    fs::remove(tmp, ec);
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- autosave / recovery
fs::path DefaultRecoveryDir() {
  wchar_t buf[MAX_PATH];
  if (DWORD o = GetEnvironmentVariableW(L"ANISHAPE_RECOVERY_DIR", buf, MAX_PATH); o > 0 && o < MAX_PATH) return fs::path(buf);  // tests keep everything off drive C
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
  fs::path base = n ? fs::path(buf) : fs::temp_directory_path();
  return base / "Anishape" / "recovery";
}

bool Autosave(const Document& doc, const fs::path& dir, std::string* err) {
  return SaveProject(dir / (doc.meta.projectId + ".autosave.anishape"), doc, err);
}

std::vector<RecoveryItem> ListRecovery(const fs::path& dir) {
  std::vector<RecoveryItem> out;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(dir, ec)) {
    const std::string n = e.path().filename().string();
    if (n.size() < 18 || n.substr(n.size() - 18) != ".autosave.anishape") continue;
    Document d;
    std::string err;
    if (!OpenProject(e.path(), &d, &err)) continue;  // corrupt autosaves are ignored, never offered
    RecoveryItem r;
    r.file = e.path();
    r.projectId = d.meta.projectId;
    r.name = d.meta.name;
    r.modifiedFileTime = (uint64_t)fs::last_write_time(e.path(), ec).time_since_epoch().count();
    out.push_back(std::move(r));
  }
  std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.modifiedFileTime > b.modifiedFileTime; });
  return out;
}

void PruneRecovery(const fs::path& dir, size_t keep) {
  auto items = ListRecovery(dir);
  std::error_code ec;
  for (size_t i = keep; i < items.size(); ++i) fs::remove(items[i].file, ec);
}

}  // namespace anishape::persist
