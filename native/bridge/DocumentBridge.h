// Process-wide document service + project operations (dialogs, save/open, autosave, recovery) for the host (M2).
#pragma once
#include <string>

#include "../core/DocumentService.h"

namespace anishape::bridge {

core::DocumentService& Doc();

// Each returns a JSON object string: {"ok":true,...} or {"ok":false,"error":"...","cancelled":bool}.
std::string ProjectNew();
std::string ProjectOpen(const std::string& path);                   // empty path => native open dialog
std::string ProjectSave(const std::string& path, bool saveAs);       // empty path => current file, else save dialog
std::string PickExportFile(int kind, const std::string& suggestedName);  // save dialog: kind 2 = STEP, 3 = STL; {"ok":true,"path"} or cancelled
std::string PickMeshFile();                                          // native open dialog for .stl/.obj/.gltf/.glb/.dae; {"ok":true,"path"} or cancelled
std::string AutosaveNow();
std::string RecoveryList();
std::string RecoveryRestore(const std::string& file);
std::string RecoveryDiscard(const std::string& file);
std::string CurrentProjectPath();
void StartAutosave();  // 20 s interval while the document is dirty; never touches the user's file

}  // namespace anishape::bridge
