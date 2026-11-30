// .anishape v1 project files: save (atomic, verified), open (validated), autosave/recovery (M2).
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../core/Document.h"

namespace anishape::persist {

constexpr int kSchemaVersion = 1;

/// Writes `doc` to `path` atomically: temp file on the same volume -> flush -> re-read and verify -> replace.
/// On any failure the previous file is untouched and the temp file is removed.
bool SaveProject(const std::filesystem::path& path, const core::Document& doc, std::string* err);

/// Reads and fully validates a project. Newer schema versions, bad archives and invalid documents are refused.
bool OpenProject(const std::filesystem::path& path, core::Document* doc, std::string* err);
bool OpenProjectBytes(const std::vector<uint8_t>& bytes, core::Document* doc, std::string* err);
std::vector<uint8_t> SerializeProject(const core::Document& doc);

struct RecoveryItem {
  std::filesystem::path file;
  std::string projectId, name;
  uint64_t modifiedFileTime = 0;
};
/// Writes <dir>/<projectId>.autosave.anishape (atomic). Never touches the user's project file.
bool Autosave(const core::Document& doc, const std::filesystem::path& recoveryDir, std::string* err);
std::vector<RecoveryItem> ListRecovery(const std::filesystem::path& recoveryDir);
/// Keeps the `keep` most recent autosaves.
void PruneRecovery(const std::filesystem::path& recoveryDir, size_t keep);
std::filesystem::path DefaultRecoveryDir();  // %LOCALAPPDATA%\Anishape\recovery

}  // namespace anishape::persist
