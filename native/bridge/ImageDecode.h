// Picture decoding through the Windows Imaging Component (PNG, JPEG, BMP, GIF, TIFF, WebP/HEIF when the codec is installed).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../renderer/d3d12/Renderer.h"

namespace anishape::bridge {

/// Checks that `bytes` is a decodable picture and reports its size (first frame).
bool ProbeImage(const std::vector<uint8_t>& bytes, uint32_t* width, uint32_t* height, std::string* err);
/// Decodes the first frame to R8G8B8A8; pictures larger than `maxDim` on a side are scaled down. Null on failure.
std::shared_ptr<render::ImageData> DecodeImage(const std::vector<uint8_t>& bytes, uint32_t maxDim = 4096);

}  // namespace anishape::bridge
