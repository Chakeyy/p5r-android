// NVN shader stages -> offline-translated SPIR-V (nvn_shaders.h, docs/nvn/TRANSLATOR.md "Runtime side").
//
// The meaning of each binding comes from the translator's own naming and numbering (Ryujinx.Graphics.Shader,
// Translation/ResourceManager.cs): uniform buffers are "<stage>_c<k>" at binding stageSlot * 18 + 1 + k, storage
// buffers "<stage>_s<slot>", textures "<stage>_t_tcb_<word hex>" (handle in the texture bank c[2]) or
// "<stage>_t_cb<k>_<word hex>" (handle in c[k]), images "<stage>_i_..." likewise with a format suffix. The one thing
// neither the names nor the numbers carry is the c[0] offset a storage buffer's address was loaded from; that comes
// from the harness's results.tsv (apply_harness).
#include "nvn_shaders.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__aarch64__) && defined(__ARM_FEATURE_SHA2)
#include <arm_neon.h>
#endif

#ifndef NX_SHADERS_STANDALONE
#include <atomic>
#include <cerrno>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_set>
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <nx/runtime.h>

#include "nvn_shader_pak.h"
#include "nvn_spirv_opt.h"
#include "platform.h"
#include "vk_bridge.h"
#endif

namespace nx::nvn {

// ---- SHA-1 --------------------------------------------------------------------------------------------------------

namespace {

inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

inline uint32_t rd32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);  // little-endian host (arm64, x86-64), like the Switch
    return v;
}

}  // namespace

Sha1::Sha1() : h_{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0} {}

void Sha1::block(const uint8_t* p) {
#if defined(__aarch64__) && defined(__ARM_FEATURE_SHA2)
    const uint32x4_t k0 = vdupq_n_u32(0x5a827999u);
    const uint32x4_t k1 = vdupq_n_u32(0x6ed9eba1u);
    const uint32x4_t k2 = vdupq_n_u32(0x8f1bbcdcu);
    const uint32x4_t k3 = vdupq_n_u32(0xca62c1d6u);
    uint32x4_t abcd0 = vld1q_u32(&h_[0]);
    uint32_t e0 = h_[4];
    uint32x4_t abcd = abcd0;
    uint32_t e = e0;
    uint32x4_t m0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 0)));
    uint32x4_t m1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16)));
    uint32x4_t m2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 32)));
    uint32x4_t m3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 48)));
    auto rc = [&](uint32x4_t msg, uint32x4_t k) {
        uint32_t e_next = vsha1h_u32(vgetq_lane_u32(abcd, 0));
        abcd = vsha1cq_u32(abcd, e, vaddq_u32(msg, k));
        e = e_next;
    };
    auto rp = [&](uint32x4_t msg, uint32x4_t k) {
        uint32_t e_next = vsha1h_u32(vgetq_lane_u32(abcd, 0));
        abcd = vsha1pq_u32(abcd, e, vaddq_u32(msg, k));
        e = e_next;
    };
    auto rm = [&](uint32x4_t msg, uint32x4_t k) {
        uint32_t e_next = vsha1h_u32(vgetq_lane_u32(abcd, 0));
        abcd = vsha1mq_u32(abcd, e, vaddq_u32(msg, k));
        e = e_next;
    };
    auto su = [](uint32x4_t a, uint32x4_t b, uint32x4_t c, uint32x4_t d) {
        return vsha1su1q_u32(vsha1su0q_u32(a, b, c), d);
    };
    rc(m0, k0); m0 = su(m0, m1, m2, m3);
    rc(m1, k0); m1 = su(m1, m2, m3, m0);
    rc(m2, k0); m2 = su(m2, m3, m0, m1);
    rc(m3, k0); m3 = su(m3, m0, m1, m2);
    rc(m0, k0); m0 = su(m0, m1, m2, m3);
    rp(m1, k1); m1 = su(m1, m2, m3, m0);
    rp(m2, k1); m2 = su(m2, m3, m0, m1);
    rp(m3, k1); m3 = su(m3, m0, m1, m2);
    rp(m0, k1); m0 = su(m0, m1, m2, m3);
    rp(m1, k1); m1 = su(m1, m2, m3, m0);
    rm(m2, k2); m2 = su(m2, m3, m0, m1);
    rm(m3, k2); m3 = su(m3, m0, m1, m2);
    rm(m0, k2); m0 = su(m0, m1, m2, m3);
    rm(m1, k2); m1 = su(m1, m2, m3, m0);
    rm(m2, k2); m2 = su(m2, m3, m0, m1);
    rp(m3, k3); m3 = su(m3, m0, m1, m2);
    rp(m0, k3);
    rp(m1, k3);
    rp(m2, k3);
    rp(m3, k3);
    vst1q_u32(&h_[0], vaddq_u32(abcd, abcd0));
    h_[4] = e + e0;
#else
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) f = (b & c) | (~b & d), k = 0x5a827999;
        else if (i < 40) f = b ^ c ^ d, k = 0x6ed9eba1;
        else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8f1bbcdc;
        else f = b ^ c ^ d, k = 0xca62c1d6;
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d, d = c, c = rol(b, 30), b = a, a = t;
    }
    h_[0] += a, h_[1] += b, h_[2] += c, h_[3] += d, h_[4] += e;
#endif
}

void Sha1::update(const void* data, size_t size) {
    auto* p = static_cast<const uint8_t*>(data);
    bytes_ += size;
    if (used_) {
        size_t n = std::min(size, 64 - used_);
        std::memcpy(buf_ + used_, p, n);
        used_ += n, p += n, size -= n;
        if (used_ < 64) return;
        block(buf_);
        used_ = 0;
    }
    for (; size >= 64; p += 64, size -= 64) block(p);
    std::memcpy(buf_, p, size);
    used_ = size;
}

void Sha1::finish(uint8_t digest[20]) {
    uint64_t bits = bytes_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    pad = 0;
    while (used_ != 56) update(&pad, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; i++) len[i] = uint8_t(bits >> (56 - 8 * i));
    update(len, 8);
    for (int i = 0; i < 20; i++) digest[i] = uint8_t(h_[i / 4] >> (24 - 8 * (i % 4)));
}

std::string sha1_hex(const void* data, size_t size) {
    Sha1 s;
    s.update(data, size);
    uint8_t d[20];
    s.finish(d);
    static const char* kHex = "0123456789abcdef";
    std::string out(40, '0');
    for (int i = 0; i < 20; i++) out[2 * i] = kHex[d[i] >> 4], out[2 * i + 1] = kHex[d[i] & 15];
    return out;
}

std::string shader_hash(const uint8_t* code, uint32_t size) { return sha1_hex(code, size).substr(0, 16); }

// ---- control section ------------------------------------------------------------------------------------------------

ShaderControl read_control(const uint8_t* control) {
    ShaderControl c;
    c.valid = rd32(control) == kShaderControlMagic;
    c.program_size = rd32(control + 0x6f8);
    c.const_size = rd32(control + 0x6fc);
    c.const_offset = rd32(control + 0x700);
    c.code_size = rd32(control + 0x704);
    c.program_start = rd32(control + 0x708);
    for (int i = 0; i < 3; i++) c.local_size[i] = rd32(control + 0x748 + 4 * i);
    c.shared_size = rd32(control + 0x754);
    return c;
}

// ---- support buffer -------------------------------------------------------------------------------------------------

SupportBuffer support_buffer_defaults() {
    SupportBuffer sb;
    std::memset(&sb, 0, sizeof sb);
    for (auto& s : sb.render_scale) s[0] = 1.0f;  // Ryujinx's SupportBufferUpdater: (1, 0, 0, 0) for all 73
    return sb;
}

void support_buffer_set_viewport(SupportBuffer& sb, float width, float height, bool transform_disabled, float scale) {
    sb.render_scale[0][0] = scale;  // the render target's (NX_HUD_1080: 1.5); gl_FragCoord.xy is divided by it
    sb.viewport_inverse[0] = width != 0 ? scale * 2.0f / width : 0.0f;
    sb.viewport_inverse[1] = height != 0 ? scale * 2.0f / height : 0.0f;
    sb.viewport_inverse[2] = 1.0f;
    sb.viewport_inverse[3] = transform_disabled ? 1.0f : 0.0f;
    sb.viewport_size[0] = width;
    sb.viewport_size[1] = height < 0 ? -height : height;
    sb.viewport_size[2] = 1.0f;
    sb.viewport_size[3] = 0.0f;
}

// ---- one stage ------------------------------------------------------------------------------------------------------

namespace {

void classify_shader_flags(ShaderInfo& info) {
    info.is_p5r_bloom_blur = false;
    info.is_known_fullscreen_fs = false;
    info.is_copy_fs = false;
    info.is_passthrough_vs = false;
    info.is_p5r_refract_fs = false;
    if (info.stage == ShaderStage::Vertex) {
        bool has_buf = false;
        for (const DescriptorBinding& b : info.refl.bindings) {
            if (b.nvn.source == NvnSource::UniformBlock || b.nvn.source == NvnSource::StorageBuffer ||
                b.nvn.source == NvnSource::UniformAsStorage) {
                has_buf = true;
                break;
            }
        }
        info.is_passthrough_vs = !has_buf;
    } else if (info.stage == ShaderStage::Fragment && !info.refl.uses_discard) {
        const std::string_view h = info.hash;
        info.is_p5r_bloom_blur = (h == "bcb82de5fe6caa5d");
        info.is_copy_fs = (h == "a9abaff78b92b1b4");
        info.is_p5r_refract_fs = (h == "d3e70fa8c4ed8cb6");
        info.is_known_fullscreen_fs =
            info.is_p5r_bloom_blur ||
            h == "2064609ec50d2afe" ||  // Hi-Z R32F depth pyramid (6 passes/frame)
            h == "49bbf01085f5f666" ||  // scene upscale / color grade (1280x720)
            h == "313616b8dbbca7f9" ||  // tonemap / composite
            h == "dfe4e3fde76abd47" ||  // FXAA
            h == "292221e7fcea8c48" ||  // half-res downsample + bright-pass (2 MRT)
            h == "b82193e4d7196f5f" ||  // quarter-res downsample (2 MRT)
            h == "17b0f13bc4d11dc7" ||  // 15-tap separable DOF blur
            h == "97d688181ac63a5e" ||  // bloom combine
            h == "36a7ca45557070c5";    // wide bloom/lens blur
    }
}

}  // namespace

bool make_shader_info(const uint8_t* code, const uint8_t* control, std::vector<uint32_t> spirv,
                      const std::string* resources, ShaderInfo& out, std::string* error) {
    auto fail = [&](std::string why) {
        if (error) *error = std::move(why);
        return false;
    };
    out = ShaderInfo{};
    out.control = read_control(control);
    const ShaderControl& c = out.control;
    if (!c.valid) return fail("control section without magic 0x98761234");
    if (c.code_size == 0 || c.code_size > 16u << 20) return fail("implausible code block size");
    out.hash = shader_hash(code, c.code_size);
    if (!reflect_spirv(spirv.data(), spirv.size(), out.refl, error)) return false;
    out.stage = out.refl.stage;
    out.spirv = std::move(spirv);
    if (c.const_size) {
        if (uint64_t(c.const_offset) + c.const_size > c.code_size) return fail("constant data outside the code block");
        out.constants.assign(code + c.const_offset, code + c.const_offset + c.const_size);
    }
    if (out.stage == ShaderStage::Compute)
        for (int i = 0; i < 3; i++) out.local_size[i] = std::max<uint32_t>(1, c.local_size[i]);
    if (resources) {
        std::vector<HarnessResource> list;
        if (!parse_harness_resources(*resources, list)) return fail("unreadable resources record");
        if (!apply_harness(out.refl, list)) return fail("resources record does not match the SPIR-V");
    }
    classify_shader_flags(out);
    out.control_ready.store(true, std::memory_order_release);
    return true;
}

const char* stage_name(ShaderStage s) {
    switch (s) {
    case ShaderStage::Vertex: return "vertex";
    case ShaderStage::Fragment: return "fragment";
    case ShaderStage::Compute: return "compute";
    default: return "unknown";
    }
}

const char* source_name(NvnSource s) {
    switch (s) {
    case NvnSource::SupportBuffer: return "support buffer";
    case NvnSource::DriverConstants: return "c[0] driver constants";
    case NvnSource::ConstantData: return "c[1] constant data";
    case NvnSource::UniformBlock: return "uniform block";
    case NvnSource::StorageBuffer: return "storage buffer";
    case NvnSource::UniformAsStorage: return "uniform block (as storage)";
    case NvnSource::SamplerBinding: return "sampler binding";
    case NvnSource::ImageBinding: return "image binding";
    case NvnSource::HandleInUniform: return "handle in uniform block";
    default: return "unknown";
    }
}

// ---- the runtime cache ----------------------------------------------------------------------------------------------
#ifndef NX_SHADERS_STANDALONE

static_assert(uint32_t(DescriptorType::Sampler) == VK_DESCRIPTOR_TYPE_SAMPLER &&
                  uint32_t(DescriptorType::CombinedImageSampler) == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER &&
                  uint32_t(DescriptorType::SampledImage) == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE &&
                  uint32_t(DescriptorType::StorageImage) == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE &&
                  uint32_t(DescriptorType::UniformTexelBuffer) == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER &&
                  uint32_t(DescriptorType::StorageTexelBuffer) == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER &&
                  uint32_t(DescriptorType::UniformBuffer) == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER &&
                  uint32_t(DescriptorType::StorageBuffer) == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
              "DescriptorType mirrors VkDescriptorType");

uint64_t dynamic_uniform_bindings(const ShaderInfo* s);  // nvn_spirv_patch.cpp
uint64_t written_storage_bindings(const ShaderInfo* s);

namespace {

bool spirv_dce_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("NX_SPIRV_DCE");
        return !(e && e[0] == '0');
    }();
    return on;
}

std::atomic<uint64_t> g_dce_shaders{0}, g_dce_words_in{0}, g_dce_words_out{0};

bool read_whole(const std::string& path, std::string& out) {
    FILE* f = plat::fopen_utf8(path, "rb");
    if (!f) return false;
    plat::fseek64(f, 0, SEEK_END);
    int64_t size = plat::ftell64(f);
    out.resize(size > 0 ? size_t(size) : 0);
    bool ok = size >= 0 && plat::read_at(f, 0, out.data(), out.size()) == out.size();
    std::fclose(f);
    return ok;
}

// Append-only mmap-backed hot shader bundle (<data_root>/spirv/shaders_cache.pak).
// Eliminates thousands of Android FUSE open()/stat() calls inside the 29K-file spirv/ directory.
// Format: 16-byte header {magic="SPK1", version=1, reserved=0} followed by sequential records:
//   PakRecHeader {rec_magic="PSHR", size, hash[16]} + `size` bytes of SPIR-V words (starting with 0x07230203).
// NX_SHADER_PAK=0 disables and reads loose .spv files directly.
// Consolidated mmap-backed full shader bundle (<data_root>/spirv/shaders.pak, format SPK3).
// Lock-free O(log N) lookup straight in mmap, zero heap hash map, zero results.tsv parsing.
struct FullShaderPak {
    static constexpr uint32_t kSpirvMagic = 0x07230203u;
    std::once_flag init_flag;
    const uint8_t* mapped = nullptr;
    size_t mapped_size = 0;
    int mapped_fd = -1;
    const FullPakEntry* entries = nullptr;
    uint32_t count = 0;
    uint32_t unique_blobs = 0;
    const uint8_t* res_base = nullptr;
    uint64_t res_size = 0;
    std::atomic<uint64_t> hits{0}, misses{0};

    void ensure_init(const std::string& dir) {
        std::call_once(init_flag, [&] {
#if !defined(_WIN32)
            // Only honor NX_SHADER_PAK=0 for shaders.pak if loose files (results.tsv) are still present;
            // otherwise a packed install must still mount shaders.pak so shaders remain loadable.
            if (const char* e = std::getenv("NX_SHADER_PAK"); e && e[0] == '0') {
                struct stat loose_st{};
                if (stat((dir + "results.tsv").c_str(), &loose_st) == 0) return;
            }
            const std::string path = dir + "shaders.pak";
            int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) return;
            struct stat st{};
            if (fstat(fd, &st) != 0 || st.st_size < int64_t(sizeof(FullPakHeader))) {
                close(fd);
                return;
            }
            const size_t fsz = size_t(st.st_size);
            void* p = mmap(nullptr, fsz, PROT_READ, MAP_PRIVATE, fd, 0);
            if (p == MAP_FAILED) {
                close(fd);
                return;
            }
            const auto* bytes = static_cast<const uint8_t*>(p);
            FullPakHeader hdr{};
            std::memcpy(&hdr, bytes, sizeof hdr);
            if (hdr.magic != kFullPakMagic || hdr.version != kFullPakVersion || hdr.shader_count == 0 ||
                hdr.total_size != fsz || hdr.blobs_off != sizeof(FullPakHeader) || hdr.res_off < hdr.blobs_off ||
                hdr.index_off < hdr.res_off + hdr.res_size || (hdr.index_off & 7u) != 0 ||
                hdr.index_off + uint64_t(hdr.shader_count) * sizeof(FullPakEntry) != fsz) {
                munmap(p, fsz);
                close(fd);
                log("nvn: shader pak (full): ignored invalid %s", path.c_str());
                return;
            }
            mapped = bytes;
            mapped_size = fsz;
            mapped_fd = fd;
            entries = reinterpret_cast<const FullPakEntry*>(bytes + hdr.index_off);
            count = hdr.shader_count;
            unique_blobs = hdr.unique_blobs;
            res_base = bytes + hdr.res_off;
            res_size = hdr.res_size;
            log("nvn: shader pak (full): mapped %u shaders (%u unique, %.1f MB, res %llu B) from %s",
                count, unique_blobs, double(fsz) / (1024.0 * 1024.0), (unsigned long long)res_size, path.c_str());
#else
            (void)dir;
#endif
        });
    }

    bool is_mapped() const { return mapped != nullptr; }

    bool lookup(const std::string& dir, const std::string& hash, std::vector<uint32_t>& words,
                bool& has_res, std::string& res_out) {
        ensure_init(dir);
        if (!mapped || !entries || count == 0) return false;
        uint64_t key = 0;
        if (!parse_shader_hash64(hash.data(), hash.size(), key)) return false;
        const FullPakEntry* end = entries + count;
        const FullPakEntry* it = std::lower_bound(
            entries, end, key, [](const FullPakEntry& e, uint64_t k) { return e.hash_key < k; });
        if (it == end || it->hash_key != key) {
            misses.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (it->blob_off < sizeof(FullPakHeader) || it->blob_size < 20 || (it->blob_size & 3u) != 0 ||
            it->blob_off + it->blob_size > mapped_size || uint64_t(it->res_off) + it->res_len > res_size) {
            misses.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        uint32_t magic = 0;
        std::memcpy(&magic, mapped + it->blob_off, 4);
        if (magic != kSpirvMagic) {
            misses.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        words.resize(it->blob_size / 4);
        std::memcpy(words.data(), mapped + it->blob_off, it->blob_size);
        has_res = (it->res_len > 0);
        if (has_res)
            res_out.assign(reinterpret_cast<const char*>(res_base + it->res_off), it->res_len);
        else
            res_out.clear();
        hits.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    void finish_prewarm() {
#if !defined(_WIN32)
        if (!mapped) return;
        const uint64_t h = hits.load(std::memory_order_relaxed);
        const uint64_t m = misses.load(std::memory_order_relaxed);
        if (h || m)
            log("nvn: shader pak (full): prewarm %llu pak hits, %llu misses",
                (unsigned long long)h, (unsigned long long)m);
        if (mapped_size) madvise(const_cast<uint8_t*>(mapped), mapped_size, MADV_DONTNEED);
#endif
    }
};

FullShaderPak& full_shader_pak() {
    static FullShaderPak p;
    return p;
}

struct ShaderPak {
    static constexpr uint32_t kFileMagic = 0x314B5053u;   // "SPK1"
    static constexpr uint32_t kPakVersion = 3u;           // v3: dominator mem2reg + GVN/CSE + DCE
    static constexpr uint32_t kRecMagic = 0x52485350u;    // "PSHR"
    static constexpr uint32_t kSpirvMagic = 0x07230203u;
    struct FileHeader {
        uint32_t magic;
        uint32_t version;
        uint64_t reserved;
    };
    struct RecHeader {
        uint32_t rec_magic;
        uint32_t size;
        char hash[16];
    };
    struct Entry {
        uint64_t off;
        uint32_t size;
    };
    struct PendingRec {
        char hash[16];
        std::vector<uint32_t> words;
    };

    std::once_flag init_flag;
    bool enabled = false;
    std::string path;
    // Immutable after call_once init(): safe for lock-free concurrent reads from prewarm + replay threads.
    const uint8_t* mapped = nullptr;
    size_t mapped_size = 0;
    int mapped_fd = -1;
    std::unordered_map<uint64_t, Entry> index;

    std::mutex pending_lock;
    std::unordered_set<uint64_t> queued_keys;
    std::vector<PendingRec> pending;
    uint64_t last_flush_ns = 0;
    std::atomic<bool> flush_in_flight{false};
    std::mutex write_lock;
    uint64_t disk_end = 0;

    std::atomic<uint64_t> hits{0}, misses{0};

    static bool parse_hex64(const char* s, size_t len, uint64_t& out) {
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

    void ensure_init(const std::string& dir) {
        std::call_once(init_flag, [&] {
#if !defined(_WIN32)
            if (const char* e = std::getenv("NX_SHADER_PAK"); e && e[0] == '0') return;
            if (!spirv_dce_enabled()) return;
            path = dir + "shaders_cache.pak";
            enabled = true;
            int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) return;
            struct stat st{};
            if (fstat(fd, &st) != 0 || st.st_size < int64_t(sizeof(FileHeader))) {
                close(fd);
                return;
            }
            size_t fsz = size_t(st.st_size);
            void* p = mmap(nullptr, fsz, PROT_READ, MAP_PRIVATE, fd, 0);
            if (p == MAP_FAILED) {
                close(fd);
                return;
            }
            const auto* bytes = static_cast<const uint8_t*>(p);
            FileHeader fh{};
            std::memcpy(&fh, bytes, sizeof fh);
            if (fh.magic != kFileMagic || fh.version != kPakVersion) {
                munmap(p, fsz);
                close(fd);
                return;
            }
            uint64_t off = sizeof(FileHeader);
            index.reserve(2048);
            while (off + sizeof(RecHeader) <= fsz) {
                RecHeader rh{};
                std::memcpy(&rh, bytes + off, sizeof rh);
                if (rh.rec_magic != kRecMagic || rh.size < 20 || (rh.size & 3u) != 0 || rh.size > (16u << 20)) break;
                const uint64_t data_off = off + sizeof(RecHeader);
                if (data_off + rh.size > fsz) break;
                uint32_t magic = 0;
                std::memcpy(&magic, bytes + data_off, 4);
                if (magic != kSpirvMagic) break;
                uint64_t key = 0;
                if (parse_hex64(rh.hash, 16, key)) index.emplace(key, Entry{data_off, rh.size});
                off = data_off + rh.size;
            }
            if (off < fsz) {
                // Trim any partial record left by an earlier crash BEFORE keeping the read-only mmap active.
                munmap(p, fsz);
                close(fd);
                int wfd = open(path.c_str(), O_RDWR | O_CLOEXEC);
                if (wfd >= 0) {
                    if (ftruncate(wfd, off_t(off)) != 0) off = 0;
                    close(wfd);
                } else {
                    off = 0;
                }
                index.clear();
                if (off < sizeof(FileHeader)) return;
                fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
                if (fd < 0) return;
                p = mmap(nullptr, size_t(off), PROT_READ, MAP_PRIVATE, fd, 0);
                if (p == MAP_FAILED) {
                    close(fd);
                    return;
                }
                bytes = static_cast<const uint8_t*>(p);
                fsz = size_t(off);
                uint64_t roff = sizeof(FileHeader);
                while (roff + sizeof(RecHeader) <= fsz) {
                    RecHeader rh{};
                    std::memcpy(&rh, bytes + roff, sizeof rh);
                    const uint64_t data_off = roff + sizeof(RecHeader);
                    if (rh.rec_magic != kRecMagic || data_off + rh.size > fsz) break;
                    uint64_t key = 0;
                    if (parse_hex64(rh.hash, 16, key)) index.emplace(key, Entry{data_off, rh.size});
                    roff = data_off + rh.size;
                }
            }
            mapped = bytes;
            mapped_size = fsz;
            mapped_fd = fd;
            disk_end = fsz;
            log("nvn: shader pak: mapped %zu shaders (%.1f MB) from %s", index.size(), double(fsz) / (1024.0 * 1024.0),
                path.c_str());
#else
            (void)dir;
#endif
        });
    }

    bool lookup(const std::string& dir, const std::string& hash, std::vector<uint32_t>& words) {
        ensure_init(dir);
        if (!mapped) return false;
        uint64_t key = 0;
        if (!parse_hex64(hash.data(), hash.size(), key)) return false;
        auto it = index.find(key);
        if (it == index.end()) return false;
        words.resize(it->second.size / 4);
        std::memcpy(words.data(), mapped + it->second.off, it->second.size);
        hits.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    void queue_append(const std::string& hash, const std::vector<uint32_t>& words) {
        if (!enabled || hash.size() != 16 || words.size() < 5 || words[0] != kSpirvMagic) return;
        uint64_t key = 0;
        if (!parse_hex64(hash.data(), hash.size(), key)) return;
        if (index.count(key)) return;
        misses.fetch_add(1, std::memory_order_relaxed);
        bool trigger = false;
        {
            std::lock_guard lk(pending_lock);
            if (queued_keys.size() >= 8192 || !queued_keys.insert(key).second) return;
            PendingRec rec;
            std::memcpy(rec.hash, hash.data(), 16);
            rec.words = words;
            pending.push_back(std::move(rec));
            const uint64_t now = plat::monotonic_ns();
            if (pending.size() >= 64 && now - last_flush_ns >= 15ULL * 1'000'000'000ULL) {
                last_flush_ns = now;
                trigger = true;
            }
        }
        if (trigger) flush_async();
    }

    void flush_async() {
#if !defined(_WIN32)
        if (!enabled || path.empty()) return;
        if (flush_in_flight.exchange(true, std::memory_order_acq_rel)) return;
        std::thread([this] {
            plat::set_thread_name("shader-pak-wr");
            plat::pin_current_thread_to_little_cores("shader-pak-wr");
            plat::set_thread_priority(15);
            for (;;) {
                std::vector<PendingRec> batch;
                {
                    std::lock_guard lk(pending_lock);
                    if (pending.empty()) break;
                    batch.swap(pending);
                }
                std::lock_guard wlk(write_lock);
                int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0660);
                if (fd < 0) break;
                auto pwrite_all = [&](uint64_t pos, const uint8_t* p, size_t n) -> bool {
                    while (n) {
                        ssize_t r = pwrite(fd, p, n, off_t(pos));
                        if (r < 0 && errno == EINTR) continue;
                        if (r <= 0) return false;
                        p += r, pos += uint64_t(r), n -= size_t(r);
                    }
                    return true;
                };
                bool ok = true;
                if (disk_end == 0) {
                    if (ftruncate(fd, 0) != 0) ok = false;
                    FileHeader fh{kFileMagic, kPakVersion, 0ull};
                    if (ok && pwrite_all(0, reinterpret_cast<const uint8_t*>(&fh), sizeof fh))
                        disk_end = sizeof fh;
                    else
                        ok = false;
                }
                std::vector<uint8_t> chunk;
                chunk.reserve(1u << 20);
                size_t wrote_cnt = 0;
                uint64_t wrote_bytes = 0;
                auto flush_chunk = [&]() -> bool {
                    if (chunk.empty()) return true;
                    if (!pwrite_all(disk_end, chunk.data(), chunk.size())) return false;
                    disk_end += chunk.size();
                    wrote_bytes += chunk.size();
                    chunk.clear();
                    return true;
                };
                for (const PendingRec& rec : batch) {
                    if (!ok) break;
                    const uint32_t sz = uint32_t(rec.words.size() * 4);
                    if (chunk.size() + sizeof(RecHeader) + sz > (2u << 20)) ok = flush_chunk();
                    if (!ok) break;
                    RecHeader rh{kRecMagic, sz, {}};
                    std::memcpy(rh.hash, rec.hash, 16);
                    const size_t at = chunk.size();
                    chunk.resize(at + sizeof rh + sz);
                    std::memcpy(chunk.data() + at, &rh, sizeof rh);
                    std::memcpy(chunk.data() + at + sizeof rh, rec.words.data(), sz);
                    wrote_cnt++;
                }
                if (ok) ok = flush_chunk();
#if defined(__linux__)
                posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
                close(fd);
                if (ok && wrote_cnt > 0) {
                    log("nvn: shader pak: appended %zu shaders (+%.1f MB, total %.1f MB)", wrote_cnt,
                        double(wrote_bytes) / (1024.0 * 1024.0), double(disk_end) / (1024.0 * 1024.0));
                }
                std::vector<uint8_t>().swap(chunk);
                plat::purge_heap();
            }
            flush_in_flight.store(false, std::memory_order_release);
        }).detach();
#endif
    }

    void finish_prewarm() {
#if !defined(_WIN32)
        const uint64_t h = hits.load(std::memory_order_relaxed);
        const uint64_t m = misses.load(std::memory_order_relaxed);
        if (h || m) log("nvn: shader pak: prewarm %llu pak hits, %llu loose .spv reads",
                        (unsigned long long)h, (unsigned long long)m);
        const uint64_t dce_n = g_dce_shaders.load(std::memory_order_relaxed);
        const uint64_t dce_in = g_dce_words_in.load(std::memory_order_relaxed);
        const uint64_t dce_out = g_dce_words_out.load(std::memory_order_relaxed);
        if (dce_n && dce_in) {
            log("nvn: spirv dce: optimized %llu shaders (%.2f MB -> %.2f MB, -%.1f%%; NX_SPIRV_DCE=0 to disable)",
                (unsigned long long)dce_n, double(dce_in * 4) / (1024.0 * 1024.0),
                double(dce_out * 4) / (1024.0 * 1024.0), 100.0 * double(dce_in - dce_out) / double(dce_in));
        }
        if (mapped && mapped_size) {
            madvise(const_cast<uint8_t*>(mapped), mapped_size, MADV_DONTNEED);
        }
        flush_async();
#endif
    }
};

ShaderPak& shader_pak() {
    static ShaderPak p;
    return p;
}

bool read_shader_spv(const std::string& dir, const std::string& hash, std::vector<uint32_t>& words,
                     bool& pak_has_res, std::string& pak_res, bool& from_full_pak) {
    pak_has_res = false;
    pak_res.clear();
    from_full_pak = false;
    const bool dce_on = spirv_dce_enabled();
    full_shader_pak().ensure_init(dir);
    if (dce_on && full_shader_pak().lookup(dir, hash, words, pak_has_res, pak_res)) {
        from_full_pak = true;
        return true;
    }
    if (dce_on && shader_pak().lookup(dir, hash, words)) return true;
    std::string bytes;
    if (read_whole(dir + hash + ".spv", bytes) && (bytes.size() & 3u) == 0 && bytes.size() >= 20) {
        words.resize(bytes.size() / 4);
        std::memcpy(words.data(), bytes.data(), bytes.size());
        if (dce_on) {
            const uint64_t before_w = words.size();
            std::vector<uint32_t> opt = words;
            if (optimize_spirv_dce(opt)) {
                ShaderReflection check_refl;
                if (reflect_spirv(opt.data(), opt.size(), check_refl, nullptr)) {
                    g_dce_shaders.fetch_add(1, std::memory_order_relaxed);
                    g_dce_words_in.fetch_add(before_w, std::memory_order_relaxed);
                    g_dce_words_out.fetch_add(opt.size(), std::memory_order_relaxed);
                    words.swap(opt);
                }
            }
            if (!full_shader_pak().is_mapped()) shader_pak().queue_append(hash, words);
        }
        return true;
    }
    // If NX_SPIRV_DCE=0 was set after loose .spv files were cleaned, still load from shaders.pak.
    if (!dce_on && full_shader_pak().lookup(dir, hash, words, pak_has_res, pak_res)) {
        from_full_pak = true;
        return true;
    }
    return false;
}

struct Cache {
    std::mutex lock;
    std::unordered_map<std::string, std::unique_ptr<ShaderInfo>> by_hash;  // null: no usable .spv (logged once)
    std::unordered_map<std::string, std::string> resources;                // results.tsv, hash -> resources
    bool resources_loaded = false;
};

Cache& cache() {
    static Cache c;
    return c;
}

std::atomic<uint64_t> g_shader_epoch{0};

void ensure_resources_loaded(Cache& k, const std::string& dir) {
    if (k.resources_loaded) return;
    k.resources_loaded = true;
    std::string text;
    if (read_whole(dir + "results.tsv", text))
        log("nvn: %zu shader records from %sresults.tsv", parse_results_tsv(text, k.resources), dir.c_str());
    else
        log("nvn: no %sresults.tsv: storage buffers of translated shaders cannot be bound", dir.c_str());
}

void populate_control(ShaderInfo& info, const uint8_t* code, const ShaderControl& c) {
    if (info.control_ready.load(std::memory_order_acquire) || info.control.valid) return;
    if (c.const_size && uint64_t(c.const_offset) + c.const_size <= c.code_size) {
        info.constants.assign(code + c.const_offset, code + c.const_offset + c.const_size);
    }
    if (info.stage == ShaderStage::Compute) {
        for (int i = 0; i < 3; i++) info.local_size[i] = std::max<uint32_t>(1, c.local_size[i]);
    }
    info.control = c;
    info.control_ready.store(true, std::memory_order_release);
    g_shader_epoch.fetch_add(1, std::memory_order_release);
}

}  // namespace

uint64_t shader_epoch() { return g_shader_epoch.load(std::memory_order_acquire); }

void shader_pak_finish_prewarm() {
    full_shader_pak().finish_prewarm();
    shader_pak().finish_prewarm();
}

const ShaderInfo* shader_by_hash(const std::string& hash) {
    Cache& k = cache();
    std::lock_guard lk(k.lock);
    auto it = k.by_hash.find(hash);
    return it == k.by_hash.end() ? nullptr : it->second.get();
}

const ShaderInfo* shader_for_prewarm(const std::string& hash) {
    if (hash.empty()) return nullptr;
    Cache& k = cache();
    {
        std::lock_guard lk(k.lock);
        if (auto it = k.by_hash.find(hash); it != k.by_hash.end()) return it->second.get();
    }
    std::string dir = plat::data_root() + "/spirv/";
    std::vector<uint32_t> words;
    bool has_res = false;
    bool from_full_pak = false;
    std::string res_str;
    if (!read_shader_spv(dir, hash, words, has_res, res_str, from_full_pak)) {
        std::lock_guard lk(k.lock);
        k.by_hash.emplace(hash, nullptr);
        return nullptr;
    }
    if (!from_full_pak) {
        std::lock_guard lk(k.lock);
        ensure_resources_loaded(k, dir);
        auto res = k.resources.find(hash);
        if (res != k.resources.end()) {
            has_res = true;
            res_str = res->second;
        }
    }
    auto info = std::make_unique<ShaderInfo>();
    info->hash = hash;
    std::string error;
    if (!reflect_spirv(words.data(), words.size(), info->refl, &error)) {
        std::lock_guard lk(k.lock);
        k.by_hash.emplace(hash, nullptr);
        return nullptr;
    }
    info->stage = info->refl.stage;
    info->spirv = std::move(words);
    if (info->stage == ShaderStage::Compute) {
        for (int i = 0; i < 3; i++) info->local_size[i] = std::max<uint32_t>(1, info->refl.local_size[i]);
    }
    if (has_res) {
        std::vector<HarnessResource> list;
        if (!parse_harness_resources(res_str, list) || !apply_harness(info->refl, list)) {
            std::lock_guard lk(k.lock);
            k.by_hash.emplace(hash, nullptr);
            return nullptr;
        }
    }
    classify_shader_flags(*info);
    info->dynamic_uniforms = dynamic_uniform_bindings(info.get());
    info->written_storage = written_storage_bindings(info.get());
    info->masks_known = true;

    std::lock_guard lk(k.lock);
    auto [it, inserted] = k.by_hash.emplace(hash, nullptr);
    if (inserted) {
        it->second = std::move(info);
        g_shader_epoch.fetch_add(1, std::memory_order_release);
    }
    return it->second.get();
}

const ShaderInfo* shader_for(uint64_t code_host, uint64_t control) {
    if (!code_host || !control) return nullptr;
    auto* ctrl = reinterpret_cast<const uint8_t*>(control);
    ShaderControl c = read_control(ctrl);
    if (!c.valid || c.code_size == 0 || c.code_size > 16u << 20) {
        log("nvn: shader control %llx: bad section (magic %08x, code size %#x)", (unsigned long long)control,
            rd32(ctrl), c.code_size);
        return nullptr;
    }
    auto* code = reinterpret_cast<const uint8_t*>(code_host);
    std::string hash = shader_hash(code, c.code_size);

    Cache& k = cache();
    {
        std::lock_guard lk(k.lock);
        if (auto it = k.by_hash.find(hash); it != k.by_hash.end()) {
            if (it->second) populate_control(*it->second, code, c);
            return it->second.get();
        }
    }
    std::string dir = plat::data_root() + "/spirv/";
    std::vector<uint32_t> words;
    bool has_res = false;
    bool from_full_pak = false;
    std::string res_str;
    if (!read_shader_spv(dir, hash, words, has_res, res_str, from_full_pak)) {
        std::lock_guard lk(k.lock);
        if (k.by_hash.emplace(hash, nullptr).second) {
            log("nvn: shader %s (code %#x bytes, control %llx): no %s%s.spv", hash.c_str(), c.code_size,
                (unsigned long long)control, dir.c_str(), hash.c_str());
            if (std::getenv("NX_DUMP_SHADER_MISSES")) {  // for translating shaders the offline inventory missed
                std::string out = plat::data_root() + "/shader_misses/";
                plat::make_dirs(out);
                if (FILE* f = plat::fopen_utf8(out + "code_" + hash + ".bin", "wb")) {
                    std::fwrite(code, 1, c.code_size, f);
                    std::fclose(f);
                }
                if (FILE* f = plat::fopen_utf8(out + "ctrl_" + hash + ".bin", "wb")) {
                    std::fwrite(ctrl, 1, 0x880, f);
                    std::fclose(f);
                }
            }
        }
        return nullptr;
    }
    if (!from_full_pak) {
        std::lock_guard lk(k.lock);
        ensure_resources_loaded(k, dir);
        auto res = k.resources.find(hash);
        if (res != k.resources.end()) {
            has_res = true;
            res_str = res->second;
        }
    }
    auto info = std::make_unique<ShaderInfo>();
    std::string error;
    const std::string* record = has_res ? &res_str : nullptr;
    if (!make_shader_info(code, ctrl, std::move(words), record, *info, &error)) {
        log("nvn: shader %s: %s", hash.c_str(), error.c_str());
        std::lock_guard lk(k.lock);
        k.by_hash.emplace(hash, nullptr);
        return nullptr;
    }
    if (g_trace)
        log("nvn: shader %s %s: %zu bindings, %zu inputs, %zu outputs, c[1] %u bytes", hash.c_str(),
            stage_name(info->stage), info->refl.bindings.size(), info->refl.inputs.size(), info->refl.outputs.size(),
            uint32_t(info->constants.size()));
    classify_shader_flags(*info);
    info->dynamic_uniforms = dynamic_uniform_bindings(info.get());
    info->written_storage = written_storage_bindings(info.get());
    info->masks_known = true;

    std::lock_guard lk(k.lock);
    auto [it, inserted] = k.by_hash.emplace(hash, nullptr);
    if (inserted) {
        it->second = std::move(info);
        g_shader_epoch.fetch_add(1, std::memory_order_release);
    } else if (it->second) {
        populate_control(*it->second, code, c);
    }
    return it->second.get();
}

#endif  // NX_SHADERS_STANDALONE

}  // namespace nx::nvn
