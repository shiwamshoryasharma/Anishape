#include "DocumentBridge.h"

#include <windows.h>
#include <shobjidl.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <future>
#include <mutex>
#include <thread>

#include "../persistence/Project.h"
#include "ImageDecode.h"
#include "SceneBuild.h"

#pragma comment(lib, "ole32.lib")

namespace fs = std::filesystem;

#ifdef ANISHAPE_CAD
#include "../cad/Cad.h"
#endif

namespace anishape::bridge {

using core::Json;

#ifdef ANISHAPE_CAD
static void InstallCadHooks(core::DocumentService& d) {
  auto outcome = [](cad::BuildResult&& b, bool withProps) {
    core::CadOutcome o;
    o.ok = b.ok;
    o.mesh = std::move(b.mesh);
    for (auto& x : b.diagnostics) o.diagnostics.push_back({x.severity, x.message, x.entity});
    if (b.ok && withProps) {
      o.props = Json::MakeObject().Set("volume", b.props.volume).Set("area", b.props.area)
                    .Set("boundsMin", Json(Json::Array{b.props.boundsMin[0], b.props.boundsMin[1], b.props.boundsMin[2]}))
                    .Set("boundsMax", Json(Json::Array{b.props.boundsMax[0], b.props.boundsMax[1], b.props.boundsMax[2]}));
    }
    return o;
  };
  d.cadBuild = [outcome](const Json& f, const std::string& n) { return outcome(cad::Build(f, n), true); };
  d.cadExportStep = [](const Json& f, const std::string& p, std::string* e) { return cad::ExportStep(f, p, e); };
  d.cadExportDrawing = [](const Json& f, const std::string& t, const std::string& p, Json* info, std::string* e) {
    cad::DrawingInfo di;
    if (!cad::ExportDrawing(f, t, p, &di, e)) return false;
    *info = Json::MakeObject().Set("format", di.format).Set("scale", di.scale).Set("widthMm", di.widthMm).Set("depthMm", di.depthMm).Set("heightMm", di.heightMm).Set("lines", (uint64_t)di.lines);
    return true;
  };
  d.cadImportStep = [outcome](const std::string& p) { return outcome(cad::ImportStep(p), false); };
}
#endif

core::DocumentService& Doc() {
  static core::DocumentService d;
  static const bool hooked = [] {
    d.imageProbe = [](const std::vector<uint8_t>& b, uint32_t* w, uint32_t* h, std::string* e) { return ProbeImage(b, w, h, e); };
    SetImageDecoder([](const core::ImageAsset& a) -> std::shared_ptr<const render::ImageData> { return DecodeImage(a.bytes); });
#ifdef ANISHAPE_CAD
    InstallCadHooks(d);
#endif
    return true;
  }();
  (void)hooked;
  return d;
}

namespace {
std::mutex g_pathMu;
std::string g_path;

std::string Utf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
std::wstring Wide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
fs::path ToPath(const std::string& s) { return fs::path(Wide(s)); }

std::string Fail(const std::string& err, bool cancelled = false) {
  return Json::MakeObject().Set("ok", false).Set("error", err).Set("cancelled", cancelled).Dump();
}
std::string Ok(Json extra = Json::MakeObject()) { return extra.Set("ok", true).Dump(); }

void SetPath(const std::string& p) { std::lock_guard l(g_pathMu); g_path = p; }

/// Native Open/Save dialog on its own STA thread. Returns "" when cancelled.
std::string PickPath(bool save, const std::string& suggested, int kind = 0) {
  std::promise<std::string> pr;
  auto fut = pr.get_future();
  std::thread([&pr, save, suggested, kind] {
    std::string result;
    if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
      IFileDialog* dlg = nullptr;
      if (SUCCEEDED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST));
        COMDLG_FILTERSPEC projectSpec[] = {{L"Anishape project (*.anishape)", L"*.anishape"}};
        COMDLG_FILTERSPEC meshSpec[] = {{L"3D models, robots and USD (*.stl;*.obj;*.gltf;*.glb;*.dae;*.step;*.stp;*.urdf;*.usda;*.usd;*.usdz)", L"*.stl;*.obj;*.gltf;*.glb;*.dae;*.step;*.stp;*.urdf;*.usda;*.usd;*.usdz"}, {L"All files", L"*.*"}};
        COMDLG_FILTERSPEC stepSpec[] = {{L"STEP (*.step)", L"*.step;*.stp"}};
        COMDLG_FILTERSPEC stlSpec[] = {{L"STL (*.stl)", L"*.stl"}};
        if (kind == 1) dlg->SetFileTypes(2, meshSpec);
        else if (kind == 2) { dlg->SetFileTypes(1, stepSpec); dlg->SetDefaultExtension(L"step"); }
        else if (kind == 3) { dlg->SetFileTypes(1, stlSpec); dlg->SetDefaultExtension(L"stl"); }
        else if (kind == 4) {  // whole scene or selection: the chosen file type decides the format
          COMDLG_FILTERSPEC sceneSpec[] = {{L"USD (*.usda)", L"*.usda;*.usd"}, {L"glTF binary (*.glb)", L"*.glb"}, {L"URDF robot (*.urdf)", L"*.urdf"}, {L"Wavefront OBJ (*.obj)", L"*.obj"}, {L"STL, all parts merged (*.stl)", L"*.stl"}};
          dlg->SetFileTypes(5, sceneSpec);
          dlg->SetDefaultExtension(L"usda");
        }
        else if (kind == 5) { COMDLG_FILTERSPEC s5[] = {{L"URDF robot (*.urdf)", L"*.urdf"}}; dlg->SetFileTypes(1, s5); dlg->SetDefaultExtension(L"urdf"); }
        else if (kind == 8) { COMDLG_FILTERSPEC s8[] = {{L"Pictures (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff)", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff"}, {L"All files", L"*.*"}}; dlg->SetFileTypes(2, s8); }
        else if (kind == 7) { COMDLG_FILTERSPEC s7[] = {{L"SVG drawing (*.svg)", L"*.svg"}, {L"DXF drawing (*.dxf)", L"*.dxf"}}; dlg->SetFileTypes(2, s7); dlg->SetDefaultExtension(L"svg"); }
        else if (kind == 6) { COMDLG_FILTERSPEC s6[] = {{L"USD (*.usda)", L"*.usda;*.usd"}}; dlg->SetFileTypes(1, s6); dlg->SetDefaultExtension(L"usda"); }
        else { dlg->SetFileTypes(1, projectSpec); dlg->SetDefaultExtension(L"anishape"); }
        if (save && !suggested.empty()) dlg->SetFileName(Wide(suggested).c_str());
        HWND owner = FindWindowW(nullptr, L"Anishape");
        if (SUCCEEDED(dlg->Show(owner))) {
          IShellItem* item = nullptr;
          if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) { result = Utf8(p); CoTaskMemFree(p); }
            item->Release();
          }
        }
        dlg->Release();
      }
      CoUninitialize();
    }
    pr.set_value(result);
  }).detach();
  return fut.get();
}

std::atomic<bool> g_autosaveStarted{false};
}  // namespace

std::string CurrentProjectPath() { std::lock_guard l(g_pathMu); return g_path; }

std::string PickExportFile(int kind, const std::string& suggested) {
  const std::string p = PickPath(true, suggested, kind);
  return p.empty() ? Fail("cancelled", true) : Ok(Json::MakeObject().Set("path", p));
}

std::string PickImageFile() {
  const std::string p = PickPath(false, "", 8);
  return p.empty() ? Fail("cancelled", true) : Ok(Json::MakeObject().Set("path", p));
}

std::string PickMeshFile() {
  const std::string p = PickPath(false, "", 1);
  return p.empty() ? Fail("cancelled", true) : Ok(Json::MakeObject().Set("path", p));
}

std::string SettingsGet() {
  std::error_code ec;
  const auto p = persist::DefaultRecoveryDir().parent_path() / "settings.json";
  std::ifstream f(p, std::ios::binary);
  if (!f) return "{}";
  std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  std::string perr;
  return core::Json::Parse(s, &perr).IsObject() && perr.empty() && s.size() < (1 << 16) ? s : std::string("{}");
}

std::string SettingsSet(const std::string& json) {
  std::string perr;
  if (json.size() > (1 << 16) || !core::Json::Parse(json, &perr).IsObject() || !perr.empty()) return Fail("settings must be a JSON object");
  std::error_code ec;
  const auto p = persist::DefaultRecoveryDir().parent_path() / "settings.json";
  fs::create_directories(p.parent_path(), ec);
  const auto tmp = p.parent_path() / "settings.json.tmp";
  { std::ofstream f(tmp, std::ios::binary | std::ios::trunc); f.write(json.data(), (std::streamsize)json.size()); if (!f) return Fail("cannot write settings"); }
  fs::rename(tmp, p, ec);
  return ec ? Fail("cannot write settings") : Ok();
}

std::string ProjectNew() {
  core::Document d;
  d.meta.projectId = core::NewUuid();
  Doc().Load(std::move(d));
  SetPath("");
  return Ok();
}

std::string ProjectOpen(const std::string& path) {
  std::string p = path.empty() ? PickPath(false, "") : path;
  if (p.empty()) return Fail("cancelled", true);
  core::Document d;
  std::string err;
  if (!persist::OpenProject(ToPath(p), &d, &err)) return Fail(err);
  Doc().Load(std::move(d), true);
  SetPath(p);
  return Ok(Json::MakeObject().Set("path", p));
}

std::string ProjectSave(const std::string& path, bool saveAs) {
  auto snap = Doc().Snapshot();
  std::string target = path;
  if (target.empty() && !saveAs) target = CurrentProjectPath();
  if (target.empty()) {
    target = PickPath(true, snap->meta.name + ".anishape");
    if (target.empty()) return Fail("cancelled", true);
  }
  std::string err;
  if (!persist::SaveProject(ToPath(target), *snap, &err)) return Fail(err);
  Doc().MarkSavedHash(snap->Hash());  // the document may already have moved on; only what was written counts as saved
  SetPath(target);
  std::error_code ec;
  fs::remove(persist::DefaultRecoveryDir() / (snap->meta.projectId + ".autosave.anishape"), ec);
  return Ok(Json::MakeObject().Set("path", target));
}

std::string AutosaveNow() {
  auto snap = Doc().Snapshot();
  std::string err;
  if (!persist::Autosave(*snap, persist::DefaultRecoveryDir(), &err)) return Fail(err);
  return Ok();
}

std::string RecoveryList() {
  Json arr = Json::MakeArray();
  for (const auto& r : persist::ListRecovery(persist::DefaultRecoveryDir()))
    arr.Push(Json::MakeObject().Set("file", Utf8(r.file.wstring())).Set("projectId", r.projectId).Set("name", r.name));
  return Json::MakeObject().Set("ok", true).Set("items", std::move(arr)).Dump();
}

std::string RecoveryRestore(const std::string& file) {
  core::Document d;
  std::string err;
  if (!persist::OpenProject(ToPath(file), &d, &err)) return Fail(err);
  Doc().Load(std::move(d), false);  // restored work is unsaved by definition
  SetPath("");
  return Ok();
}

std::string RecoveryDiscard(const std::string& file) {
  std::error_code ec;
  fs::remove(ToPath(file), ec);
  return Ok();
}

void StartAutosave() {
  if (g_autosaveStarted.exchange(true)) return;
  std::thread([] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(20));
      if (!Doc().Dirty()) continue;
      for (int attempt = 0; attempt < 4; ++attempt) {  // a virus scanner or indexer can briefly lock the fresh temp file; retry soon instead of waiting a full interval
        if (AutosaveNow().find("\"ok\":true") != std::string::npos) break;
        std::this_thread::sleep_for(std::chrono::seconds(2));
      }
    }
  }).detach();
}

}  // namespace anishape::bridge
