// Auto-update from GitHub releases (V3 alpha.3). Check -> download -> verify SHA-256 -> launch the installer silently.
// Policy: HTTPS to GitHub hosts only (every redirect hop is checked), size limits, the installer is run only after its SHA-256
// matches the `.sha256` asset of the same release, and nothing is installed without the user pressing Install. The binaries are
// unsigned, so the hash protects against corruption and a mismatched asset, not against a compromised release.
#pragma once
#include <string>

namespace anishape::bridge {

/// {"ok":true,"current","available":bool,"version","tag","name","notes","installerName","installerUrl","hashUrl","prerelease"} or {"ok":false,"error"}.
std::string UpdateCheck(const std::string& currentVersion, bool allowPrerelease);
/// Downloads the installer and its .sha256 into destDir (created) and verifies it: {"ok":true,"path","sha256"} or {"ok":false,"error"}.
std::string UpdateDownload(const std::string& installerUrl, const std::string& hashUrl, const std::string& installerName, const std::string& destDir);
/// Starts a verified installer (`Anishape-Setup-*.exe /Q`) detached; the caller then quits the app. {"ok":true} or {"ok":false,"error"}.
std::string UpdateInstall(const std::string& installerPath);

}  // namespace anishape::bridge
