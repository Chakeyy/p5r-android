// NVN sampler states as Vulkan samplers (split from nvn_pipeline.cpp).
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#if defined(__aarch64__)
#include <arm_acle.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <sys/auxv.h>
#endif
#define USE_ARM_CRC32 1
#endif

#include "nvn_flat_map.h"
#include "nvn_pipeline.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

VkSamplerAddressMode vk_wrap(uint32_t w) {  // NVN: 0 clamp, 1 repeat, 2 mirror clamp, 3 mirror clamp to edge,
    switch (w) {                            // 4 mirror clamp to border, 5 clamp to border, 6 mirrored repeat, 7 edge
        case 1: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        case 2:
        case 3:
        case 4: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        case 5: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case 6: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}

}  // namespace

// ---- samplers -------------------------------------------------------------------------------------------------------

namespace {
std::atomic<float> g_lod_bias_add{0.0f};
std::atomic<float> g_aniso_cap{1.0f};
std::atomic<int> g_mali_trilinear_mode{1};
std::atomic<uint32_t> g_sampler_cfg_gen{0};
}  // namespace

void sampler_refresh_config() {
    const char* le = std::getenv("NX_LOD_BIAS");
    const float lod = std::clamp(le ? float(std::atof(le)) : 0.0f, -2.0f, 4.0f);
    const char* ae = std::getenv("NX_MAX_ANISO");
#if defined(__ANDROID__)
    const float def_aniso = is_mali() ? 1.0f : 2.0f;
#else
    const float def_aniso = 16.0f;
#endif
    const float aniso = std::clamp(ae ? float(std::atof(ae)) : def_aniso, 1.0f, 16.0f);
    // NX_MALI_TRILINEAR:
    //   0: force MIPMAP_MODE_NEAREST everywhere (fastest on Mali Valhall, visible mip seams)
    //   1: allow MIPMAP_MODE_LINEAR everywhere (default: avoids mipmap pop lines on P5R curbs & light rays)
    //   2: allow MIPMAP_MODE_LINEAR on 3D depth-tested draws only
    //   3: allow MIPMAP_MODE_LINEAR on 3D base/secondary diffuse slots (bindings 128-130) & BC7 maps only
    int def_trilin = 1;
    const char* te = std::getenv("NX_MALI_TRILINEAR");
    const int trilin = (te && *te && std::strcmp(te, "auto") != 0) ? std::clamp(std::atoi(te), 0, 3) : def_trilin;
    const uint32_t prev_gen = g_sampler_cfg_gen.load(std::memory_order_relaxed);
    if (prev_gen == 0 || lod != g_lod_bias_add.load(std::memory_order_relaxed) ||
        aniso != g_aniso_cap.load(std::memory_order_relaxed) ||
        trilin != g_mali_trilinear_mode.load(std::memory_order_relaxed)) {
        g_lod_bias_add.store(lod, std::memory_order_relaxed);
        g_aniso_cap.store(aniso, std::memory_order_relaxed);
        g_mali_trilinear_mode.store(trilin, std::memory_order_relaxed);
        g_sampler_cfg_gen.fetch_add(1, std::memory_order_release);
    }
}

uint32_t sampler_config_gen() {
    uint32_t g = g_sampler_cfg_gen.load(std::memory_order_acquire);
    if (g == 0) {
        sampler_refresh_config();
        g = g_sampler_cfg_gen.load(std::memory_order_acquire);
    }
    return g;
}

VkSampler sampler_for(const SamplerInfo& s, bool shadow, bool biased, bool trilinear_slot) {
    if (g_sampler_cfg_gen.load(std::memory_order_acquire) == 0) sampler_refresh_config();
    const uint32_t cfg_gen = g_sampler_cfg_gen.load(std::memory_order_relaxed);
    // Asked per texture binding of every draw: the key is the state's bytes, flags, and config generation.
    using Key = ByteKey<sizeof(SamplerInfo) + 7>;
    static FlatMap<Key, VkSampler, ByteKeyHash> cache = [] {
        FlatMap<Key, VkSampler, ByteKeyHash> m;
        m.reserve(256);
        return m;
    }();
    struct SamplerFastSlot {
        Key key{};
        VkSampler sampler = VK_NULL_HANDLE;
    };
    static thread_local SamplerFastSlot s_fast[8]{};

    Key key;
    std::memcpy(key.b, &s, sizeof s);
    key.b[sizeof s] = shadow ? '1' : '0';
    key.b[sizeof s + 1] = biased ? '1' : '0';
    key.b[sizeof s + 2] = trilinear_slot ? '1' : '0';
    std::memcpy(key.b + sizeof s + 3, &cfg_gen, 4);

    const size_t fidx = ByteKeyHash{}(key) & 7u;
    if (s_fast[fidx].sampler && std::memcmp(s_fast[fidx].key.b, key.b, sizeof(key.b)) == 0)
        return s_fast[fidx].sampler;

    auto it = cache.find(key);
    if (it != cache.end()) {
        s_fast[fidx] = {key, it->second};
        return it->second;
    }
    VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    // NVN min filter: 0 nearest, 1 linear, 2 nearest mip nearest, 3 linear mip nearest, 4 nearest mip linear,
    // 5 linear mip linear; mag: 0 nearest, 1 linear.
    uint32_t m = s.min_filter;
    ci.minFilter = (m == 1 || m == 3 || m == 5) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.magFilter = s.mag_filter == 1 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    const int trilin = g_mali_trilinear_mode.load(std::memory_order_relaxed);
    const bool allow_trilinear =
        (trilin == 1) || (trilin == 2 && biased) || (trilin == 3 && biased && trilinear_slot);
    ci.mipmapMode =
        ((m == 4 || m == 5) && allow_trilinear) ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = vk_wrap(s.wrap[0]);
    ci.addressModeV = vk_wrap(s.wrap[1]);
    ci.addressModeW = vk_wrap(s.wrap[2]);
    // Graphics quality (the P5R launcher's preset): NX_LOD_BIAS=<f> is added to the bias of mipmapped samplers (a
    // smaller mip: less texture bandwidth, softer surfaces) of the 3D draws only (`biased`: the draw tests depth): the
    // 2D ones (menus, HUD) keep their sharpness.
    const float lod_bias_add = g_lod_bias_add.load(std::memory_order_relaxed);
    ci.mipLodBias = s.lod_bias + (m >= 2 && biased ? lod_bias_add : 0.0f);
    // Games pass lod_min -1000 ("no limit"); Metal wants lodMinClamp >= 0, and a negative one made the glyph
    // sampler return 0 (all text invisible).
    ci.minLod = m <= 1 ? 0.0f : std::max(0.0f, s.lod_min);
    ci.maxLod = m <= 1 ? 0.25f : std::max(ci.minLod, s.lod_max);  // no mipmapping: level 0 only
    // NX_MAX_ANISO=<n>: anisotropic filtering at most n taps (1: off). Refreshed on relaunch via sampler_refresh_config().
    const float aniso_cap = g_aniso_cap.load(std::memory_order_relaxed);
    ci.maxAnisotropy = std::min(s.max_anisotropy, aniso_cap);
    ci.anisotropyEnable = ci.maxAnisotropy > 1.0f;
    ci.compareEnable = shadow;
    ci.compareOp = shadow ? vk_compare(s.compare_func) : VK_COMPARE_OP_ALWAYS;
    bool white = s.border[3] > 0.5f && s.border[0] > 0.5f;
    ci.borderColor = white ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE
                     : s.border[3] > 0.5f ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK
                                          : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    VkSampler sm = VK_NULL_HANDLE;
    p_vkCreateSampler(vk_device(), &ci, nullptr, &sm);
    cache[key] = sm;
    s_fast[fidx] = {key, sm};
    return sm;
}

// ---- pitch-linear texture contents (moved from nvn_pipeline.cpp) ------------------------------------------------

// Fast memory hashing for buffer verification. On AArch64 with CRC32 extension,
// hardware __crc32cd operates at 1 cycle per 8 bytes across 4 unrolled streams.
#if defined(USE_ARM_CRC32)
__attribute__((target("crc")))
static uint64_t hash_memory_crc32(const uint8_t* p, uint64_t size) {
    uint32_t c0 = 0xFFFFFFFF, c1 = 0xFFFFFFFF, c2 = 0xFFFFFFFF, c3 = 0xFFFFFFFF;
    const uint64_t n = size / 32;
    const uint64_t* w = reinterpret_cast<const uint64_t*>(p);
    for (uint64_t k = 0; k < n; k++) {
        c0 = __crc32cd(c0, w[4 * k + 0]);
        c1 = __crc32cd(c1, w[4 * k + 1]);
        c2 = __crc32cd(c2, w[4 * k + 2]);
        c3 = __crc32cd(c3, w[4 * k + 3]);
    }
    for (uint64_t k = n * 4; k < size / 8; k++) {
        c0 = __crc32cd(c0, w[k]);
    }
    for (uint64_t k = (size & ~7ull); k < size; k++) {
        c0 = __crc32cb(c0, p[k]);
    }
    const uint32_t lo = c0 ^ c1;
    const uint32_t hi = c2 ^ c3;
    return (uint64_t(hi) << 32) | lo;
}
#endif

uint64_t hash_memory(const uint8_t* p, uint64_t size) {
#if defined(USE_ARM_CRC32)
#if defined(__linux__) || defined(__ANDROID__)
    static const bool s_has_crc32 = (getauxval(AT_HWCAP) & (1UL << 7)) != 0;
    if (__builtin_expect(s_has_crc32, 1)) return hash_memory_crc32(p, size);
#else
    return hash_memory_crc32(p, size);
#endif
#endif
    uint64_t h[4] = {0x9E3779B97F4A7C15ull, 1, 2, 3}, n = size / 32;
    const uint64_t* w = reinterpret_cast<const uint64_t*>(p);
    for (uint64_t k = 0; k < n; k++)
        for (int l = 0; l < 4; l++) h[l] = (h[l] ^ w[4 * k + l]) * 0x100000001B3ull + (h[l] >> 29);
    uint64_t r = h[0] ^ h[1] * 3 ^ h[2] * 5 ^ h[3] * 7;
    for (uint64_t k = n * 4; k < size / 8; k++) r = (r ^ w[k]) * 0x100000001B3ull + (r >> 29);
    return r;
}

// A pitch-linear texture the GPU does not write: did the CPU change it since the last upload?
// NX_TRACE_VIDEO: what the film's planes (pitch-linear, 640x360 and more) went through.
bool film_plane(const Texture& t) { return t.stride && uint64_t(t.width) * t.height >= 640 * 360; }
void film_trace(const Texture& t, const char* what, uint64_t a, uint64_t b) {
    static long left = std::getenv("NX_TRACE_VIDEO") ? 6 * std::atol(std::getenv("NX_TRACE_VIDEO")) : 0;
    if (left <= 0 || !film_plane(t)) return;
    left--;
    log("movie trace: check %llx %ux%u %s %llu %llu (watched %d, hash %llx, image %p up %d) at %.1f ms",
        (unsigned long long)t.memory, t.width, t.height, what, (unsigned long long)a, (unsigned long long)b,
        int(t.watched), (unsigned long long)t.content_hash, (void*)t.image.get(), t.image ? int(t.image->uploaded) : -1,
        double(plat::monotonic_ns() % 1000000000000ull) / 1e6);
}

void check_linear_content(Texture& t) {
    // Every 4th presented frame at most (every 4th submit was about every frame, ~1 ms); a new glyph shows 3 frames late.
    uint64_t frame = g_frame.load(std::memory_order_relaxed) + 1;
    if (film_plane(t) && t.image && !t.image->rendered && t.hashed_submit && t.hashed_submit + 1 > frame)
        film_trace(t, "skipped (checked this frame)", t.hashed_submit, frame);
    static const uint64_t hash_small = [] {
        const char* e = std::getenv("NX_HASH_SMALL");
        return e ? std::strtoull(e, nullptr, 10) : 0;
    }();
    bool small = hash_small && t.storage_size <= hash_small;
    // Film-sized pitch-linear planes (P5R's NV12 chroma, under 1 MB) every frame: a new picture each frame.
    if ((!t.stride && !small) || !t.memory || !t.image || t.image->rendered ||
        (t.hashed_submit && t.hashed_submit + (t.watched || film_plane(t) ? 1 : 4) > frame))
        return;
    t.hashed_submit = frame;
    // 1 MB and more (the glyph cache): page protection says whether the CPU wrote it, every frame, at no cost.
    if (t.stride && t.storage_size >= (1u << 20)) {
        // A watch armed over an image uploaded before (an earlier frame, or by another texture sharing it) cannot
        // tell what the CPU wrote since: its first take counts. Over one not uploaded yet it only arms the watch (the
        // upload follows). P5R's film luma, drawn two frames in a row, kept the first frame's upload while the CPU
        // had written the next picture in between.
        bool armed_late = false;
        if (!t.watched && !t.content_hash) {
            t.watched = plat::write_watch_add(t.memory, t.storage_size);
            armed_late = t.watched && t.image->uploaded;
        }
        if (t.watched) {
            uint64_t lo, hi;
            bool w = plat::write_watch_take(t.memory, &lo, &hi);
            film_trace(t, w ? "watch: written" : "watch: clean", lo, hi);
            if (w && (t.content_hash || armed_late)) {
                t.mark_dirty(lo, hi);
                static uint64_t n = 0;
                if (++n == 1 || n % 100 == 0) log("nvn: watched texture written by the CPU (%llu times)", (unsigned long long)n);
            }
            t.content_hash = 1;  // armed: every later take counts
            return;
        }
    }
    uint64_t h = hash_memory(reinterpret_cast<const uint8_t*>(t.memory), t.storage_size);
    film_trace(t, h != t.content_hash ? "hash: changed" : "hash: same", t.content_hash, h);
    // The first hash of a texture whose image was uploaded before (an earlier frame, or a texture sharing it) cannot
    // tell a change either (as armed_late above): it counts as one.
    if (t.content_hash ? h != t.content_hash : t.image->uploaded) {
        t.mark_dirty(0, UINT64_MAX);
        static int logged = 0;
        if (!t.stride && logged++ < 100)
            log("nvn: block-linear texture %llux%u f%x (%llu bytes) changed by the CPU", (unsigned long long)t.width,
                t.height, t.format, (unsigned long long)t.storage_size);
    }
    t.content_hash = h;
}

}  // namespace nx::nvn
