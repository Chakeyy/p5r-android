#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace nx::nvn {

// Consolidated mmap-ready shader bundle (<data_root>/spirv/shaders.pak).
// Layout (all little-endian):
//   [0 .. 64)                      FullPakHeader
//   [blobs_off .. res_off)         Content-deduplicated 4-byte-aligned SPIR-V blobs
//   [res_off .. index_off)         Minimal UTF-8 resource string pool (only shaders where apply_harness alters bindings)
//   [index_off .. total_size)      FullPakEntry[shader_count], sorted ascending by hash_key (O(log N) lookup)
constexpr uint32_t kFullPakMagic = 0x334B5053u;   // "SPK3"
constexpr uint32_t kFullPakVersion = 1u;
constexpr uint32_t kFullPakFlagOptimized = 1u << 0;
constexpr uint32_t kFullPakEntryHasRes = 1u << 0;
constexpr uint32_t kFullPakEntryOptimized = 1u << 1;

struct FullPakHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t shader_count;
    uint32_t unique_blobs;
    uint64_t index_off;
    uint64_t res_off;
    uint64_t res_size;
    uint64_t blobs_off;
    uint64_t total_size;
    uint32_t flags;
    uint32_t reserved;
};
static_assert(sizeof(FullPakHeader) == 64, "FullPakHeader must be 64 bytes");

struct FullPakEntry {
    uint64_t hash_key;
    uint64_t blob_off;
    uint32_t blob_size;
    uint32_t res_off;
    uint32_t res_len;
    uint32_t flags;
};
static_assert(sizeof(FullPakEntry) == 32, "FullPakEntry must be 32 bytes");

inline bool parse_shader_hash64(const char* s, size_t len, uint64_t& out) {
    if (len != 16) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < 16; i++) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint64_t d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
        else return false;
        v = (v << 4) | d;
    }
    out = v;
    return true;
}

struct PackShadersResult {
    uint32_t shader_count = 0;
    uint32_t unique_blobs = 0;
    uint32_t optimized_count = 0;
    uint32_t res_count = 0;
    uint64_t bytes_in = 0;
    uint64_t pak_bytes = 0;
    bool resumed_cleanup = false;
};

// Optimizes, deduplicates, and packs all loose <16-hex>.spv + results.tsv inside `spirv_dir`
// atomically into `<spirv_dir>/shaders.pak`. Crash-safe and resumable: if a verified `shaders.pak`
// already covers every remaining loose `.spv` file (e.g. cleanup was interrupted earlier), skips
// repacking and finishes parallel cleanup without overwriting `shaders.pak`.
bool pack_shaders_dir(const std::string& spirv_dir, int jobs, bool clean_loose,
                      const std::function<void(int, int)>& pack_progress,
                      const std::function<void(int, int)>& clean_progress,
                      PackShadersResult* out, std::string& error);

}  // namespace nx::nvn
