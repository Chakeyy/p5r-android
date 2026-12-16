// The VkImage behind an NVN texture, and its layout transitions (split from nvn_vk.cpp). Under the GPU lock.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <tuple>
#include <unordered_map>
#include <vector>
#if defined(__ANDROID__)
#include <unistd.h>
#endif

#include "nvn_vk.h"
#include "platform.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

bool check(VkResult r, const char* what) {  // as nvn_vk.cpp's
    if (r >= 0) return true;
    log("nvn/vk: %s failed (%d)", what, int(r));
    if (r == VK_ERROR_DEVICE_LOST) gpu_hung(what);
    return false;
}

// Whether the device can make this image. An unsupported format or usage is undefined behaviour in vkCreateImage:
// NVIDIA's driver divided by zero on one (WINDOWS-PLAN.md). Usages the device refuses (storage, attachment) are
// dropped first; a format it cannot make at all is logged once and the texture gets no image (the dummy).
bool image_supported(VkImageCreateInfo& ci, uint32_t nvn_format) {
    auto ok = [&] {
        VkImageFormatProperties p{};
        return p_vkGetPhysicalDeviceImageFormatProperties(vk_physical(), ci.format, ci.imageType, ci.tiling, ci.usage,
                                                          ci.flags, &p) == VK_SUCCESS &&
               ci.mipLevels <= p.maxMipLevels && ci.arrayLayers <= p.maxArrayLayers &&
               ci.extent.width <= p.maxExtent.width && ci.extent.height <= p.maxExtent.height &&
               ci.extent.depth <= p.maxExtent.depth;
    };
    if (ok()) return true;
    static std::map<std::pair<uint32_t, uint32_t>, bool> logged;
    const VkImageUsageFlags wanted = ci.usage;
    for (VkImageUsageFlags drop : {VkImageUsageFlags(VK_IMAGE_USAGE_STORAGE_BIT),
                                   VkImageUsageFlags(VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)}) {
        ci.usage = wanted & ~drop;
        if (ok()) {
            if (!logged[{nvn_format, ci.usage}]) {
                logged[{nvn_format, ci.usage}] = true;
                log("nvn/vk: format %#x (Vulkan %d): usage %#x not supported, made with %#x", nvn_format,
                    int(ci.format), wanted, ci.usage);
            }
            return true;
        }
    }
    ci.usage = wanted;
    if (!logged[{nvn_format, 0}]) {
        logged[{nvn_format, 0}] = true;
        log("nvn/vk: format %#x (Vulkan %d) %ux%ux%u, %u levels, %u layers, type %d, flags %#x: not supported by this "
            "GPU, texture left without an image",
            nvn_format, int(ci.format), ci.extent.width, ci.extent.height, ci.extent.depth, ci.mipLevels,
            ci.arrayLayers, int(ci.imageType), ci.flags);
    }
    return false;
}

}  // namespace

// The VkImage behind an NVN texture, made on first use. NVN texture targets (GL order): 0 1D, 1 2D, 2 3D, 3 1D array,
// 4 2D array, 5 2D multisample, 6 2D multisample array, 7 rectangle, 8 cube map, 9 cube map array, 10 buffer.
// Arrays and cube maps keep their layer count in the builder's depth.
// Live textures over the same storage share one image: the game renders through one NVNtexture and samples the same
// memory through another (UI capture and blur chains, agl filters). With an image per object the sampled one was a
// stale upload of guest memory: no blur behind the menus, missing UI masks (docs/nvn/DEBUG.md #36).
struct StorageKey {
    uint64_t memory = 0;
    uint32_t format = 0, width = 0, height = 0, depth = 0, levels = 0, target = 0, samples = 0, swizzle = 0;
    bool operator<(const StorageKey& o) const {
        return std::tie(memory, format, width, height, depth, levels, target, samples, swizzle) <
               std::tie(o.memory, o.format, o.width, o.height, o.depth, o.levels, o.target, o.samples, o.swizzle);
    }
};
std::map<StorageKey, std::weak_ptr<GpuImage>> g_live_images;
std::atomic<int64_t> g_image_vram_bytes{0};
std::atomic<int64_t> g_image_vram_count{0};
std::atomic<uint64_t> g_image_vram_evicted{0};
std::atomic<uint64_t> g_image_vram_evicted_bytes{0};

void image_vram_account(int64_t delta_bytes, int64_t delta_count) {
    g_image_vram_bytes.fetch_add(delta_bytes, std::memory_order_relaxed);
    g_image_vram_count.fetch_add(delta_count, std::memory_order_relaxed);
}

void image_vram_log() {
    const int64_t bytes = g_image_vram_bytes.load(std::memory_order_relaxed);
    const int64_t count = g_image_vram_count.load(std::memory_order_relaxed);
    const uint64_t ev = g_image_vram_evicted.exchange(0, std::memory_order_relaxed);
    const uint64_t ev_b = g_image_vram_evicted_bytes.exchange(0, std::memory_order_relaxed);
    if (count > 0 || ev > 0)
        log("nvn/vk: VRAM images: %lld live (%.1f MB), evicted %llu (%.1f MB)",
            (long long)count, double(std::max<int64_t>(0, bytes)) / (1024.0 * 1024.0),
            (unsigned long long)ev, double(ev_b) / (1024.0 * 1024.0));
}

// NX_HUD_1080=1 (games turn it on, P5R by default): a plain 2D 1280x720 render target (COMPRESSIBLE, flags 8: P5R's
// are 0xc, its window textures 0xd), not pitch-linear (the CPU writes those), one level and sample.
bool hud_1080_texture(const Texture& t) {
    static const bool on = [] {
        const char* e = std::getenv("NX_HUD_1080");
        return e && e[0] == '1';
    }();
    if (!on || t.target != 1 || (!t.uw && t.width != 1280) || t.height != 720 || !(t.flags & 8) || t.stride || t.levels > 1 ||
        t.samples > 1)
        return false;
    static std::map<std::pair<uint32_t, uint32_t>, bool> seen;
    if (!seen[{t.format, t.flags}]) {
        seen[{t.format, t.flags}] = true;
        log("nvn: hud 1080: %ux720 targets of format %#x (flags %#x) made at %dx%d", t.width, t.format, t.flags,
            hud_up(int32_t(t.width)), hud_up(720));
    }
    return true;
}

int32_t hud_quarters() {
    static const int32_t q = [] {
        const char* e = std::getenv("NX_HUD_RES");
        return e && std::atoi(e) == 900 ? 5 : 6;
    }();
    return q;
}

namespace {
int low_3d_mode() {
    static const int m = [] {
        if (const char* e = std::getenv("NX_LOW_3D"); e && e[0] != '\0') {
            if (e[0] == '0') return 0;
            if (e[0] == '2' || std::strstr(e, "360")) return 2;  // 2/3 (640x360)
            if (e[0] == '3' || std::strstr(e, "540")) return 3;  // 5/6 (800x450)
            return 1;                                            // 3/4 (720x405)
        }
        for (const char* k : {"NX_RES", "NX_RENDER_RES", "RESOLUTION", "resolution"}) {
            if (const char* r = std::getenv(k); r && r[0]) {
                if (std::strncmp(r, "360", 3) == 0) return 2;
                if (std::strncmp(r, "480", 3) == 0) return 1;
                if (std::strncmp(r, "540", 3) == 0) return 3;
            }
        }
        std::string cfg = plat::setting("NX_RES");
        if (cfg.empty()) cfg = plat::setting("RESOLUTION");
        if (cfg.empty()) cfg = plat::setting("resolution");
        if (cfg == "360p" || cfg == "360") return 2;
        if (cfg == "480p" || cfg == "480") return 1;
        if (cfg == "540p" || cfg == "540") return 3;
        return 0;
    }();
    return m;
}
}  // namespace

bool low_3d_on() { return low_3d_mode() > 0; }
int32_t low_3d_num() {
    const int m = low_3d_mode();
    return m == 2 ? 2 : m == 3 ? 5 : 3;
}
int32_t low_3d_den() {
    const int m = low_3d_mode();
    return m == 2 ? 3 : m == 3 ? 6 : 4;
}

bool low_3d_texture(const Texture& t) {
    if (!low_3d_on() || t.stride) return false;
    // P5R 3D scene render targets (960x540) and post-process chain targets (480x270, 240x135) in handheld mode,
    // including widened ultrawide targets (t.uw == true, e.g. 1200x540 -> 1000x450 at 540p / 900x405 at 480p).
    if (t.target == 1 && t.levels <= 1 && t.samples <= 1) {
        if (t.uw) {
            if (t.height == 540 || t.height == 270 || t.height == 135) return true;
        } else if ((t.width == 960 && t.height == 540) ||
                   (t.width == 480 && t.height == 270) ||
                   (t.width == 240 && t.height == 135)) {
            return true;
        }
    }
    return false;
}

GpuImage* image_of(uint64_t guest) {
    Texture* t = get<Texture>(guest);
    if (!t) return nullptr;
    if (t->image) return t->image.get();
    uint32_t swizzle = uint32_t(t->swizzle[0]) | uint32_t(t->swizzle[1]) << 8 | uint32_t(t->swizzle[2]) << 16 |
                  uint32_t(t->swizzle[3]) << 24;
    // Swizzles apply when sampling (sampled_view, #44): neither the key's nor a pool view's keeps textures from sharing.
    // With them, the shadow map and the UI's text strips were sampled as stale uploads (#46). Env: bisecting.
    static const bool key_swizzle = std::getenv("NX_KEY_SWIZZLE") != nullptr;
    if (!key_swizzle) swizzle = 0;
    StorageKey key{t->memory, t->format, t->width, t->height, t->depth, t->levels, t->target, t->samples, swizzle};
    static const bool share = std::getenv("NX_NO_IMAGE_SHARE") == nullptr;  // bisecting
    // An R8 image widened for alpha-from-red keeps its own.
    static const bool old_rule = std::getenv("NX_SHARE_NO_POOL_SWIZZLE") != nullptr;  // bisecting
    bool widened = t->format == 0x1 && t->pool_swizzle == 0x02010101u;
    if (share && t->memory && (old_rule ? t->pool_swizzle == 0 : !widened))
        if (auto it = g_live_images.find(key); it != g_live_images.end()) {
            if (auto shared = it->second.lock(); shared && shared->image && !shared->alpha_from_r && !shared->evicted &&
                                                 (shared->last_memory == 0 || shared->last_memory == t->memory) &&
                                                 !(shared->retired && (shared->rendered || shared->texels))) {
                if (shared->in_free_pool) claim_free_image(shared);
                static uint64_t shares = 0;
                if (++shares % 1000 == 1) log("nvn/vk: %llu textures shared an image with another", (unsigned long long)shares);
                shared->retired = false;
                shared->last_memory = t->memory;
                t->image = shared;
                // A texture made again over memory another live object still covers (or whose finalized owner was kept
                // in defer_object / g_grave / g_free_images): compare a content hash of guest pool memory against what
                // the image uploaded. If the bytes match (e.g. Quick Travel / Pause menu UI textures re-initialized at
                // the same pool address), reuse the uploaded GpuImage with zero untiling and zero pass breaks; if the
                // bytes differ (e.g. Shibuya streaming new foliage over a destroyed normal map, Issue #269), mark dirty
                // so ensure_contents() re-uploads the new texels.
                static const bool keep = std::getenv("NX_SHARE_KEEP") != nullptr;
                if (!keep && !shared->rendered) {
                    const bool unchanged = !t->stride && !shared->texels && t->memory && t->storage_size && shared->uploaded &&
                                           shared->upload_storage_size == t->storage_size &&
                                           shared->upload_sample_hash != 0 &&
                                           shared->upload_sample_hash ==
                                               tex_sample_hash(reinterpret_cast<const uint8_t*>(t->memory), t->storage_size);
                    if (!unchanged) t->mark_dirty(0, UINT64_MAX);
                }
                return shared.get();
            }
            if (it->second.expired()) g_live_images.erase(it);
        }
    if ((t->image = reuse_image(*t))) return t->image.get();
    auto img = std::make_shared<GpuImage>();
    img->format = bc_host_decode(t->format) ? bc_decoded_format(t->format) : vk_format(t->format);  // nvn_bc.cpp
    img->nvn_format = t->format;
    img->uw = t->uw;
    if (t->format == 0x1 && t->pool_swizzle == 0x02010101u) {
        img->format = VK_FORMAT_R8G8B8A8_UNORM;
        img->alpha_from_r = true;
    }
    uint32_t aspect = format_aspect(t->format);
    img->aspect = aspect == 0 ? VK_IMAGE_ASPECT_COLOR_BIT
                  : aspect == 1 ? VK_IMAGE_ASPECT_DEPTH_BIT
                  : aspect == 2 ? VK_IMAGE_ASPECT_STENCIL_BIT
                                : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    bool one_d = vk_1d_images() && (t->target == 0 || t->target == 3);  // else 2D images of height 1 (G8)
    img->width = std::max(1u, t->width);
    img->height = (t->target == 0 || t->target == 3) && !one_d ? 1u : std::max(1u, t->height);
    img->levels = std::max(1u, t->levels);
    if (hud_1080_texture(*t)) img->hud = true, img->width = uint32_t(hud_up(int32_t(t->width))), img->height = uint32_t(hud_up(720));
    if (low_3d_texture(*t)) {
        img->low_3d = true;
        img->width = std::max(1u, uint32_t(low_3d_down(int32_t(t->width))));
        img->height = std::max(1u, uint32_t(low_3d_down(int32_t(t->height))));
    }
    static const bool low_shadows = [] {
        const char* e = std::getenv("NX_MALI_LOW_SHADOWS");
        if (e) return e[0] != '0';
#if defined(__ANDROID__)
        return is_mali();
#else
        return false;
#endif
    }();
    if (low_shadows && aspect == 1 && t->width == t->height && t->width >= 1024 && (t->target == 1 || t->target == 4)) {
        img->shadow = true;
        img->width = std::max(1u, t->width / 2);
        img->height = std::max(1u, t->height / 2);
    }
    uint32_t depth = std::max(1u, t->target == 3 && !one_d && t->depth <= 1 ? t->height : t->depth);  // GL-style layers
    bool is3d = t->target == 2, cube = t->target == 8 || t->target == 9;
    bool array = t->target == 3 || t->target == 4 || t->target == 6 || t->target == 9;
    img->layers = is3d ? 1 : (array || cube) ? depth : 1;
    img->depth = is3d ? depth : 1;
    if (cube && img->layers < 6) img->layers = 6;
    // NVN takes more levels than the size allows (a 1x1 texture with 5), Metal aborts on it (DEBUG.md #27).
    uint32_t largest = std::max({img->width, img->height, img->depth}), fit = 1;
    while (largest >>= 1) fit++;
    img->levels = std::min(img->levels, fit);
    img->view_type = is3d             ? VK_IMAGE_VIEW_TYPE_3D
                     : t->target == 9 ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY
                     : cube           ? VK_IMAGE_VIEW_TYPE_CUBE
                     : one_d          ? (t->target == 0 ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_1D_ARRAY)
                     : array          ? VK_IMAGE_VIEW_TYPE_2D_ARRAY  // 1D array (G8), 2D array, 2D MS array
                                      : VK_IMAGE_VIEW_TYPE_2D;
    if (img->format == VK_FORMAT_UNDEFINED) {
        log("nvn/vk: texture %llx has format %#x with no Vulkan equivalent", (unsigned long long)guest, t->format);
        img->format = VK_FORMAT_R8G8B8A8_UNORM;
        img->aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        aspect = 0;
    }
    bool compressed = false;
    {
        uint32_t bw = 1, bh = 1, bytes = 4;
        format_block(t->format, bw, bh, bytes);
        compressed = bw > 1 || bh > 1;
    }
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    // 3D textures are rendered one slice at a time (a colour-grading LUT): 2D views of a slice need this flag
    // (Metal otherwise refuses a 2D view of a 3D texture).
    // A square 2D array of 6n layers is often a cube the shader samples as samplerCube (reflection probes): made
    // cube-compatible so that view is not replaced by the dummy (black reflections). Not on Metal, which aborts on it.
#if defined(__ANDROID__)
    if (!cube && !is3d && array && img->view_type == VK_IMAGE_VIEW_TYPE_2D_ARRAY && img->width == img->height &&
        img->layers >= 6 && img->layers % 6 == 0 && !std::getenv("NX_NO_CUBE_COMPAT"))
        img->cube_compat = true;
#endif
    ci.flags = cube || img->cube_compat ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT
               : is3d                   ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT
                                        : 0;
    // Colour images may be viewed in another format of the same size (an sRGB view of RGBA8, docs/nvn/DEBUG.md #29).
    // With ubwc_flags (Android): only where a view can differ, and with the list of those formats, as Adreno keeps
    // its framebuffer compression (UBWC) on an image whose views are listed; MUTABLE_FORMAT alone turns it off
    // (docs/nvn/android-perf/PHASE4.md G1a). In every run the only reinterpretation was RGBA8 viewed as sRGB.
    VkFormat listed[2] = {};
    VkImageFormatListCreateInfo list{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
    img->mutable_format = aspect == 0 && !img->alpha_from_r;
    if (img->mutable_format && ubwc_flags()) {
        auto pair = [&](VkFormat a, VkFormat b) {
            if (img->format != a && img->format != b) return false;
            listed[0] = a, listed[1] = b;
            return true;
        };
        if (pair(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB) ||
            pair(VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB) ||
            pair(VK_FORMAT_ASTC_4x4_UNORM_BLOCK, VK_FORMAT_ASTC_4x4_SRGB_BLOCK)) {
            list.viewFormatCount = 2, list.pViewFormats = listed;
            ci.pNext = &list;
        } else {
            img->mutable_format = compressed;  // block formats: no UBWC to keep, views of the sRGB variant as before
        }
    }
    if (img->mutable_format) ci.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    ci.imageType = is3d ? VK_IMAGE_TYPE_3D : one_d ? VK_IMAGE_TYPE_1D : VK_IMAGE_TYPE_2D;
    ci.format = img->format;
    ci.extent = {img->width, ci.imageType == VK_IMAGE_TYPE_1D ? 1 : img->height, is3d ? depth : 1};
    ci.mipLevels = img->levels;
    ci.arrayLayers = img->layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!compressed) ci.usage |= aspect ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    {
        VkFormatProperties fp{};
        p_vkGetPhysicalDeviceFormatProperties(vk_physical(), ci.format, &fp);
        // NX_IMAGE_STORAGE=0: no colour image can be a storage image. STORAGE usage turns Adreno's framebuffer
        // compression (UBWC) off for the image, and some games never bind one (P5R: "storage image 0" in the pool
        // peaks; games/p5r/game.cpp makes it its default). A storage view of such an image gets the dummy (logged).
        static const bool no_storage = [] {
            const char* e = std::getenv("NX_IMAGE_STORAGE");
            return e && e[0] == '0';
        }();
        img->storage = !no_storage && !compressed && !aspect && (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT);
        if (img->storage) ci.usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    }
    if (auto pooled = take_free_image(*img)) {
        pooled->nvn_format = img->nvn_format;
        pooled->uw = img->uw;
        pooled->hud = img->hud;
        pooled->low_3d = img->low_3d;
        pooled->shadow = img->shadow;
        constexpr VkComponentSwizzle kSwizzle[] = {VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_R,
                                                   VK_COMPONENT_SWIZZLE_G,    VK_COMPONENT_SWIZZLE_B,   VK_COMPONENT_SWIZZLE_A};
        pooled->swizzle = {kSwizzle[t->swizzle[0]], kSwizzle[t->swizzle[1]], kSwizzle[t->swizzle[2]], kSwizzle[t->swizzle[3]]};
        pooled->last_memory = t->memory;
        t->image = pooled;
        if (t->memory) g_live_images[key] = pooled;
        return pooled.get();
    }
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!image_supported(ci, t->format)) return nullptr;
    if (!check(p_vkCreateImage(vk_device(), &ci, nullptr, &img->image), "vkCreateImage")) return nullptr;
    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(vk_device(), img->image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (!check(p_vkAllocateMemory(vk_device(), &ai, nullptr, &img->memory), "vkAllocateMemory")) return nullptr;
    p_vkBindImageMemory(vk_device(), img->image, img->memory, 0);
    img->alloc_bytes = req.size;
    img->created_ns = plat::monotonic_ns();
    image_vram_account(int64_t(req.size), 1);
    constexpr VkComponentSwizzle kSwizzle[] = {VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_R,
                                               VK_COMPONENT_SWIZZLE_G,    VK_COMPONENT_SWIZZLE_B,   VK_COMPONENT_SWIZZLE_A};
    img->swizzle = {kSwizzle[t->swizzle[0]], kSwizzle[t->swizzle[1]], kSwizzle[t->swizzle[2]], kSwizzle[t->swizzle[3]]};
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img->image;
    vi.viewType = img->view_type;
    vi.format = img->format;
    // A sampled depth/stencil view reads depth.
    vi.subresourceRange = {aspect == 3 ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT) : img->aspect, 0, img->levels, 0,
                           img->layers};
    check(p_vkCreateImageView(vk_device(), &vi, nullptr, &img->view), "vkCreateImageView");
    static uint64_t created = 0;
    if (g_trace || ++created % 1000 == 0)  // a sample of what keeps being created
        log("nvn/vk: image %llu for texture %llx (memory %llx): %ux%u x%u layers, %u levels, target %u format %#x -> %d",
            (unsigned long long)created, (unsigned long long)guest, (unsigned long long)t->memory,
            img->width, img->height, img->layers, img->levels, t->target, t->format, int(img->format));
    img->last_memory = t->memory;
    t->image = img;
    if (t->memory) g_live_images[key] = img;
    return img.get();
}

void transition(VkCommandBuffer cb, GpuImage& img, VkImageLayout to) {
    if (img.layout == to) return;
    pass_end_for_transfer(cb);  // nvn_draw.cpp: not inside a render pass instance
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = img.layout;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img.image;
    b.subresourceRange = {img.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                           nullptr, 1, &b);
    img.layout = to;
}

void trim_idle_images() {
    static const uint64_t budget = []() -> uint64_t {
        if (const char* e = std::getenv("NX_IMAGE_VRAM_MB"); e && e[0])
            return uint64_t(std::max(0, std::atoi(e))) << 20;
#if defined(__ANDROID__)
        const double ram_gb = double(sysconf(_SC_PHYS_PAGES)) * double(sysconf(_SC_PAGESIZE)) / double(1ull << 30);
        if (ram_gb <= 6.5) return uint64_t(384) << 20;
        if (ram_gb <= 9.0) return uint64_t(512) << 20;
        return uint64_t(768) << 20;
#else
        return 0;
#endif
    }();
    static uint64_t calls = 0;
    const uint64_t c = ++calls;
    auto prune_live_map = [] {
        for (auto it = g_live_images.begin(); it != g_live_images.end();) {
            auto s = it->second.lock();
            if (!s || s->evicted)
                it = g_live_images.erase(it);
            else
                ++it;
        }
    };
    if (c % 300 == 0) prune_live_map();
    if (!budget || (c % 60 != 0)) return;
    const int64_t cur = g_image_vram_bytes.load(std::memory_order_relaxed);
    if (cur <= int64_t(budget)) return;

    uint64_t target_free = uint64_t(cur) - (budget * 7 / 8);
    const uint64_t drained = drain_free_images(target_free);
    if (drained >= target_free) return;
    target_free -= drained;

    const uint64_t now = plat::monotonic_ns();
    static uint64_t next_scan_ns = 0;
    static int64_t last_empty_vram = 0;
    if (now < next_scan_ns && cur < last_empty_vram + int64_t(32ull << 20)) return;
    constexpr uint64_t kIdleNs = 20'000'000'000ull;  // 20 s unsampled across all guest + snapshot owners
    constexpr size_t kMaxEvictPerPass = 64;

    struct EvictPlan {
        GpuImage* raw = nullptr;
        uint64_t last = 0;
        uint64_t bytes = 0;
        std::vector<uint64_t> owner_keys;
    };
    std::vector<EvictPlan> chosen;
    {
        // Phase 1: scan read-only under shared_lock (no t->image mutations while guest threads hold shared_lock).
        std::shared_lock lk(objects_lock());
        struct ImgGroup {
            uint64_t last = 0;
            long use_cnt = 0;
            uint64_t bytes = 0;
            bool eligible = true;
            std::vector<uint64_t> owner_keys;
        };
        std::unordered_map<GpuImage*, ImgGroup> groups;
        groups.reserve(2048);
        for (auto& [guest, up] : objects()) {
            Texture* t = dynamic_cast<Texture*>(up.get());
            if (!t || !t->image) continue;
            GpuImage* raw = t->image.get();
            ImgGroup& g = groups[raw];
            if (g.owner_keys.empty()) {
                g.use_cnt = t->image.use_count();
                g.last = raw->created_ns;
                g.bytes = raw->alloc_bytes;
            }
            g.owner_keys.push_back(guest);
            const uint64_t ts = t->last_sampled.load(std::memory_order_relaxed);
            if (ts > g.last) g.last = ts;
            if (raw->is_window_target || !t->memory || !t->storage_size || t->stride || t->watched ||
                raw->rendered || raw->texels || !raw->uploaded || raw->in_free_pool || raw->evicted || raw->retired ||
                raw->alloc_bytes < (16ull << 10)) {
                g.eligible = false;
            }
        }
        std::vector<EvictPlan> cands;
        cands.reserve(256);
        for (auto& [raw, g] : groups) {
            if (!g.eligible) continue;
            if (long(g.owner_keys.size()) != g.use_cnt) continue;
            if (now <= g.last || now - g.last < kIdleNs) continue;
            cands.push_back({raw, g.last, g.bytes, std::move(g.owner_keys)});
        }
        std::sort(cands.begin(), cands.end(), [](const EvictPlan& a, const EvictPlan& b) { return a.last < b.last; });
        uint64_t planned = 0;
        for (auto& cand : cands) {
            if (planned >= target_free || chosen.size() >= kMaxEvictPerPass) break;
            planned += cand.bytes;
            chosen.push_back(std::move(cand));
        }
    }

    std::vector<std::shared_ptr<GpuImage>> to_retire;
    uint64_t freed = 0;
    if (!chosen.empty()) {
        // Phase 2: mutate t->image exclusively under unique_lock (safe against MemoryPoolFlushMappedRange shared_lock).
        std::unique_lock lk(objects_lock());
        std::vector<Texture*> live_owners;
        for (const EvictPlan& plan : chosen) {
            if (freed >= target_free || to_retire.size() >= kMaxEvictPerPass) break;
            live_owners.clear();
            bool still_ok = true;
            for (uint64_t guest : plan.owner_keys) {
                auto o = objects().find(guest);
                auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
                if (!t || t->image.get() != plan.raw || t->stride || t->watched) {
                    still_ok = false;
                    break;
                }
                live_owners.push_back(t);
            }
            if (!still_ok || live_owners.empty()) continue;
            GpuImage* raw = plan.raw;
            if (live_owners[0]->image.use_count() != long(live_owners.size()) ||
                raw->rendered || raw->texels || raw->in_free_pool || raw->evicted || raw->retired)
                continue;
            std::shared_ptr<GpuImage> dead = std::move(live_owners[0]->image);
            for (size_t k = 1; k < live_owners.size(); k++) live_owners[k]->image.reset();
            if (!dead) continue;
            dead->retired = true;
            dead->evicted = true;
            freed += dead->alloc_bytes;
            to_retire.push_back(std::move(dead));
        }
    }
    if (!to_retire.empty()) {
        next_scan_ns = 0;
        last_empty_vram = 0;
        const uint64_t n = to_retire.size();
        for (auto& dead : to_retire) retire_evicted_image(std::move(dead));
        g_image_vram_evicted.fetch_add(n, std::memory_order_relaxed);
        g_image_vram_evicted_bytes.fetch_add(freed, std::memory_order_relaxed);
        prune_live_map();
        plat::purge_heap();
    } else {
        next_scan_ns = now + 10'000'000'000ull;
        last_empty_vram = cur;
    }
}

}  // namespace nx::nvn
