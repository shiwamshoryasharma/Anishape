// Scene / robot export (alpha.4): glTF binary (.glb), Wavefront OBJ (+MTL), binary STL, USD (ASCII .usda) and URDF (+ STL meshes).
// All writers work from an immutable Document snapshot (never under the document lock), keep metres and the document's Z-up frame except
// where the format demands otherwise (glTF is Y-up: a root node converts), and report what a format cannot carry as warnings.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "../core/Document.h"

namespace anishape::io {

struct ExportOptions {
  std::string rootId;      // empty = the whole document, else this node and everything below it
  double stlScale = 1000;  // STL has no unit: 1000 = millimetres (the usual convention), 1 = metres
};

struct ExportStats {
  size_t nodes = 0, geometries = 0;
  uint64_t triangles = 0;
  std::vector<std::string> files;     // every file written (names only)
  std::vector<std::string> warnings;  // what the target format could not represent
};

bool ExportGlb(const core::Document& d, const ExportOptions& o, const std::filesystem::path& file, ExportStats* st, std::string* err);
bool ExportObj(const core::Document& d, const ExportOptions& o, const std::filesystem::path& file, ExportStats* st, std::string* err);
bool ExportSceneStl(const core::Document& d, const ExportOptions& o, const std::filesystem::path& file, ExportStats* st, std::string* err);
bool ExportUsda(const core::Document& d, const ExportOptions& o, const std::filesystem::path& file, ExportStats* st, std::string* err);
/// Writes <file> and a sibling folder "<stem>_meshes" with one binary STL (metres) per distinct mesh asset.
bool ExportUrdf(const core::Document& d, const ExportOptions& o, const std::filesystem::path& file, ExportStats* st, std::string* err);

/// "glb" | "obj" | "stl" | "usda" | "urdf" | "" from the extension (case-insensitive; ".usd" is written as ASCII USD).
std::string DetectExportFormat(const std::filesystem::path& p);
bool ExportByFormat(const std::string& format, const core::Document& d, const ExportOptions& o, const std::filesystem::path& file, ExportStats* st, std::string* err);

}  // namespace anishape::io
