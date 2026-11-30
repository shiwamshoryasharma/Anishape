// Minimal, strict ZIP container used by the .anishape format (M2). Writes "stored" entries only; the reader refuses
// compressed, encrypted, ZIP64, duplicate, absolute, traversing or oversized entries (no decompression => no zip bombs).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace anishape::persist {

struct ArchiveEntry {
  std::string name;  // forward-slash relative path, UTF-8
  std::vector<uint8_t> data;
};

struct ArchiveLimits {
  size_t maxEntries = 4096;
  uint64_t maxEntryBytes = 256ull << 20;
  uint64_t maxTotalBytes = 1024ull << 20;
};

uint32_t Crc32(const uint8_t* d, size_t n, uint32_t crc = 0);
std::vector<uint8_t> WriteZip(const std::vector<ArchiveEntry>& entries);
bool ReadZip(const uint8_t* data, size_t size, std::vector<ArchiveEntry>* out, std::string* err, const ArchiveLimits& lim = {});
bool IsSafeEntryName(const std::string& name);

}  // namespace anishape::persist
