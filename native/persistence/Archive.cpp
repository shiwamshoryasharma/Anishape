#include "Archive.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace anishape::persist {

uint32_t Crc32(const uint8_t* d, size_t n, uint32_t crc) {
  static uint32_t table[256];
  if (!table[1]) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t v = i;
      for (int k = 0; k < 8; ++k) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
      table[i] = v;
    }
  }
  crc = ~crc;
  for (size_t i = 0; i < n; ++i) crc = table[(crc ^ d[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

static void P16(std::vector<uint8_t>& o, uint16_t v) { o.push_back(v & 0xFF); o.push_back(v >> 8); }
static void P32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back((v >> (8 * i)) & 0xFF); }
static uint16_t G16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t G32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

bool IsSafeEntryName(const std::string& n) {
  if (n.empty() || n.size() > 255) return false;
  if (n.front() == '/' || n.back() == '/') return false;
  for (unsigned char c : n) if (c == '\\' || c == ':' || c == 0 || c < 0x20) return false;
  size_t i = 0;
  while (i <= n.size()) {  // reject "." and ".." path segments
    size_t j = n.find('/', i);
    std::string seg = n.substr(i, j == std::string::npos ? std::string::npos : j - i);
    if (seg.empty() || seg == "." || seg == "..") return false;
    if (j == std::string::npos) break;
    i = j + 1;
  }
  return true;
}

std::vector<uint8_t> WriteZip(const std::vector<ArchiveEntry>& entries) {
  std::vector<uint8_t> out, central;
  for (const auto& e : entries) {
    const uint32_t crc = Crc32(e.data.data(), e.data.size());
    const uint32_t offset = (uint32_t)out.size();
    P32(out, 0x04034b50); P16(out, 20); P16(out, 0x0800); P16(out, 0); P16(out, 0); P16(out, 0x0021);
    P32(out, crc); P32(out, (uint32_t)e.data.size()); P32(out, (uint32_t)e.data.size()); P16(out, (uint16_t)e.name.size()); P16(out, 0);
    out.insert(out.end(), e.name.begin(), e.name.end());
    out.insert(out.end(), e.data.begin(), e.data.end());
    P32(central, 0x02014b50); P16(central, 20); P16(central, 20); P16(central, 0x0800); P16(central, 0); P16(central, 0); P16(central, 0x0021);
    P32(central, crc); P32(central, (uint32_t)e.data.size()); P32(central, (uint32_t)e.data.size()); P16(central, (uint16_t)e.name.size());
    P16(central, 0); P16(central, 0); P16(central, 0); P16(central, 0); P32(central, 0); P32(central, offset);
    central.insert(central.end(), e.name.begin(), e.name.end());
  }
  const uint32_t cdOffset = (uint32_t)out.size();
  out.insert(out.end(), central.begin(), central.end());
  P32(out, 0x06054b50); P16(out, 0); P16(out, 0); P16(out, (uint16_t)entries.size()); P16(out, (uint16_t)entries.size());
  P32(out, (uint32_t)central.size()); P32(out, cdOffset); P16(out, 0);
  return out;
}

bool ReadZip(const uint8_t* d, size_t size, std::vector<ArchiveEntry>* out, std::string* err, const ArchiveLimits& lim) {
  auto fail = [&](const std::string& m) { if (err) *err = "archive: " + m; return false; };
  if (size < 22) return fail("too small to be a zip");
  if (size > 0xFFFFFFF0ull) return fail("ZIP64 / oversized archives are not supported");
  size_t eocd = std::string::npos;
  const size_t lo = size > 22 + 65535 ? size - 22 - 65535 : 0;
  for (size_t i = size - 22 + 1; i-- > lo;) if (G32(d + i) == 0x06054b50) { eocd = i; break; }
  if (eocd == std::string::npos) return fail("end-of-central-directory record not found");
  const uint16_t count = G16(d + eocd + 10);
  const uint32_t cdSize = G32(d + eocd + 12), cdOff = G32(d + eocd + 16);
  if (G16(d + eocd + 4) != 0 || G16(d + eocd + 6) != 0) return fail("multi-disk archives are not supported");
  if (count > lim.maxEntries) return fail("too many entries");
  if ((uint64_t)cdOff + cdSize > eocd) return fail("central directory out of range");
  std::set<std::string> seen;
  uint64_t total = 0;
  size_t p = cdOff;
  std::vector<ArchiveEntry> res;
  for (uint16_t i = 0; i < count; ++i) {
    if (p + 46 > cdOff + cdSize || G32(d + p) != 0x02014b50) return fail("corrupt central directory");
    const uint16_t flags = G16(d + p + 8), method = G16(d + p + 10);
    const uint32_t crc = G32(d + p + 16), csize = G32(d + p + 20), usize = G32(d + p + 24);
    const uint16_t nlen = G16(d + p + 28), xlen = G16(d + p + 30), clen = G16(d + p + 32);
    const uint32_t lho = G32(d + p + 42);
    if (p + 46 + nlen + xlen + clen > cdOff + cdSize) return fail("corrupt central directory entry");
    std::string name((const char*)d + p + 46, nlen);
    p += 46 + nlen + xlen + clen;
    if (flags & 1) return fail("encrypted entries are not supported: " + name);
    if (method != 0) return fail("compressed entries are not supported: " + name);
    if (csize != usize) return fail("inconsistent sizes: " + name);
    if (usize == 0xFFFFFFFFu || csize == 0xFFFFFFFFu || lho == 0xFFFFFFFFu) return fail("ZIP64 entries are not supported");
    if (!IsSafeEntryName(name)) return fail("unsafe entry name '" + name + "'");
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (!seen.insert(lower).second) return fail("duplicate entry '" + name + "'");
    if (usize > lim.maxEntryBytes || (total += usize) > lim.maxTotalBytes) return fail("entry or archive too large");
    if ((uint64_t)lho + 30 > cdOff || G32(d + lho) != 0x04034b50) return fail("bad local header for " + name);
    const uint16_t lnlen = G16(d + lho + 26), lxlen = G16(d + lho + 28);
    const uint64_t dataOff = (uint64_t)lho + 30 + lnlen + lxlen;
    if (lnlen != nlen || std::memcmp(d + lho + 30, name.data(), nlen) != 0) return fail("local/central name mismatch for " + name);
    if (dataOff + usize > cdOff) return fail("entry data out of range: " + name);
    if (Crc32(d + dataOff, usize) != crc) return fail("CRC mismatch in " + name);
    ArchiveEntry e;
    e.name = std::move(name);
    e.data.assign(d + dataOff, d + dataOff + usize);
    res.push_back(std::move(e));
  }
  *out = std::move(res);
  return true;
}

}  // namespace anishape::persist
