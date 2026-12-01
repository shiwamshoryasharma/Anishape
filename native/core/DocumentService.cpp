#include "DocumentService.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "../io/MeshImport.h"
#include "../io/SceneExport.h"
#include "../io/UrdfImport.h"
#include "Material.h"
#include "Sha256.h"
#include "../io/UsdImport.h"

namespace anishape::core {

struct DocumentService::Ctx {
  std::vector<Edit> edits;
  std::vector<std::string> changed;
  std::optional<Meta> metaBefore, metaAfter;
  std::vector<Event> events;
  bool mutated = false;
  bool historyOp = false;  // undo/redo/begin/commit/rollback manage history themselves
  std::string label;
  Json result;
  std::vector<Diagnostic> diags;
  std::string errCode, errMsg;
  Json errDetails;
  std::shared_ptr<io::StagedImport> staged;  // scene.import: parsed BEFORE the document lock is taken
  std::shared_ptr<io::StagedRobot> robot;    // robot.import: parsed and its meshes decoded BEFORE the lock
  std::string stageErr, stageCode = "IMPORT_FAILED";
  bool exportRan = false, exportOk = false;  // scene.export: written from a snapshot BEFORE the document lock is taken
  std::string exportErr;
  Json exportJson;
  std::vector<uint8_t> imageBytes;  // image.import: read and validated BEFORE the document lock is taken
  std::string imageName;
  uint32_t imageW = 0, imageH = 0;
  CadOutcome cad;  // geometry.*: built BEFORE the document lock is taken
  bool cadRan = false;
};

// ---------------------------------------------------------------- request / response JSON
bool Request::FromJson(const Json& j, Request* out, std::string* err) {
  if (!j.IsObject()) { if (err) *err = "request must be a JSON object"; return false; }
  if (!j["type"].IsString() || j["type"].AsString().empty()) { if (err) *err = "request.type is required"; return false; }
  out->requestId = j["requestId"].AsString();
  out->projectId = j["projectId"].AsString();
  out->expectedRevision = j["expectedRevision"].IsNumber() ? (int64_t)j["expectedRevision"].AsNumber() : -1;
  out->type = j["type"].AsString();
  out->payload = j["payload"];
  return true;
}

Json Response::ToJson() const {
  Json o = Json::MakeObject();
  o.Set("apiVersion", 1).Set("requestId", requestId).Set("ok", ok).Set("revision", (uint64_t)revision);
  Json ids = Json::MakeArray();
  for (auto& s : changedIds) ids.Push(s);
  o.Set("changedIds", std::move(ids));
  Json dg = Json::MakeArray();
  for (auto& d : diagnostics) dg.Push(Json::MakeObject().Set("severity", d.severity).Set("message", d.message).Set("entity", d.entity));
  o.Set("diagnostics", std::move(dg));
  if (!ok) o.Set("error", Json::MakeObject().Set("code", errorCode).Set("message", errorMessage).Set("details", details));
  if (!result.IsNull()) o.Set("result", result);
  return o;
}

// ---------------------------------------------------------------- construction / queries
DocumentService::DocumentService() {
  doc_.meta.projectId = NewUuid();
  savedHash_ = doc_.Hash();
  Publish();
}
DocumentService::DocumentService(Document initial) : doc_(std::move(initial)) {
  if (!IsUuid(doc_.meta.projectId)) doc_.meta.projectId = NewUuid();
  savedHash_ = doc_.Hash();
  Publish();
}

void DocumentService::Publish() { snapshot_ = std::make_shared<const Document>(doc_); }

std::shared_ptr<const Document> DocumentService::Snapshot() const { std::lock_guard l(mu_); return snapshot_; }
uint64_t DocumentService::Revision() const { std::lock_guard l(mu_); return revision_; }
std::vector<std::string> DocumentService::Selection() const { std::lock_guard l(mu_); return selection_; }
bool DocumentService::Dirty() const { std::lock_guard l(mu_); return doc_.Hash() != savedHash_; }
void DocumentService::MarkSaved() { std::lock_guard l(mu_); savedHash_ = doc_.Hash(); }
void DocumentService::MarkSavedHash(uint64_t hash) { std::lock_guard l(mu_); savedHash_ = hash; }
size_t DocumentService::UndoDepth() const { std::lock_guard l(mu_); return undo_.size(); }
size_t DocumentService::RedoDepth() const { std::lock_guard l(mu_); return redo_.size(); }
bool DocumentService::InTransaction() const { std::lock_guard l(mu_); return open_.has_value(); }

void DocumentService::Load(Document d, bool markSaved) {
  std::vector<Event> ev;
  {
    std::lock_guard l(mu_);
    doc_ = std::move(d);
    if (!IsUuid(doc_.meta.projectId)) doc_.meta.projectId = NewUuid();
    undo_.clear();
    redo_.clear();
    open_.reset();
    selection_.clear();
    ++revision_;
    if (markSaved) savedHash_ = doc_.Hash();
    Publish();
    ev.push_back({"document.changed", Json::MakeObject().Set("revision", (uint64_t)revision_).Set("reset", true)});
    ev.push_back({"selection.changed", Json::MakeObject().Set("ids", Json::MakeArray())});
  }
  if (onEvent) for (auto& e : ev) onEvent(e);
}

Response DocumentService::Fail(const Request& r, const char* code, std::string msg, Json details) const {
  Response o;
  o.ok = false;
  o.requestId = r.requestId;
  o.revision = revision_;
  o.errorCode = code;
  o.errorMessage = std::move(msg);
  o.details = std::move(details);
  return o;
}

// ---------------------------------------------------------------- history
void DocumentService::Apply(const Entry& e, bool forward, std::vector<std::string>* changed) {
  auto place = [&](const Node& n, int index) {
    int idx = std::clamp(index, 0, (int)doc_.nodes.size());
    doc_.nodes.insert(doc_.nodes.begin() + idx, n);
  };
  auto step = [&](const Edit& ed, bool fwd) {
    const auto& from = fwd ? ed.before : ed.after;
    const auto& to = fwd ? ed.after : ed.before;
    const int toIndex = fwd ? ed.indexAfter : ed.indexBefore;
    changed->push_back(ed.id);
    int cur = doc_.IndexOf(ed.id);
    if (from && to) { if (cur >= 0) doc_.nodes[cur] = *to; else place(*to, toIndex); }
    else if (from && !to) { if (cur >= 0) doc_.nodes.erase(doc_.nodes.begin() + cur); }
    else if (!from && to) { if (cur < 0) place(*to, toIndex); else doc_.nodes[cur] = *to; }
  };
  if (forward) for (const auto& ed : e.edits) step(ed, true);
  else for (auto it = e.edits.rbegin(); it != e.edits.rend(); ++it) step(*it, false);
  if (e.metaBefore && e.metaAfter) doc_.meta = forward ? *e.metaAfter : *e.metaBefore;
}

void DocumentService::TrimHistory() {
  size_t bytes = 0;
  for (auto& e : undo_) bytes += e.Bytes();
  while (!undo_.empty() && (undo_.size() > maxUndoEntries || bytes > maxUndoBytes)) {
    bytes -= undo_.front().Bytes();
    undo_.pop_front();
    ++evicted_;
  }
}

void DocumentService::PushHistory(Entry e) {
  if (e.edits.empty() && !e.metaAfter) return;
  undo_.push_back(std::move(e));
  redo_.clear();
  TrimHistory();
}

// ---------------------------------------------------------------- command parsing helpers
namespace {

bool ReadV3(const Json& j, Vec3* v) {
  if (!j.IsArray() || j.AsArray().size() != 3) return false;
  for (auto& e : j.AsArray()) if (!e.IsNumber() || !std::isfinite(e.AsNumber())) return false;
  *v = {j.AsArray()[0].AsNumber(), j.AsArray()[1].AsNumber(), j.AsArray()[2].AsNumber()};
  return true;
}
bool ReadQuat(const Json& j, Quat* q) {
  if (!j.IsArray() || j.AsArray().size() != 4) return false;
  for (auto& e : j.AsArray()) if (!e.IsNumber() || !std::isfinite(e.AsNumber())) return false;
  Quat raw{j.AsArray()[0].AsNumber(), j.AsArray()[1].AsNumber(), j.AsArray()[2].AsNumber(), j.AsArray()[3].AsNumber()};
  double n2 = raw.x * raw.x + raw.y * raw.y + raw.z * raw.z + raw.w * raw.w;
  if (n2 < 1e-12) return false;
  *q = Normalized(raw);
  return true;
}
bool ParseImportOptions(const Json& p, io::ImportOptions* opt, std::string* err) {
  if (p["path"].AsString().empty()) { *err = "path is required"; return false; }
  if (p.Has("unitScale")) {
    const double u = p["unitScale"].AsNumber(0);
    if (!(u > 0 && u < 1e6)) { *err = "unitScale must be a positive number (metres per file unit)"; return false; }
    opt->unitScale = u;
  }
  if (p.Has("upAxis")) {
    const std::string u = p["upAxis"].AsString();
    if (u == "Y" || u == "Z") opt->upAxis = u[0];
    else if (!u.empty()) { *err = "upAxis must be \"Y\" or \"Z\""; return false; }
  }
  if (p.Has("smoothAngle")) {  // degrees; 0 keeps the file's normals as they are
    const double a = p["smoothAngle"].AsNumber(-1);
    if (!(a >= 0 && a <= 180)) { *err = "smoothAngle must be 0..180 degrees"; return false; }
    opt->smoothAngleDeg = (float)a;
  }
  return true;
}
bool IsMutating(const std::string& t) {
  return t == "scene.node.create" || t == "scene.node.transform" || t == "scene.node.rename" || t == "scene.node.material" || t == "scene.node.reparent" ||
         t == "scene.node.delete" || t == "project.rename" || t == "scene.import" || t == "geometry.extrude.create" || t == "geometry.feature.update" ||
         t == "scene.node.duplicate" || t == "scene.node.visibility" || t == "robot.import" || t == "robot.joint.set";
}

}  // namespace

// ---------------------------------------------------------------- execution
Response DocumentService::ExecuteJson(const std::string& json) {
  std::string err;
  Json j = Json::Parse(json, &err);
  Request r;
  if (!err.empty() || !Request::FromJson(j, &r, &err)) {
    std::lock_guard l(mu_);
    Request bad;
    return Fail(bad, "VALIDATION_ERROR", err.empty() ? "malformed request" : err);
  }
  return Execute(r);
}

Response DocumentService::Execute(const Request& r) {
  Response out;
  std::vector<Event> events;
  Ctx c;
  if (r.type == "geometry.extrude.create" || r.type == "geometry.feature.update") {  // kernel work: never under the document lock
    if (!cadBuild) { c.stageErr = "this build has no CAD kernel"; c.stageCode = "UNSUPPORTED"; }
    else if (!r.payload["feature"].IsObject()) { c.stageErr = "feature (an object) is required"; c.stageCode = "VALIDATION_ERROR"; }
    else {
      c.cad = cadBuild(r.payload["feature"], r.payload["name"].IsString() && !r.payload["name"].AsString().empty() ? r.payload["name"].AsString() : "Part");
      c.cadRan = true;
    }
  }
  const auto stepExt = [](const std::string& p8) {
    std::string e = std::filesystem::path(std::u8string(p8.begin(), p8.end())).extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
    return e == ".step" || e == ".stp";
  };
  if (r.type == "scene.export") {  // glb / obj / stl / usda / urdf: works on an immutable snapshot, so a large export never blocks editing
    const std::string f8 = r.payload["path"].AsString();
    const std::filesystem::path fp{std::u8string(f8.begin(), f8.end())};
    std::string format = r.payload["format"].IsString() ? r.payload["format"].AsString() : io::DetectExportFormat(fp);
    c.exportRan = true;
    if (f8.empty()) c.exportErr = "path is required";
    else if (format.empty()) c.exportErr = "unknown export format: use a .glb, .obj, .stl, .usda or .urdf file name";
    else {
      io::ExportOptions eo;
      eo.rootId = r.payload["id"].AsString();
      eo.stlScale = r.payload["unit"].AsString() == "m" ? 1.0 : 1000.0;
      io::ExportStats st;
      auto snap = Snapshot();
      c.exportOk = io::ExportByFormat(format, *snap, eo, fp, &st, &c.exportErr);
      Json files = Json::MakeArray(), warns = Json::MakeArray();
      for (const auto& f : st.files) files.Push(f);
      for (const auto& w : st.warnings) warns.Push(w);
      c.exportJson = Json::MakeObject().Set("format", format).Set("files", std::move(files)).Set("nodes", (uint64_t)st.nodes).Set("geometries", (uint64_t)st.geometries).Set("triangles", (uint64_t)st.triangles).Set("warnings", std::move(warns));
    }
  }
  if (r.type == "image.import") {  // a picture for materials: bounded read + decode check outside the lock
    const std::string f8 = r.payload["path"].AsString();
    const std::filesystem::path fp{std::u8string(f8.begin(), f8.end())};
    std::error_code fec;
    if (f8.empty()) c.stageErr = "path is required";
    else if (!imageProbe) { c.stageErr = "this build cannot read images"; c.stageCode = "UNSUPPORTED"; }
    else if (!std::filesystem::is_regular_file(fp, fec)) c.stageErr = "the image file was not found";
    else if (std::filesystem::file_size(fp, fec) > (64ull << 20)) c.stageErr = "the image is larger than 64 MiB";
    else {
      std::ifstream in(fp, std::ios::binary);
      c.imageBytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      if (c.imageBytes.empty()) c.stageErr = "the image file is empty or unreadable";
      else if (!imageProbe(c.imageBytes, &c.imageW, &c.imageH, &c.stageErr)) { c.imageBytes.clear(); if (c.stageErr.empty()) c.stageErr = "not a readable image"; }
      else { const auto n8 = fp.filename().u8string(); c.imageName = std::string(n8.begin(), n8.end()).substr(0, 120); }
    }
  }
  if (r.type == "robot.import") {  // URDF: parse, validate, resolve and decode every mesh outside the document lock
    auto sr = std::make_shared<io::StagedRobot>();
    io::UrdfOptions uo;
    uo.allowAbsolute = r.payload["allowAbsolute"].AsBool();
    for (const auto& [k, v] : r.payload["packageRoots"].AsObject()) if (v.IsString()) uo.packageRoots[k] = std::filesystem::path(std::u8string(v.AsString().begin(), v.AsString().end()));
    const std::string f8 = r.payload["path"].AsString();
    if (f8.empty()) c.stageErr = "path is required";
    else if (io::IsUsdExtension(std::filesystem::path(std::u8string(f8.begin(), f8.end())))) {  // USD stage: same staged merge as a URDF
      io::UsdOptions uso;
      uso.allowAbsolute = uo.allowAbsolute;
      if (!io::ImportUsdFile(std::filesystem::path(std::u8string(f8.begin(), f8.end())), uso, sr.get(), &c.stageErr)) c.stageCode = "IMPORT_FAILED";
      else c.robot = std::move(sr);
    }
    else if (!io::ImportUrdfFile(std::filesystem::path(std::u8string(f8.begin(), f8.end())), uo, sr.get(), &c.stageErr)) c.stageCode = "IMPORT_FAILED";
    else c.robot = std::move(sr);
  }
  if (r.type == "scene.import" && stepExt(r.payload["path"].AsString())) {  // STEP goes through the CAD kernel, then the same staged merge
    if (!cadImportStep) { c.stageErr = "this build cannot read STEP files (no CAD kernel)"; c.stageCode = "UNSUPPORTED"; }
    else {
      CadOutcome o = cadImportStep(r.payload["path"].AsString());
      if (!o.ok) { c.stageErr = o.diagnostics.empty() ? "STEP import failed" : o.diagnostics.back().message; }
      else {
        auto st = std::make_shared<io::StagedImport>();
        st->name = o.mesh->name;
        st->format = "step";
        st->nodes.push_back({o.mesh->name, st->AddAsset(o.mesh), {}, {}});
        c.staged = std::move(st);
      }
    }
  } else if (r.type == "scene.import") {  // parsing can take seconds for large files: never while holding the document lock (the renderer reads snapshots)
    io::ImportOptions opt;
    if (!ParseImportOptions(r.payload, &opt, &c.stageErr)) c.stageCode = "VALIDATION_ERROR";
    else {
      const std::string f8 = r.payload["path"].AsString();
      auto st = std::make_shared<io::StagedImport>();
      if (io::ImportMeshFile(std::filesystem::path{std::u8string(f8.begin(), f8.end())}, opt, st.get(), &c.stageErr)) c.staged = std::move(st);
    }
  }
  {
    std::lock_guard l(mu_);
    out.requestId = r.requestId;
    if (!r.projectId.empty() && r.projectId != doc_.meta.projectId) return Fail(r, "VALIDATION_ERROR", "projectId does not match the open project");
    if (IsMutating(r.type)) {
      if (r.expectedRevision < 0) return Fail(r, "VALIDATION_ERROR", "expectedRevision is required for " + r.type);
      if ((uint64_t)r.expectedRevision != revision_)
        return Fail(r, "REVISION_CONFLICT", "document is at revision " + std::to_string(revision_) + ", request expected " + std::to_string(r.expectedRevision),
                    Json::MakeObject().Set("currentRevision", (uint64_t)revision_).Set("expectedRevision", (int64_t)r.expectedRevision));
    }
    const Document before = doc_;  // restore point: a failed command never leaves partial edits
    const auto selBefore = selection_;
    const bool ok = Dispatch(r, c, out);
    if (!ok) {
      doc_ = before;
      selection_ = selBefore;
      Response f = Fail(r, c.errCode.empty() ? "VALIDATION_ERROR" : c.errCode.c_str(), c.errMsg, c.errDetails);
      return f;
    }
    if (c.mutated) {
      if (!c.historyOp) {
        Entry e{c.label, std::move(c.edits), c.metaBefore, c.metaAfter};
        if (open_) {  // inside an explicit transaction: accumulate, commit later as one undo step
          for (auto& ed : e.edits) open_->edits.push_back(std::move(ed));
          if (e.metaAfter) { if (!open_->metaBefore) open_->metaBefore = e.metaBefore; open_->metaAfter = e.metaAfter; }
        } else {
          PushHistory(std::move(e));
        }
      }
      ++revision_;
      Publish();
      Json ids = Json::MakeArray();
      for (auto& s : c.changed) ids.Push(s);
      events.push_back({"document.changed", Json::MakeObject().Set("revision", (uint64_t)revision_).Set("changedIds", std::move(ids))});
    }
    if (selection_ != selBefore) {
      Json ids = Json::MakeArray();
      for (auto& s : selection_) ids.Push(s);
      events.push_back({"selection.changed", Json::MakeObject().Set("ids", std::move(ids))});
    }
    out.ok = true;
    out.revision = revision_;
    out.changedIds = c.changed;
    out.diagnostics = c.diags;
    out.result = c.result;
  }
  if (onEvent) for (auto& e : events) onEvent(e);
  return out;
}

bool DocumentService::Dispatch(const Request& r, Ctx& c, Response&) {
  const std::string& t = r.type;
  const Json& p = r.payload;
  auto err = [&](const char* code, std::string m, Json d = {}) { c.errCode = code; c.errMsg = std::move(m); c.errDetails = std::move(d); return false; };
  auto needNode = [&](const std::string& id, Node** n) {
    int i = doc_.IndexOf(id);
    if (i < 0) return err("NOT_FOUND", "no node with id " + id);
    *n = &doc_.nodes[i];
    return true;
  };
  auto recordUpdate = [&](const Node& old, const Node& neu, int idx) {
    Edit e;
    e.id = old.id;
    e.before = old;
    e.after = neu;
    e.indexBefore = e.indexAfter = idx;
    c.edits.push_back(std::move(e));
    c.changed.push_back(old.id);
    c.mutated = true;
  };

  // ---- read-only
  if (t == "document.get") {
    Json d = doc_.ToJson();
    d.Set("revision", (uint64_t)revision_).Set("dirty", doc_.Hash() != savedHash_).Set("undoDepth", (uint64_t)undo_.size()).Set("redoDepth", (uint64_t)redo_.size());
    Json sel = Json::MakeArray();
    for (auto& s : selection_) sel.Push(s);
    d.Set("selection", std::move(sel));
    Json assets = Json::MakeArray();
    for (const auto& id : doc_.ReferencedAssets()) {
      const auto& a = *doc_.assets.at(id);
      assets.Push(Json::MakeObject().Set("id", id).Set("name", a.name).Set("format", a.sourceFormat).Set("file", a.sourceFile)
                      .Set("triangles", (uint64_t)a.TriangleCount()).Set("vertices", (uint64_t)a.VertexCount()).Set("materials", (uint64_t)a.materials.size())
                      .Set("boundsMin", Json(Json::Array{a.boundsMin[0], a.boundsMin[1], a.boundsMin[2]}))
                      .Set("boundsMax", Json(Json::Array{a.boundsMax[0], a.boundsMax[1], a.boundsMax[2]})));
    }
    d.Set("assets", std::move(assets));
    Json imgs = Json::MakeArray();
    for (const auto& [id, im] : doc_.images) imgs.Push(Json::MakeObject().Set("id", id).Set("name", im->name).Set("width", (uint64_t)im->width).Set("height", (uint64_t)im->height));
    d.Set("images", std::move(imgs));
    c.result = std::move(d);
    return true;
  }
  if (t == "scene.select") {
    std::vector<std::string> ids;
    for (auto& e : p["ids"].AsArray()) {
      if (!e.IsString() || !doc_.Find(e.AsString())) return err("NOT_FOUND", "cannot select unknown id " + e.AsString());
      if (std::find(ids.begin(), ids.end(), e.AsString()) == ids.end()) ids.push_back(e.AsString());
    }
    selection_ = std::move(ids);
    return true;
  }

  // ---- history
  if (t == "history.begin") {
    if (open_) return err("VALIDATION_ERROR", "a transaction is already open");
    open_ = Entry{p["label"].IsString() ? p["label"].AsString() : "transaction", {}, std::nullopt, std::nullopt};
    return true;
  }
  if (t == "history.commit") {
    if (!open_) return err("VALIDATION_ERROR", "no open transaction");
    Entry e = std::move(*open_);
    open_.reset();
    PushHistory(std::move(e));
    return true;
  }
  if (t == "history.rollback") {
    if (!open_) return err("VALIDATION_ERROR", "no open transaction");
    Entry e = std::move(*open_);
    open_.reset();
    Apply(e, false, &c.changed);
    c.mutated = !e.edits.empty();
    c.historyOp = true;
    return true;
  }
  if (t == "history.undo" || t == "history.redo") {
    if (open_) return err("VALIDATION_ERROR", "finish the open transaction before undo/redo");
    const bool undo = t == "history.undo";
    auto& from = undo ? undo_ : redo_;
    auto& to = undo ? redo_ : undo_;
    if (from.empty()) return err("VALIDATION_ERROR", undo ? "nothing to undo" : "nothing to redo");
    Entry e = std::move(from.back());
    from.pop_back();
    Apply(e, !undo, &c.changed);
    c.result = Json::MakeObject().Set("label", e.label);
    to.push_back(std::move(e));
    c.mutated = true;
    c.historyOp = true;
    // drop selection entries that no longer exist
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(), [&](const std::string& s) { return !doc_.Find(s); }), selection_.end());
    return true;
  }

  // ---- project
  if (t == "project.rename") {
    std::string name = p["name"].AsString();
    if (name.empty() || name.size() > 256) return err("VALIDATION_ERROR", "project name must be 1-256 characters");
    c.metaBefore = doc_.meta;
    doc_.meta.name = name;
    c.metaAfter = doc_.meta;
    c.label = "Rename project";
    c.mutated = true;
    return true;
  }

  // ---- scene
  if (t == "geometry.extrude.create" || t == "geometry.feature.update") {
    if (!c.cadRan) return err(c.stageCode.c_str(), c.stageErr.empty() ? "CAD operation unavailable" : c.stageErr);
    auto diagJson = [&]() { Json a = Json::MakeArray(); for (auto& d : c.cad.diagnostics) a.Push(Json::MakeObject().Set("severity", d.severity).Set("message", d.message).Set("entity", d.entity)); return a; };
    if (!c.cad.ok || !c.cad.mesh) {
      std::string first = "the feature is invalid";
      for (auto& d : c.cad.diagnostics) if (d.severity == "error") { first = d.message; break; }
      return err("VALIDATION_ERROR", first, Json::MakeObject().Set("diagnostics", diagJson()));
    }
    doc_.assets.emplace(c.cad.mesh->id, std::const_pointer_cast<const MeshAsset>(c.cad.mesh));
    for (auto& d : c.cad.diagnostics) if (d.severity != "error") c.diags.push_back(d);
    const std::string feat = p["feature"].Dump();
    Json res = Json::MakeObject();
    if (t == "geometry.extrude.create") {
      Node n;
      n.kind = Kind::Part;
      n.id = NewUuid();
      n.name = doc_.UniqueName(p["name"].IsString() && !p["name"].AsString().empty() ? p["name"].AsString().substr(0, 120) : "Part");
      if (p.Has("translation") && !ReadV3(p["translation"], &n.translation)) return err("VALIDATION_ERROR", "translation must be 3 finite numbers");
      n.color = {1, 1, 1};
      n.asset = c.cad.mesh->id;
      n.feature = feat;
      Edit e;
      e.id = n.id;
      e.after = n;
      e.indexAfter = (int)doc_.nodes.size();
      c.edits.push_back(std::move(e));
      c.changed.push_back(n.id);
      c.label = "Create " + n.name;
      res.Set("id", n.id).Set("name", n.name);
      doc_.nodes.push_back(n);
      selection_ = {n.id};
      c.mutated = true;
    } else {
      Node* n = nullptr;
      if (!needNode(p["id"].AsString(), &n)) return false;
      if (n->kind != Kind::Part) return err("VALIDATION_ERROR", "only part nodes have a feature");
      const Node old = *n;
      n->feature = feat;
      n->asset = c.cad.mesh->id;
      if (!(old == *n)) { recordUpdate(old, *n, doc_.IndexOf(old.id)); c.label = "Edit " + old.name; }
      res.Set("id", old.id);
    }
    res.Set("props", c.cad.props);
    std::string verr;
    if (!doc_.Validate(&verr)) return err("VALIDATION_ERROR", verr);
    c.result = std::move(res);
    return true;
  }
  if (t == "geometry.exportDrawing") {
    Node* n = nullptr;
    if (!needNode(p["id"].AsString(), &n)) return false;
    const std::string out8 = p["path"].AsString();
    if (out8.empty()) return err("VALIDATION_ERROR", "path is required");
    if (!cadExportDrawing) return err("UNSUPPORTED", "this build has no CAD kernel");
    if (n->kind != Kind::Part) return err("UNSUPPORTED", "drawings need a parametric part (imported meshes have no B-rep)");
    std::string perr, werr;
    Json info = Json::MakeObject();
    if (!cadExportDrawing(Json::Parse(n->feature, &perr), n->name, out8, &info, &werr)) return err("EXPORT_FAILED", werr);
    c.result = info.Set("path", out8);
    return true;
  }
  if (t == "geometry.exportStep" || t == "geometry.exportStl") {
    Node* n = nullptr;
    if (!needNode(p["id"].AsString(), &n)) return false;
    const std::string out8 = p["path"].AsString();
    if (out8.empty()) return err("VALIDATION_ERROR", "path is required");
    std::string werr;
    if (t == "geometry.exportStep") {
      if (!cadExportStep) return err("UNSUPPORTED", "this build has no CAD kernel");
      if (n->kind != Kind::Part) return err("UNSUPPORTED", "STEP export needs a parametric part (imported meshes have no B-rep)");
      std::string pe;
      if (!cadExportStep(Json::Parse(n->feature, &pe), out8, &werr)) return err("EXPORT_FAILED", werr);
    } else {
      if (n->asset.empty()) return err("UNSUPPORTED", "this node has no mesh geometry");
      const std::string unit = p["unit"].IsString() ? p["unit"].AsString() : "mm";
      if (unit != "mm" && unit != "m") return err("VALIDATION_ERROR", "unit must be \"mm\" or \"m\"");
      if (!io::ExportStl(*doc_.assets.at(n->asset), std::filesystem::path(std::u8string(out8.begin(), out8.end())), unit == "mm" ? 1000.0 : 1.0, &werr)) return err("EXPORT_FAILED", werr);
    }
    c.result = Json::MakeObject().Set("path", out8);
    return true;
  }
  if (t == "scene.import") {
    if (!c.staged) return err(c.stageCode.c_str(), c.stageErr.empty() ? "import failed" : c.stageErr);
    Vec3 base;
    if (p.Has("translation") && !ReadV3(p["translation"], &base)) return err("VALIDATION_ERROR", "translation must be 3 finite numbers");
    const io::StagedImport& st = *c.staged;
    const std::string placement = p["placement"].IsString() ? p["placement"].AsString() : "origin";
    if (placement != "origin" && placement != "beside") return err("VALIDATION_ERROR", "placement must be \"origin\" or \"beside\"");
    if (placement == "beside" && !doc_.nodes.empty()) {
      // Import without collisions: move the imported group along +X so its bounds start just past everything already in the scene.
      auto corners = [](const double lo[3], const double hi[3], auto&& visit) {
        for (int k = 0; k < 8; ++k) visit(Vec3{(k & 1) ? hi[0] : lo[0], (k & 2) ? hi[1] : lo[1], (k & 4) ? hi[2] : lo[2]});
      };
      double exMax = -1e30;
      for (const auto& n : doc_.nodes) {
        const Transform w = doc_.WorldOf(n.id);
        double lo[3], hi[3];
        if (n.kind == Kind::Mesh || n.kind == Kind::Part) {
          auto it = doc_.assets.find(n.asset);
          if (it == doc_.assets.end()) continue;
          const double sc[3] = {n.scale.x, n.scale.y, n.scale.z};
          for (int k = 0; k < 3; ++k) { lo[k] = it->second->boundsMin[k] * sc[k]; hi[k] = it->second->boundsMax[k] * sc[k]; }
        } else {
          const double half = n.kind == Kind::Frame ? 0.15 : 0.5;
          const double sc[3] = {n.kind == Kind::Frame ? 1 : n.scale.x, n.kind == Kind::Frame ? 1 : n.scale.y, n.kind == Kind::Frame ? 1 : n.scale.z};
          for (int k = 0; k < 3; ++k) { lo[k] = -half * sc[k]; hi[k] = half * sc[k]; }
        }
        corners(lo, hi, [&](Vec3 q) { exMax = std::max(exMax, w.t.x + Rotate(w.q, q).x); });
      }
      double stMin = 1e30;
      for (const auto& sn : st.nodes) {
        if (sn.asset < 0) continue;
        const auto& a = *st.assets[(size_t)sn.asset];
        double lo[3] = {a.boundsMin[0], a.boundsMin[1], a.boundsMin[2]}, hi[3] = {a.boundsMax[0], a.boundsMax[1], a.boundsMax[2]};
        corners(lo, hi, [&](Vec3 q) { stMin = std::min(stMin, sn.translation.x + Rotate(sn.rotation, q).x); });
      }
      if (exMax > -1e29 && stMin < 1e29) base.x += exMax + 0.1 - stMin;  // 10 cm gap
    }
    const std::string file8 = p["path"].AsString();
    const std::filesystem::path fp{std::u8string(file8.begin(), file8.end())};
    if (st.nodes.size() > 5000) return err("IMPORT_FAILED", "the file contains " + std::to_string(st.nodes.size()) + " mesh instances (limit 5000)");
    for (const auto& a : st.assets) doc_.assets.emplace(a->id, std::const_pointer_cast<const MeshAsset>(a));
    auto clip = [](std::string n) { if (n.empty()) n = "Mesh"; if (n.size() > 120) n.resize(120); return n; };
    std::string rootId;
    std::vector<std::string> made;
    auto add = [&](Node n) {
      Edit e;
      e.id = n.id;
      e.after = n;
      e.indexAfter = (int)doc_.nodes.size();
      made.push_back(n.id);
      c.edits.push_back(std::move(e));
      c.changed.push_back(n.id);
      doc_.nodes.push_back(std::move(n));
    };
    const std::string stem = p["name"].IsString() && !p["name"].AsString().empty() ? p["name"].AsString() : st.name;
    if (st.nodes.size() > 1) {
      Node r;
      r.kind = Kind::Frame;
      r.id = NewUuid();
      r.name = doc_.UniqueName(clip(stem));
      r.translation = base;
      rootId = r.id;
      add(std::move(r));
    }
    for (const auto& sn : st.nodes) {
      Node n;
      n.kind = Kind::Mesh;
      n.id = NewUuid();
      n.name = doc_.UniqueName(clip(st.nodes.size() == 1 ? stem : sn.name));
      n.parent = rootId;
      n.translation = rootId.empty() ? Vec3{base.x + sn.translation.x, base.y + sn.translation.y, base.z + sn.translation.z} : sn.translation;
      n.rotation = sn.rotation;
      n.color = {1, 1, 1};  // tint: authored material colours show unchanged
      n.asset = st.assets[(size_t)sn.asset]->id;
      add(std::move(n));
    }
    std::string verr;
    if (!doc_.Validate(&verr)) return err("VALIDATION_ERROR", verr);
    for (const auto& w : st.warnings) c.diags.push_back({"warning", w, ""});
    c.label = "Import " + fp.filename().string();
    Json ids = Json::MakeArray();
    for (auto& m : made) ids.Push(m);
    c.result = Json::MakeObject().Set("rootId", rootId.empty() ? made[0] : rootId).Set("ids", std::move(ids)).Set("format", st.format)
                   .Set("triangles", (uint64_t)st.triangles).Set("assets", (uint64_t)st.assets.size()).Set("warnings", (uint64_t)st.warnings.size());
    c.mutated = true;
    selection_ = {rootId.empty() ? made[0] : rootId};
    return true;
  }
  if (t == "scene.node.create") {
    Node n;
    if (!KindFromName(p["kind"].AsString(), &n.kind) || n.kind == Kind::Mesh || n.kind == Kind::Part) return err("VALIDATION_ERROR", "kind must be box|cylinder|sphere|frame (meshes come from scene.import, parts from geometry.extrude.create)");
    n.id = p.Has("id") ? p["id"].AsString() : NewUuid();
    if (!IsUuid(n.id) || doc_.Find(n.id)) return err("VALIDATION_ERROR", "id must be an unused UUID");
    n.name = p["name"].IsString() && !p["name"].AsString().empty() ? p["name"].AsString() : doc_.UniqueName(n.kind == Kind::Box ? "Box" : n.kind == Kind::Cylinder ? "Cylinder" : n.kind == Kind::Sphere ? "Sphere" : "Frame");
    if (n.name.size() > 128) return err("VALIDATION_ERROR", "name longer than 128 characters");
    if (p["parentId"].IsString() && !p["parentId"].AsString().empty()) {
      if (!doc_.Find(p["parentId"].AsString())) return err("NOT_FOUND", "parent not found");
      n.parent = p["parentId"].AsString();
    }
    if (p.Has("translation") && !ReadV3(p["translation"], &n.translation)) return err("VALIDATION_ERROR", "translation must be 3 finite numbers");
    if (p.Has("rotation") && !ReadQuat(p["rotation"], &n.rotation)) return err("VALIDATION_ERROR", "rotation must be a non-zero quaternion [x,y,z,w]");
    if (p.Has("scale")) { if (!ReadV3(p["scale"], &n.scale) || n.scale.x < 1e-6 || n.scale.y < 1e-6 || n.scale.z < 1e-6) return err("VALIDATION_ERROR", "scale must be 3 positive numbers"); }
    if (p.Has("color") && !ReadV3(p["color"], &n.color)) return err("VALIDATION_ERROR", "color must be 3 numbers in 0..1");
    Edit e;
    e.id = n.id;
    e.after = n;
    e.indexAfter = (int)doc_.nodes.size();
    doc_.nodes.push_back(n);
    std::string verr;
    if (!doc_.Validate(&verr)) return err("VALIDATION_ERROR", verr);
    c.edits.push_back(std::move(e));
    c.changed.push_back(n.id);
    c.label = "Create " + n.name;
    c.result = Json::MakeObject().Set("id", n.id).Set("name", n.name);
    c.mutated = true;
    selection_ = {n.id};
    return true;
  }
  if (t == "image.import") {
    if (c.imageBytes.empty()) return err("IMPORT_FAILED", c.stageErr.empty() ? "image import failed" : c.stageErr);
    auto img = std::make_shared<ImageAsset>();
    img->id = Sha256::Hex(c.imageBytes.data(), c.imageBytes.size());
    img->name = c.imageName;
    img->bytes = std::move(c.imageBytes);
    img->width = c.imageW;
    img->height = c.imageH;
    const std::string id = img->id;
    const auto w = img->width, h = img->height;
    doc_.images.emplace(id, std::move(img));  // content-addressed: importing the same picture twice is one asset; assets are not history
    Publish();
    c.result = Json::MakeObject().Set("id", id).Set("name", c.imageName).Set("width", (uint64_t)w).Set("height", (uint64_t)h);
    return true;
  }
  if (t == "scene.node.transform" || t == "scene.node.rename" || t == "scene.node.material" || t == "scene.node.visibility") {
    Node* n = nullptr;
    if (!needNode(p["id"].AsString(), &n)) return false;
    const Node old = *n;
    const int idx = doc_.IndexOf(old.id);
    if (t == "scene.node.transform") {
      if (p.Has("translation") && !ReadV3(p["translation"], &n->translation)) return err("VALIDATION_ERROR", "translation must be 3 finite numbers");
      if (p.Has("rotation") && !ReadQuat(p["rotation"], &n->rotation)) return err("VALIDATION_ERROR", "rotation must be a non-zero quaternion [x,y,z,w]");
      if (p.Has("rpy")) {
        Vec3 v;
        if (!ReadV3(p["rpy"], &v)) return err("VALIDATION_ERROR", "rpy must be 3 finite numbers (radians)");
        n->rotation = FromRpy(v.x, v.y, v.z);
      }
      if (p.Has("scale")) { if (!ReadV3(p["scale"], &n->scale) || n->scale.x < 1e-6 || n->scale.y < 1e-6 || n->scale.z < 1e-6) return err("VALIDATION_ERROR", "scale must be 3 positive numbers"); }
      c.label = "Transform " + n->name;
    } else if (t == "scene.node.rename") {
      std::string name = p["name"].AsString();
      if (name.empty() || name.size() > 128) return err("VALIDATION_ERROR", "name must be 1-128 characters");
      n->name = name;
      c.label = "Rename " + old.name;
    } else if (t == "scene.node.visibility") {
      if (!p["visible"].IsBool()) return err("VALIDATION_ERROR", "visible (true/false) is required");
      n->visible = p["visible"].AsBool();
      c.label = (n->visible ? "Show " : "Hide ") + n->name;
    } else {
      if (p.Has("graph")) {  // node-graph material: validated and compiled here, so a graph the renderer cannot show is refused with the node's name
        if (p["graph"].IsNull()) n->material.clear();
        else {
          MaterialDiag md;
          if (!p["graph"].IsObject() || !CompileMaterialGraph(p["graph"], [&](const std::string& id) { return doc_.images.count(id) != 0; }, nullptr, &md))
            return err("VALIDATION_ERROR", p["graph"].IsObject() ? md.message : "graph must be an object or null", Json::MakeObject().Set("entity", md.entity));
          n->material = p["graph"].Dump();
        }
      }
      if (p.Has("color") && !ReadV3(p["color"], &n->color)) return err("VALIDATION_ERROR", "color must be 3 numbers in 0..1");
      if (p.Has("roughness")) n->roughness = p["roughness"].AsNumber(-1);
      if (p.Has("metallic")) n->metallic = p["metallic"].AsNumber(-1);
      c.label = "Material " + n->name;
    }
    std::string verr;
    Node neu = *n;
    if (!doc_.Validate(&verr)) return err("VALIDATION_ERROR", verr);
    if (neu == old) return true;  // no-op: no revision bump, no history entry
    recordUpdate(old, neu, idx);
    return true;
  }
  if (t == "scene.node.reparent") {
    Node* n = nullptr;
    if (!needNode(p["id"].AsString(), &n)) return false;
    const Node old = *n;
    const int idx = doc_.IndexOf(old.id);
    std::string newParent = p["parentId"].IsString() ? p["parentId"].AsString() : "";
    if (!newParent.empty()) {
      if (!doc_.Find(newParent)) return err("NOT_FOUND", "parent not found");
      if (doc_.IsDescendant(newParent, old.id)) return err("VALIDATION_ERROR", "reparenting would create a cycle", Json::MakeObject().Set("id", old.id).Set("parentId", newParent));
    }
    if (newParent == old.parent) return true;
    const bool keepWorld = p["keepWorld"].IsBool() ? p["keepWorld"].AsBool() : true;
    Transform world = doc_.WorldOf(old.id);
    n->parent = newParent;
    if (keepWorld) {
      Transform pw = newParent.empty() ? Transform{{0, 0, 0}, {0, 0, 0, 1}} : doc_.WorldOf(newParent);
      Transform local = Compose(Inverse(pw), world);
      n->translation = local.t;
      n->rotation = local.q;
    }
    Node neu = *n;
    c.label = "Reparent " + neu.name;
    recordUpdate(old, neu, idx);
    return true;
  }
  if (t == "scene.node.delete") {
    const std::string id = p["id"].AsString();
    Node* n = nullptr;
    if (!needNode(id, &n)) return false;
    auto sub = doc_.SubtreeOf(id);
    if (sub.size() > 1 && !p["cascade"].AsBool()) {
      Json ids = Json::MakeArray();
      for (size_t i = 1; i < sub.size(); ++i) ids.Push(sub[i]);
      return err("HAS_DEPENDENTS", "node has " + std::to_string(sub.size() - 1) + " dependent node(s); pass cascade:true to delete them too",
                 Json::MakeObject().Set("dependentIds", std::move(ids)));
    }
    c.label = "Delete " + n->name;
    for (auto it = sub.rbegin(); it != sub.rend(); ++it) {  // children first
      int idx = doc_.IndexOf(*it);
      Edit e;
      e.id = *it;
      e.before = doc_.nodes[idx];
      e.indexBefore = idx;
      c.edits.push_back(std::move(e));
      c.changed.push_back(*it);
      doc_.nodes.erase(doc_.nodes.begin() + idx);
    }
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(), [&](const std::string& s) { return std::find(sub.begin(), sub.end(), s) != sub.end(); }), selection_.end());
    c.mutated = true;
    return true;
  }
  if (t == "scene.node.duplicate") {  // copies the node and everything below it; meshes share their (immutable) asset
    Node* src = nullptr;
    if (!needNode(p["id"].AsString(), &src)) return false;
    Vec3 offset{0.25, 0.25, 0};
    if (p.Has("offset") && !ReadV3(p["offset"], &offset)) return err("VALIDATION_ERROR", "offset must be 3 finite numbers");
    const auto sub = doc_.SubtreeOf(src->id);  // parents come before their children
    std::map<std::string, std::string> fresh;
    std::vector<Node> copies;
    for (const auto& oldId : sub) {
      Node n = *doc_.Find(oldId);
      fresh[oldId] = n.id = NewUuid();
      if (oldId == src->id) {
        n.translation = {n.translation.x + offset.x, n.translation.y + offset.y, n.translation.z + offset.z};
      } else {
        n.parent = fresh[n.parent];
      }
      copies.push_back(std::move(n));
    }
    c.label = "Duplicate " + src->name;
    for (auto& n : copies) {  // unique names, assigned one at a time so siblings in the copy do not clash with each other
      std::string base = n.name;
      n.name = doc_.UniqueName(base);
      Edit e;
      e.id = n.id;
      e.after = n;
      e.indexAfter = (int)doc_.nodes.size();
      doc_.nodes.push_back(n);
      c.edits.push_back(std::move(e));
      c.changed.push_back(n.id);
    }
    std::string verr;
    if (!doc_.Validate(&verr)) return err("VALIDATION_ERROR", verr);
    c.result = Json::MakeObject().Set("id", copies.front().id).Set("name", copies.front().name);
    c.mutated = true;
    selection_ = {copies.front().id};
    return true;
  }
  if (t == "scene.export") {
    if (!c.exportOk) return err("EXPORT_FAILED", c.exportErr.empty() ? "export failed" : c.exportErr);
    c.result = c.exportJson;
    return true;  // read-only: no revision, no history
  }
  if (t == "robot.import") {
    if (!c.robot) return err("IMPORT_FAILED", c.stageErr.empty() ? "import failed" : c.stageErr);
    const io::StagedRobot& rb = *c.robot;
    Json report = Json::MakeObject();
    report.Set("status", rb.status).Set("graphValid", rb.graphValid).Set("renderReady", rb.renderReady).Set("dynamicsReady", false).Set("source", rb.sourceFile).Set("robot", rb.name);
    report.Set("counts", Json::MakeObject().Set("links", (uint64_t)rb.links).Set("joints", (uint64_t)rb.joints).Set("visuals", (uint64_t)rb.visuals).Set("collisions", (uint64_t)rb.collisions)
                           .Set("decodedMeshes", (uint64_t)rb.meshesDecoded).Set("missingMeshes", (uint64_t)rb.meshesMissing));
    report.Set("triangles", (uint64_t)rb.triangles);
    Json dj = Json::MakeArray();
    std::string firstError;
    for (const auto& d : rb.diags) {
      Json o = Json::MakeObject();
      o.Set("severity", d.severity).Set("code", d.code).Set("stage", d.stage).Set("message", d.message);
      if (!d.entity.empty()) o.Set("entity", d.entity);
      if (!d.uri.empty()) o.Set("uri", d.uri);
      if (!d.remedy.empty()) o.Set("remedy", d.remedy);
      dj.Push(std::move(o));
      if (firstError.empty() && d.severity == "error") firstError = d.code + ": " + d.message;
    }
    report.Set("diagnostics", std::move(dj));
    if (rb.status == "failed" || rb.nodes.empty()) return err("IMPORT_FAILED", firstError.empty() ? "the URDF contains nothing that can be shown" : firstError, Json::MakeObject().Set("report", report));
    Vec3 base{0, 0, 0};
    if (p["placement"].IsString() && p["placement"].AsString() == "beside" && !doc_.nodes.empty()) {
      double mx = -1e30;
      for (const auto& n : doc_.nodes) mx = std::max(mx, doc_.WorldOf(n.id).t.x);
      base.x = mx + 1.5;  // beside what is already there (a robot is far larger than its origin)
    }
    for (const auto& a : rb.assets) doc_.assets.emplace(a->id, std::const_pointer_cast<const MeshAsset>(a));
    auto clip = [](std::string n) { if (n.empty()) n = "Link"; if (n.size() > 120) n.resize(120); return n; };
    std::vector<std::string> ids;
    Json madeIds = Json::MakeArray();
    auto add = [&](Node n) {
      Edit e;
      e.id = n.id;
      e.after = n;
      e.indexAfter = (int)doc_.nodes.size();
      c.edits.push_back(std::move(e));
      c.changed.push_back(n.id);
      madeIds.Push(n.id);
      doc_.nodes.push_back(std::move(n));
    };
    Node root;
    root.kind = Kind::Frame;
    root.id = NewUuid();
    root.name = doc_.UniqueName(clip(rb.name));
    root.translation = base;
    root.scale = {0.4, 0.4, 0.4};
    const std::string rootId = root.id;
    add(std::move(root));
    for (const auto& un : rb.nodes) {
      Node n;
      n.kind = un.kind;
      n.id = NewUuid();
      n.name = doc_.UniqueName(clip(un.name));
      n.parent = un.parent < 0 ? rootId : ids[(size_t)un.parent];
      n.translation = un.translation;
      n.rotation = un.rotation;
      n.scale = un.scale;
      n.color = un.color;
      n.joint = un.joint;
      if (un.kind == Kind::Mesh) n.asset = rb.assets[(size_t)un.asset]->id;
      ids.push_back(n.id);
      add(std::move(n));
    }
    std::string verr;
    if (!doc_.Validate(&verr)) return err("VALIDATION_ERROR", verr);
    for (const auto& d : rb.diags) c.diags.push_back({d.severity, d.code + ": " + d.message, d.entity});
    c.label = "Import robot " + rb.name;
    c.result = Json::MakeObject().Set("rootId", rootId).Set("ids", std::move(madeIds)).Set("report", std::move(report));
    c.mutated = true;
    selection_ = {rootId};
    return true;
  }
  if (t == "robot.joint.set") {
    Node* n = nullptr;
    if (!needNode(p["id"].AsString(), &n)) return false;
    if (n->joint.empty()) return err("VALIDATION_ERROR", "this node is not a robot link with a joint");
    if (!p["value"].IsNumber() || !std::isfinite(p["value"].AsNumber())) return err("VALIDATION_ERROR", "value (a finite number: radians or metres) is required");
    std::string perr;
    Json jj = Json::Parse(n->joint, &perr);
    const std::string type = jj["type"].AsString();
    if (type != "revolute" && type != "continuous" && type != "prismatic") return err("UNSUPPORTED", "a " + (type.empty() ? std::string("fixed") : type) + " joint does not move");
    const double v = p["value"].AsNumber();
    if (jj["limited"].AsBool() && (v < jj["lower"].AsNumber() - 1e-9 || v > jj["upper"].AsNumber() + 1e-9))
      return err("VALIDATION_ERROR", "value is outside the joint limits", Json::MakeObject().Set("lower", jj["lower"].AsNumber()).Set("upper", jj["upper"].AsNumber()));
    const Node old = *n;
    const int idx = doc_.IndexOf(old.id);
    Vec3 axis{jj["axis"].AsArray()[0].AsNumber(), jj["axis"].AsArray()[1].AsNumber(), jj["axis"].AsArray()[2].AsNumber()};
    const auto& ot = jj["origin"]["t"].AsArray();
    const auto& oq = jj["origin"]["q"].AsArray();
    Transform origin{{ot[0].AsNumber(), ot[1].AsNumber(), ot[2].AsNumber()}, {oq[0].AsNumber(), oq[1].AsNumber(), oq[2].AsNumber(), oq[3].AsNumber()}};
    Transform motion{{0, 0, 0}, {0, 0, 0, 1}};
    if (type == "prismatic") motion.t = {axis.x * v, axis.y * v, axis.z * v};
    else { const double s = std::sin(v / 2); motion.q = {axis.x * s, axis.y * s, axis.z * s, std::cos(v / 2)}; }
    const Transform local = Compose(origin, motion);  // T_parent_child(q) = T_parent_joint_origin * T_joint_motion(q)
    n->translation = local.t;
    n->rotation = Normalized(local.q);
    jj.Set("q", v);
    n->joint = jj.Dump();
    c.label = "Move joint " + jj["name"].AsString();
    Node neu = *n;
    recordUpdate(old, neu, idx);
    return true;
  }
  return err("UNSUPPORTED", "unknown command type '" + t + "'");
}

}  // namespace anishape::core
