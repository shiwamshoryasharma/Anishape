// Document snapshot -> render scene (M2). Pure functions, unit-tested without a GPU.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../core/Document.h"
#include "../renderer/d3d12/Renderer.h"

namespace anishape::bridge {

/// Per-session runtime id (uint32) for a persistent node UUID. The renderer never sees UUIDs.
uint32_t RuntimeId(const std::string& uuid);
std::string UuidOf(uint32_t runtimeId);  // empty when unknown

/// Pixels for an image asset; installed by the host (Windows Imaging Component) so this library stays platform-free. Without one, image nodes render as their tint.
using ImageDecoder = std::function<std::shared_ptr<const render::ImageData>(const core::ImageAsset&)>;
void SetImageDecoder(ImageDecoder d);

/// World-space render objects for every node (document transforms are parent-local; node scale is geometry-only).
std::vector<render::SceneObject> BuildScene(const core::Document& doc);

/// Local transform that places a node at `worldPos/worldRot` under its parent (inverse of the BuildScene mapping).
core::Transform LocalFromWorld(const core::Document& doc, const std::string& parentId, const core::Transform& world);

}  // namespace anishape::bridge
