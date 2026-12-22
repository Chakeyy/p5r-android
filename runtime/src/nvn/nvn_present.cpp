// The NVN present pass (docs/nvn/ANDROID-PORT.md A2; DEBUG-2.md #79): the window texture drawn into the swapchain
// image by a render pass instead of vkCmdBlitImage.
// - Rotated by the swapchain's preTransform: phones scan out portrait, and a pre-rotated image goes to the display
//   controller as is (the compositor rotates otherwise, on the GPU whenever system UI is on top).
// - Fit with bars: a 16:9 picture on a 19.5:9 screen keeps its shape.
// - Alpha 1: an Android surface may take the image's alpha as transparency (compositeAlpha INHERIT), and the game's
//   final image has no meaningful alpha.
// On by default on Android. NX_PRESENT_PASS=1 turns it on elsewhere (checking it on the Mac), =0 off (the blit).
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "nvn_vk.h"
#include "platform.h"
#if defined(__ANDROID__)
#include "platform_android.h"
#endif
#include "touch_layout.h"

namespace nx::nvn {

using namespace nx::vk;

void sampler_refresh_config();   // nvn_sampler.cpp
void draw_refresh_config();      // nvn_draw.cpp
void pipeline_refresh_config();  // nvn_pipeline.cpp

namespace {

// glslc -O --target-env=vulkan1.0 of present.vert:
//   #version 450
//   // A triangle covering the target; uv 0..1 across it (y down, as Vulkan framebuffer coordinates).
//   layout(location = 0) out vec2 uv;
//   void main() {
//       vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
//       uv = p;
//       gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
//   }
const uint32_t kVertex[] = {
    0x07230203, 0x00010000, 0x000d000b, 0x0000002f, 0x00000000, 0x00020011, 0x00000001, 0x0006000b, 0x00000001,
    0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e, 0x00000000, 0x00000001, 0x0008000f, 0x00000000,
    0x00000004, 0x6e69616d, 0x00000000, 0x0000000c, 0x00000018, 0x00000020, 0x00040047, 0x0000000c, 0x0000000b,
    0x0000002a, 0x00040047, 0x00000018, 0x0000001e, 0x00000000, 0x00030047, 0x0000001e, 0x00000002, 0x00050048,
    0x0000001e, 0x00000000, 0x0000000b, 0x00000000, 0x00050048, 0x0000001e, 0x00000001, 0x0000000b, 0x00000001,
    0x00050048, 0x0000001e, 0x00000002, 0x0000000b, 0x00000003, 0x00050048, 0x0000001e, 0x00000003, 0x0000000b,
    0x00000004, 0x00020013, 0x00000002, 0x00030021, 0x00000003, 0x00000002, 0x00030016, 0x00000006, 0x00000020,
    0x00040017, 0x00000007, 0x00000006, 0x00000002, 0x00040015, 0x0000000a, 0x00000020, 0x00000001, 0x00040020,
    0x0000000b, 0x00000001, 0x0000000a, 0x0004003b, 0x0000000b, 0x0000000c, 0x00000001, 0x0004002b, 0x0000000a,
    0x0000000e, 0x00000001, 0x0004002b, 0x0000000a, 0x00000010, 0x00000002, 0x00040020, 0x00000017, 0x00000003,
    0x00000007, 0x0004003b, 0x00000017, 0x00000018, 0x00000003, 0x00040017, 0x0000001a, 0x00000006, 0x00000004,
    0x00040015, 0x0000001b, 0x00000020, 0x00000000, 0x0004002b, 0x0000001b, 0x0000001c, 0x00000001, 0x0004001c,
    0x0000001d, 0x00000006, 0x0000001c, 0x0006001e, 0x0000001e, 0x0000001a, 0x00000006, 0x0000001d, 0x0000001d,
    0x00040020, 0x0000001f, 0x00000003, 0x0000001e, 0x0004003b, 0x0000001f, 0x00000020, 0x00000003, 0x0004002b,
    0x0000000a, 0x00000021, 0x00000000, 0x0004002b, 0x00000006, 0x00000023, 0x40000000, 0x0004002b, 0x00000006,
    0x00000025, 0x3f800000, 0x0004002b, 0x00000006, 0x00000028, 0x00000000, 0x00040020, 0x0000002c, 0x00000003,
    0x0000001a, 0x0005002c, 0x00000007, 0x0000002e, 0x00000025, 0x00000025, 0x00050036, 0x00000002, 0x00000004,
    0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003d, 0x0000000a, 0x0000000d, 0x0000000c, 0x000500c4,
    0x0000000a, 0x0000000f, 0x0000000d, 0x0000000e, 0x000500c7, 0x0000000a, 0x00000011, 0x0000000f, 0x00000010,
    0x0004006f, 0x00000006, 0x00000012, 0x00000011, 0x000500c7, 0x0000000a, 0x00000014, 0x0000000d, 0x00000010,
    0x0004006f, 0x00000006, 0x00000015, 0x00000014, 0x00050050, 0x00000007, 0x00000016, 0x00000012, 0x00000015,
    0x0003003e, 0x00000018, 0x00000016, 0x0005008e, 0x00000007, 0x00000024, 0x00000016, 0x00000023, 0x00050083,
    0x00000007, 0x00000027, 0x00000024, 0x0000002e, 0x00050051, 0x00000006, 0x00000029, 0x00000027, 0x00000000,
    0x00050051, 0x00000006, 0x0000002a, 0x00000027, 0x00000001, 0x00070050, 0x0000001a, 0x0000002b, 0x00000029,
    0x0000002a, 0x00000028, 0x00000025, 0x00050041, 0x0000002c, 0x0000002d, 0x00000020, 0x00000021, 0x0003003e,
    0x0000002d, 0x0000002b, 0x000100fd, 0x00010038,
};

// The picture (tools/shaders/present/present.frag, kFragment) and the touch controls drawn over it, a quad per circle
// (overlay.vert and overlay.frag, kOverlayVertex and kOverlayFragment).
#include "nvn_present_spirv.inc"

constexpr size_t kOverlayMax = 32;  // Overlay.shape[32] in tools/shaders/present/overlay.glsl

// The labels' 5x7 glyphs, Overlay.font in overlay.glsl (a uniform block: a constant array indexed per pixel was slow on
// the Adreno 610). One row per entry, bit 4 = the left column: 0 none, 1 A, 2 B, 3 X, 4 Y, 5 L, 6 R, 7 Z, 8 +, 9 -,
// 10 up, 11 down, 12 left, 13 right, 14 3, 15..24 the digits 0..9 (the FPS counter).
const uint32_t kFont[25 * 7] = {
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x0Eu, 0x11u, 0x11u, 0x1Fu, 0x11u, 0x11u, 0x11u,
    0x1Eu, 0x11u, 0x11u, 0x1Eu, 0x11u, 0x11u, 0x1Eu,
    0x11u, 0x11u, 0x0Au, 0x04u, 0x0Au, 0x11u, 0x11u,
    0x11u, 0x11u, 0x0Au, 0x04u, 0x04u, 0x04u, 0x04u,
    0x10u, 0x10u, 0x10u, 0x10u, 0x10u, 0x10u, 0x1Fu,
    0x1Eu, 0x11u, 0x11u, 0x1Eu, 0x14u, 0x12u, 0x11u,
    0x1Fu, 0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x1Fu,
    0x00u, 0x04u, 0x04u, 0x1Fu, 0x04u, 0x04u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x1Fu, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x04u, 0x0Eu, 0x1Fu, 0x00u, 0x00u,
    0x00u, 0x00u, 0x1Fu, 0x0Eu, 0x04u, 0x00u, 0x00u,
    0x00u, 0x02u, 0x06u, 0x0Eu, 0x06u, 0x02u, 0x00u,
    0x00u, 0x08u, 0x0Cu, 0x0Eu, 0x0Cu, 0x08u, 0x00u,
    0x1Eu, 0x01u, 0x01u, 0x0Eu, 0x01u, 0x01u, 0x1Eu,
    0x0Eu, 0x11u, 0x13u, 0x15u, 0x19u, 0x11u, 0x0Eu,
    0x04u, 0x0Cu, 0x04u, 0x04u, 0x04u, 0x04u, 0x0Eu,
    0x0Eu, 0x11u, 0x01u, 0x02u, 0x04u, 0x08u, 0x1Fu,
    0x1Fu, 0x02u, 0x04u, 0x02u, 0x01u, 0x11u, 0x0Eu,
    0x02u, 0x06u, 0x0Au, 0x12u, 0x1Fu, 0x02u, 0x02u,
    0x1Fu, 0x10u, 0x1Eu, 0x01u, 0x01u, 0x11u, 0x0Eu,
    0x06u, 0x08u, 0x10u, 0x1Eu, 0x11u, 0x11u, 0x0Eu,
    0x1Fu, 0x01u, 0x02u, 0x04u, 0x08u, 0x08u, 0x08u,
    0x0Eu, 0x11u, 0x11u, 0x0Eu, 0x11u, 0x11u, 0x0Eu,
    0x0Eu, 0x11u, 0x11u, 0x0Fu, 0x01u, 0x02u, 0x0Cu
};
constexpr size_t kFontWords = 44 * 4;  // uvec4 font[44]
constexpr size_t kOverlayBytes = 16 * kOverlayMax + 4 * kFontWords;
constexpr VkShaderStageFlags kPushStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

struct Push {
    float rot[4], off[4], box[4], crop[4], post[4];
};

#include "nvn_fsr_spirv.inc"

struct Pass {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE, overlay = VK_NULL_HANDLE, hud = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    std::vector<VkImageView> views;
    std::vector<VkFramebuffer> framebuffers;
    VkExtent2D extent{};
    VkSurfaceTransformFlagBitsKHR transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    bool failed = false;
    // Single-pass FP16 SGSR v1 (NX_SGSR=1), FP16 Mobile FSR 1.0 (NX_FSR=1), 9-tap luma CAS (NX_CAS=1), and Mobile FXAA (NX_FXAA=1).
    VkPipeline sgsr = VK_NULL_HANDLE;
    VkPipeline rcas = VK_NULL_HANDLE;
    VkPipeline cas = VK_NULL_HANDLE;
    VkPipeline fxaa = VK_NULL_HANDLE;
    bool fsr_logged = false;
    bool enhance_logged = false;
    bool cfg_sgsr = false;
    bool cfg_fsr = false;
    bool cfg_cas = false;
    bool cfg_fxaa = false;
    int cfg_color = 0;
    float cfg_cas_strength = 0.72f;
    float cfg_fsr_sharp = 0.25f;
    float cfg_sgsr_sharp = 0.95f;
    struct PresentSetEntry {
        uint64_t epoch = 0;
        VkImageView view = VK_NULL_HANDLE;
        VkBuffer ubo_buf = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    PresentSetEntry set_cache[8] = {};
    uint32_t set_cache_next = 0;
} g;

bool read_sgsr_env() {
    const char* e = std::getenv("NX_SGSR");
    return e && e[0] == '1';
}

float read_sgsr_sharp_env() {  // SGSR sharpness gain: 0.0..1.5 (default 0.95)
    const char* e = std::getenv("NX_SGSR_SHARP");
    return e ? std::clamp(float(std::atof(e)), 0.0f, 1.5f) : 0.95f;
}

bool read_fsr_env() {
    const char* e = std::getenv("NX_FSR");
    return e && e[0] == '1';
}

bool read_cas_env() {
    const char* e = std::getenv("NX_CAS");
    return e && e[0] == '1';
}

float read_cas_strength_env() {
    const char* e = std::getenv("NX_CAS_STRENGTH");
    return e ? std::clamp(float(std::atof(e)), 0.0f, 1.0f) : 0.72f;
}

bool read_fxaa_env() {
    const char* e = std::getenv("NX_FXAA");
    return e && e[0] == '1';
}

int read_color_profile_env() {  // 0=std, 2=pop, 3=oled, 4=p4g, 6=natural, 7=noir, 8=p3r, 9=shinkai, 10=film35, 11=neon, 12=duotone, 13=trinitron
    const char* e = std::getenv("NX_COLOR_PROFILE");
    if (!e || !e[0] || std::strcmp(e, "0") == 0 || std::strcmp(e, "default") == 0) return 0;
    if (std::strcmp(e, "1") == 0 || std::strcmp(e, "vivid") == 0) return 2;   // legacy -> P5 POP
    if (std::strcmp(e, "2") == 0 || std::strcmp(e, "pop") == 0) return 2;
    if (std::strcmp(e, "3") == 0 || std::strcmp(e, "oled") == 0) return 3;
    if (std::strcmp(e, "4") == 0 || std::strcmp(e, "p4g") == 0 ||
        std::strcmp(e, "golden") == 0 || std::strcmp(e, "warm") == 0) return 4;
    if (std::strcmp(e, "5") == 0 || std::strcmp(e, "cinema") == 0) return 10;  // legacy -> FILM 35
    if (std::strcmp(e, "6") == 0 || std::strcmp(e, "natural") == 0) return 6;
    if (std::strcmp(e, "7") == 0 || std::strcmp(e, "noir") == 0) return 7;
    if (std::strcmp(e, "8") == 0 || std::strcmp(e, "p3r") == 0 || std::strcmp(e, "reload") == 0) return 8;
    if (std::strcmp(e, "9") == 0 || std::strcmp(e, "shinkai") == 0) return 9;
    if (std::strcmp(e, "10") == 0 || std::strcmp(e, "film35") == 0 || std::strcmp(e, "film") == 0) return 10;
    if (std::strcmp(e, "11") == 0 || std::strcmp(e, "neon") == 0) return 11;
    if (std::strcmp(e, "12") == 0 || std::strcmp(e, "duotone") == 0) return 12;
    if (std::strcmp(e, "13") == 0 || std::strcmp(e, "trinitron") == 0 ||
        std::strcmp(e, "trini") == 0 || std::strcmp(e, "crt") == 0) return 13;
    return 0;
}

void fill_color_post(int cprof, float post[4]) {
    switch (cprof) {
        case 1:                                                                // legacy VIVID -> P5 POP
        case 2: post[1] = 0.55f; post[2] = 0.42f; post[3] = 1.0f; break;       // P5 POP
        case 3: post[1] = 0.16f; post[2] = 0.34f; post[3] = 2.0f; break;       // OLED
        case 4: post[1] = 0.30f; post[2] = 0.22f; post[3] = 3.0f; break;       // P4G (Golden)
        case 6: post[1] = 0.00f; post[2] = 0.00f; post[3] = 5.0f; break;       // NATURAL
        case 7: post[1] = 0.00f; post[2] = 0.52f; post[3] = 6.0f; break;       // NOIR
        case 8: post[1] = 0.22f; post[2] = 0.30f; post[3] = 4.0f; break;       // P3R (Reload)
        case 9: post[1] = 0.42f; post[2] = 0.00f; post[3] = 7.0f; break;       // SHINKAI
        case 5:                                                                // legacy CINEMA -> FILM 35
        case 10: post[1] = 0.00f; post[2] = 0.18f; post[3] = 8.0f; break;      // FILM 35
        case 11: post[1] = 0.50f; post[2] = 0.42f; post[3] = 9.0f; break;      // NEON
        case 12: post[1] = 0.60f; post[2] = 0.00f; post[3] = 10.0f; break;     // DUOTONE
        case 13: post[1] = 0.24f; post[2] = 0.22f; post[3] = 11.0f; break;     // TRINITRON CRT
        default: post[1] = 0.0f; post[2] = 0.0f; post[3] = 0.0f; break;        // DEFAULT
    }
}

float read_fsr_sharpness_env() {  // stops of sharpening: 0 the most, 2 none (FSR's own default is 0.25)
    const char* e = std::getenv("NX_FSR_SHARP");
    return e ? std::max(0.0f, std::min(2.0f, float(std::atof(e)))) : 0.25f;
}

// ---- Lightweight 1 Hz Performance Metrics HUD (single textured quad in present_pass) --------------------------------

enum class HudMode : uint8_t { Off = 0, Simple = 1, Compact = 2, Full = 3 };
enum class HudPos : uint8_t { TL = 0, TC = 1, TR = 2, BL = 3, BC = 4, BR = 5 };
enum class HudSize : uint8_t { Small = 0, Medium = 1, Large = 2 };
enum class HudBg : uint8_t { Dark = 0, Transparent = 1 };

constexpr uint32_t kHudTexW = 640;
constexpr uint32_t kHudTexH = 64;
constexpr uint32_t kHudTexBytes = kHudTexW * kHudTexH * 4;

struct HudState {
    HudMode mode = HudMode::Off;
    HudPos pos = HudPos::TL;
    HudSize size = HudSize::Medium;
    HudBg bg = HudBg::Dark;
    bool cfg_loaded = false;

    GpuImage img{};
    bool img_failed = false;
    bool has_texture = false;
    uint32_t content_w = 0, content_h = 0;
    std::vector<uint32_t> pixels;

    // Frame timing (ring buffer of last 128 present intervals in microseconds, zero allocations).
    uint64_t prev_ns = 0;
    uint64_t win_t0_ns = 0;
    uint32_t win_frames = 0;
    uint32_t dt_us[128] = {};
    uint32_t dt_count = 0;
    uint32_t dt_head = 0;
    double smooth_gpu_ms = 0.0;
    bool force_redraw = true;
} g_hud;

void hud_reload_config() {
    HudMode mode = HudMode::Off;
    if (const char* m = std::getenv("NX_FPS_MODE"); m && *m) {
        if (std::strcmp(m, "simple") == 0) mode = HudMode::Simple;
        else if (std::strcmp(m, "compact") == 0) mode = HudMode::Compact;
        else if (std::strcmp(m, "full") == 0) mode = HudMode::Full;
        else mode = HudMode::Off;
    } else if (const char* legacy = std::getenv("NX_SHOW_FPS"); legacy && legacy[0] == '1') {
        mode = HudMode::Simple;
    }

    HudPos pos = HudPos::TL;
    if (const char* p = std::getenv("NX_FPS_POS"); p && *p) {
        if (std::strcmp(p, "tc") == 0) pos = HudPos::TC;
        else if (std::strcmp(p, "tr") == 0) pos = HudPos::TR;
        else if (std::strcmp(p, "bl") == 0) pos = HudPos::BL;
        else if (std::strcmp(p, "bc") == 0) pos = HudPos::BC;
        else if (std::strcmp(p, "br") == 0) pos = HudPos::BR;
    }

    HudSize sz = HudSize::Medium;
    if (const char* s = std::getenv("NX_FPS_SIZE"); s && *s) {
        if (std::strcmp(s, "small") == 0) sz = HudSize::Small;
        else if (std::strcmp(s, "large") == 0) sz = HudSize::Large;
    }

    HudBg bg = HudBg::Dark;
    if (const char* b = std::getenv("NX_FPS_BG"); b && *b) {
        if (std::strcmp(b, "transparent") == 0) bg = HudBg::Transparent;
    }

    if (mode != g_hud.mode || pos != g_hud.pos || sz != g_hud.size || bg != g_hud.bg || !g_hud.cfg_loaded) {
        g_hud.mode = mode;
        g_hud.pos = pos;
        g_hud.size = sz;
        g_hud.bg = bg;
        g_hud.cfg_loaded = true;
        g_hud.force_redraw = true;
    }
    gpu_busy_set_hud_enabled(mode == HudMode::Full);
}

const uint8_t* hud_glyph(char c) {
    static constexpr uint8_t kBlank[7] = {0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t kDigits[10][7] = {
        {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},  // 0
        {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
        {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F},  // 2
        {0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E},  // 3
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // 4
        {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // 6
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // 7
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // 8
        {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},  // 9
    };
    static constexpr uint8_t kUpper[26][7] = {
        {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // A
        {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},  // B
        {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},  // C
        {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},  // D
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},  // E
        {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},  // F
        {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},  // G
        {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // H
        {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},  // I
        {0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C},  // J
        {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},  // K
        {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},  // L
        {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},  // M
        {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},  // N
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // O
        {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},  // P
        {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},  // Q
        {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},  // R
        {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},  // S
        {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},  // T
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // U
        {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},  // V
        {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11},  // W
        {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},  // X
        {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},  // Y
        {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},  // Z
    };
    static constexpr uint8_t kLowerM[7] = {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11};
    static constexpr uint8_t kLowerS[7] = {0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E};
    static constexpr uint8_t kDot[7]    = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C};
    static constexpr uint8_t kPct[7]    = {0x19, 0x19, 0x02, 0x04, 0x08, 0x13, 0x13};
    static constexpr uint8_t kPipe[7]   = {0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04};
    static constexpr uint8_t kPlus[7]   = {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00};
    static constexpr uint8_t kMinus[7]  = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00};
    static constexpr uint8_t kColon[7]  = {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00};
    static constexpr uint8_t kSlash[7]  = {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10};
    static constexpr uint8_t kDeg[7]    = {0x0C, 0x12, 0x12, 0x0C, 0x00, 0x00, 0x00};

    if (c >= '0' && c <= '9') return kDigits[c - '0'];
    if (c >= 'A' && c <= 'Z') return kUpper[c - 'A'];
    if (c == 'm') return kLowerM;
    if (c == 's') return kLowerS;
    if (c == '.') return kDot;
    if (c == '%') return kPct;
    if (c == '|') return kPipe;
    if (c == '+') return kPlus;
    if (c == '-') return kMinus;
    if (c == ':') return kColon;
    if (c == '/') return kSlash;
    if (c == '^') return kDeg;
    return kBlank;
}

uint32_t hud_char_advance(char c) {
    if (c == ' ' || c == '.') return 7;
    if (c == '|') return 8;
    if (c == '^') return 10;
    return 12;
}

struct HudLine {
    char buf[96];
    size_t len = 0;
    struct Seg {
        uint16_t off, cnt;
        uint8_t r, g, b;
    } segs[24];
    uint32_t seg_n = 0;

    void add(const char* s, uint8_t r, uint8_t g, uint8_t b) {
        if (!s || !*s || seg_n >= 24) return;
        const size_t n = std::strlen(s);
        const size_t avail = sizeof(buf) - 1 - len;
        const size_t take = std::min(n, avail);
        if (!take) return;
        segs[seg_n++] = {uint16_t(len), uint16_t(take), r, g, b};
        std::memcpy(buf + len, s, take);
        len += take;
        buf[len] = '\0';
    }
    uint32_t width_px() const {
        uint32_t w = 0;
        for (size_t i = 0; i < len; i++) w += hud_char_advance(buf[i]);
        return w;
    }
};

inline uint32_t pack_premul(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const uint32_t pr = (uint32_t(r) * a + 127) / 255;
    const uint32_t pg = (uint32_t(g) * a + 127) / 255;
    const uint32_t pb = (uint32_t(b) * a + 127) / 255;
    return (uint32_t(a) << 24) | (pb << 16) | (pg << 8) | pr;
}

inline uint32_t blend_premul(uint32_t dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa) {
    const uint32_t dr = dst & 0xFFu;
    const uint32_t dg = (dst >> 8) & 0xFFu;
    const uint32_t db = (dst >> 16) & 0xFFu;
    const uint32_t da = (dst >> 24) & 0xFFu;
    const uint32_t inv = 255u - sa;
    const uint32_t spr = (uint32_t(sr) * sa + 127u) / 255u;
    const uint32_t spg = (uint32_t(sg) * sa + 127u) / 255u;
    const uint32_t spb = (uint32_t(sb) * sa + 127u) / 255u;
    const uint32_t or_ = std::min<uint32_t>(255u, spr + (dr * inv + 127u) / 255u);
    const uint32_t og_ = std::min<uint32_t>(255u, spg + (dg * inv + 127u) / 255u);
    const uint32_t ob_ = std::min<uint32_t>(255u, spb + (db * inv + 127u) / 255u);
    const uint32_t oa_ = std::min<uint32_t>(255u, uint32_t(sa) + (da * inv + 127u) / 255u);
    return (oa_ << 24) | (ob_ << 16) | (og_ << 8) | or_;
}

void hud_plot(uint32_t* px, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (x < kHudTexW && y < kHudTexH) px[y * kHudTexW + x] = blend_premul(px[y * kHudTexW + x], r, g, b, a);
}

void hud_draw_line(uint32_t* px, const HudLine& line, uint32_t x0, uint32_t y0, bool transparent_bg) {
    uint32_t cx = x0;
    for (uint32_t si = 0; si < line.seg_n; si++) {
        const auto& seg = line.segs[si];
        for (uint16_t k = 0; k < seg.cnt; k++) {
            const char ch = line.buf[seg.off + k];
            const uint8_t* bits = hud_glyph(ch);
            const uint32_t adv = hud_char_advance(ch);
            const int32_t xoff = (ch == '.' || ch == '|') ? -1 : 0;
            for (int row = 0; row < 7; row++) {
                const uint8_t row_bits = bits[row];
                if (!row_bits) continue;
                for (int col = 0; col < 5; col++) {
                    if (!(row_bits & (0x10u >> col))) continue;
                    const int32_t gx = int32_t(cx) + xoff + col * 2;
                    const int32_t gy = int32_t(y0) + row * 2;
                    if (transparent_bg) {
                        for (int dy = -1; dy <= 3; dy++) {
                            for (int dx = -1; dx <= 3; dx++) {
                                if (dx >= 0 && dx <= 1 && dy >= 0 && dy <= 1) continue;
                                if (dx == 3 && dy == -1) continue;
                                if (dx == -1 && dy == 3) continue;
                                const int32_t tx = gx + dx, ty = gy + dy;
                                if (tx >= 0 && ty >= 0) {
                                    const uint8_t sa = (dx == 2 && dy == 2) || (dx == 1 && dy == 2) || (dx == 2 && dy == 1) ? 180 : 120;
                                    hud_plot(px, uint32_t(tx), uint32_t(ty), 0, 0, 0, sa);
                                }
                            }
                        }
                    } else {
                        hud_plot(px, uint32_t(gx + 1), uint32_t(gy + 2), 0, 0, 0, 128);
                        hud_plot(px, uint32_t(gx + 2), uint32_t(gy + 2), 0, 0, 0, 128);
                        hud_plot(px, uint32_t(gx + 2), uint32_t(gy + 1), 0, 0, 0, 128);
                    }
                }
            }
            cx += adv;
        }
    }
    cx = x0;
    for (uint32_t si = 0; si < line.seg_n; si++) {
        const auto& seg = line.segs[si];
        for (uint16_t k = 0; k < seg.cnt; k++) {
            const char ch = line.buf[seg.off + k];
            const uint8_t* bits = hud_glyph(ch);
            const uint32_t adv = hud_char_advance(ch);
            const int32_t xoff = (ch == '.' || ch == '|') ? -1 : 0;
            for (int row = 0; row < 7; row++) {
                const uint8_t row_bits = bits[row];
                if (!row_bits) continue;
                for (int col = 0; col < 5; col++) {
                    if (!(row_bits & (0x10u >> col))) continue;
                    const int32_t gx = int32_t(cx) + xoff + col * 2;
                    const int32_t gy = int32_t(y0) + row * 2;
                    for (int dy = 0; dy < 2; dy++) {
                        for (int dx = 0; dx < 2; dx++) {
                            if (gx + dx >= 0 && gy + dy >= 0) {
                                const uint32_t tx = uint32_t(gx + dx), ty = uint32_t(gy + dy);
                                if (tx < kHudTexW && ty < kHudTexH)
                                    px[ty * kHudTexW + tx] = pack_premul(seg.r, seg.g, seg.b, 255);
                            }
                        }
                    }
                }
            }
            cx += adv;
        }
    }
}

bool hud_ensure_image() {
    if (g_hud.img.image) return true;
    if (g_hud.img_failed) return false;
    VkDevice d = vk_device();
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {kHudTexW, kHudTexH, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (p_vkCreateImage(d, &ci, nullptr, &g_hud.img.image) != VK_SUCCESS) {
        g_hud.img_failed = true;
        return false;
    }
    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(d, g_hud.img.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (p_vkAllocateMemory(d, &ai, nullptr, &g_hud.img.memory) != VK_SUCCESS ||
        p_vkBindImageMemory(d, g_hud.img.image, g_hud.img.memory, 0) != VK_SUCCESS) {
        p_vkDestroyImage(d, g_hud.img.image, nullptr);
        if (g_hud.img.memory) p_vkFreeMemory(d, g_hud.img.memory, nullptr);
        g_hud.img = {};
        g_hud.img_failed = true;
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = g_hud.img.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (p_vkCreateImageView(d, &vi, nullptr, &g_hud.img.view) != VK_SUCCESS) {
        p_vkDestroyImage(d, g_hud.img.image, nullptr);
        p_vkFreeMemory(d, g_hud.img.memory, nullptr);
        g_hud.img = {};
        g_hud.img_failed = true;
        return false;
    }
    g_hud.img.format = VK_FORMAT_R8G8B8A8_UNORM;
    g_hud.img.width = kHudTexW;
    g_hud.img.height = kHudTexH;
    g_hud.img.levels = 1;
    g_hud.img.layers = 1;
    g_hud.img.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    g_hud.img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

void hud_tick_and_upload(VkCommandBuffer cb) {
    if (!g_hud.cfg_loaded) hud_reload_config();
    if (g_hud.mode == HudMode::Off || !g.hud) return;

    const uint64_t now = plat::monotonic_ns();
    if (g_hud.prev_ns != 0 && now > g_hud.prev_ns) {
        const uint64_t dt_ns = now - g_hud.prev_ns;
        if (dt_ns < 5'000'000'000ull) {
            const uint32_t us = uint32_t(std::clamp<uint64_t>(dt_ns / 1000ull, 1000ull, 5'000'000ull));
            g_hud.dt_us[g_hud.dt_head] = us;
            g_hud.dt_head = (g_hud.dt_head + 1u) & 127u;
            if (g_hud.dt_count < 128u) g_hud.dt_count++;
        }
    }
    g_hud.prev_ns = now;
    if (g_hud.win_t0_ns == 0) g_hud.win_t0_ns = now;
    g_hud.win_frames++;

    if (g_hud.mode == HudMode::Full) {
        const int64_t gns = gpu_busy_last_frame_ns();
        if (gns > 0) {
            const double gms = double(gns) / 1e6;
            if (gms < 200.0) {
                g_hud.smooth_gpu_ms = (g_hud.smooth_gpu_ms <= 0.0) ? gms : (g_hud.smooth_gpu_ms * 0.85 + gms * 0.15);
            }
        }
    }

    const uint64_t elapsed = now - g_hud.win_t0_ns;
    const bool first_paint = g_hud.force_redraw && (elapsed >= 250'000'000ull || g_hud.win_frames >= 8);
    if (!first_paint && elapsed < 1'000'000'000ull) return;

    if (!hud_ensure_image()) return;

    const double fps = elapsed > 0 ? (double(g_hud.win_frames) * 1e9 / double(elapsed)) : 0.0;
    const double frame_ms = fps > 0.1 ? (1000.0 / fps) : 0.0;
    g_hud.win_frames = 0;
    g_hud.win_t0_ns = now;
    g_hud.force_redraw = false;

    double low1_fps = fps;
    if (g_hud.mode == HudMode::Full && g_hud.dt_count >= 4) {
        uint32_t sorted[128];
        const uint32_t n = g_hud.dt_count;
        std::memcpy(sorted, g_hud.dt_us, n * sizeof(uint32_t));
        std::sort(sorted, sorted + n);
        const uint32_t worst_n = std::max<uint32_t>(1u, n / 50u);
        uint64_t sum_us = 0;
        for (uint32_t i = n - worst_n; i < n; i++) sum_us += sorted[i];
        const double avg_worst_us = double(sum_us) / double(worst_n);
        if (avg_worst_us > 100.0) low1_fps = std::min(fps, 1e6 / avg_worst_us);
    }

    plat::SystemMetrics sys{};
    if (g_hud.mode == HudMode::Compact || g_hud.mode == HudMode::Full) {
        sys = plat::read_system_metrics();
    }

    // Minimalist P5R monochrome + status palette
    auto fps_color = [](double v, uint8_t& r, uint8_t& gc, uint8_t& b) {
        if (v > 0.5 && v < 18.0) { r = 236; gc = 48; b = 56; }        // P5 crimson alert
        else if (v > 0.5 && v < 25.0) { r = 248; gc = 200; b = 60; }  // P5 amber warn
        else { r = 246; gc = 245; b = 240; }                          // P5 paper white
    };
    auto temp_color = [](float c, uint8_t& r, uint8_t& gc, uint8_t& b) {
        if (c >= 45.0f) { r = 236; gc = 48; b = 56; }
        else if (c >= 40.0f) { r = 248; gc = 200; b = 60; }
        else { r = 246; gc = 245; b = 240; }
    };
    constexpr uint8_t kLblR = 176, kLblG = 176, kLblB = 184;
    constexpr uint8_t kSepR = 128, kSepG = 128, kSepB = 138;
    constexpr uint8_t kValR = 246, kValG = 245, kValB = 240;

    HudLine l1{}, l2{};
    char tmp[32];
    uint8_t fr, fg, fb;
    fps_color(fps, fr, fg, fb);

    if (g_hud.mode == HudMode::Simple) {
        std::snprintf(tmp, sizeof tmp, "%u", unsigned(std::clamp<long>(std::lround(fps), 0, 999)));
        l1.add(tmp, fr, fg, fb);
        l1.add(" FPS", kLblR, kLblG, kLblB);
    } else if (g_hud.mode == HudMode::Compact) {
        std::snprintf(tmp, sizeof tmp, "%u", unsigned(std::clamp<long>(std::lround(fps), 0, 999)));
        l1.add(tmp, fr, fg, fb);
        l1.add(" FPS", kLblR, kLblG, kLblB);
        if (sys.temp_c > 0.0f) {
            l1.add(" | ", kSepR, kSepG, kSepB);
            l1.add("TEMP ", kLblR, kLblG, kLblB);
            uint8_t tr, tg, tb;
            temp_color(sys.temp_c, tr, tg, tb);
            std::snprintf(tmp, sizeof tmp, "%.1f^C", sys.temp_c);
            l1.add(tmp, tr, tg, tb);
        }
        if (sys.power_w > 0.0f) {
            l1.add(" | ", kSepR, kSepG, kSepB);
            l1.add("PWR ", kLblR, kLblG, kLblB);
            std::snprintf(tmp, sizeof tmp, "%s%.1fW", sys.charging ? "+" : "", sys.power_w);
            l1.add(tmp, kValR, kValG, kValB);
        }
    } else {
        l1.add("FPS ", kLblR, kLblG, kLblB);
        std::snprintf(tmp, sizeof tmp, "%.1f", std::clamp(fps, 0.0, 999.9));
        l1.add(tmp, fr, fg, fb);

        l1.add("  LOW ", kLblR, kLblG, kLblB);
        uint8_t lr, lg, lb;
        fps_color(low1_fps, lr, lg, lb);
        std::snprintf(tmp, sizeof tmp, "%u", unsigned(std::clamp<long>(std::lround(low1_fps), 0, 999)));
        l1.add(tmp, lr, lg, lb);

        l1.add("  FRAME ", kLblR, kLblG, kLblB);
        std::snprintf(tmp, sizeof tmp, "%.1fms", std::clamp(frame_ms, 0.0, 999.9));
        l1.add(tmp, kValR, kValG, kValB);

        if (g_hud.smooth_gpu_ms > 0.05) {
            l1.add("  GPU ", kLblR, kLblG, kLblB);
            std::snprintf(tmp, sizeof tmp, "%.1fms", std::clamp(g_hud.smooth_gpu_ms, 0.0, 999.9));
            l1.add(tmp, kValR, kValG, kValB);
        }

        bool any2 = false;
        if (sys.ram_mb > 0) {
            l2.add("RAM ", kLblR, kLblG, kLblB);
            if (sys.ram_mb >= 1024) std::snprintf(tmp, sizeof tmp, "%.1fG", double(sys.ram_mb) / 1024.0);
            else std::snprintf(tmp, sizeof tmp, "%uM", sys.ram_mb);
            l2.add(tmp, kValR, kValG, kValB);
            any2 = true;
        }
        if (sys.temp_c > 0.0f) {
            if (any2) l2.add("  ", kLblR, kLblG, kLblB);
            l2.add("TEMP ", kLblR, kLblG, kLblB);
            uint8_t tr, tg, tb;
            temp_color(sys.temp_c, tr, tg, tb);
            std::snprintf(tmp, sizeof tmp, "%.1f^C", sys.temp_c);
            l2.add(tmp, tr, tg, tb);
            any2 = true;
        }
        if (sys.power_w > 0.0f) {
            if (any2) l2.add("  ", kLblR, kLblG, kLblB);
            l2.add("PWR ", kLblR, kLblG, kLblB);
            std::snprintf(tmp, sizeof tmp, "%s%.1fW", sys.charging ? "+" : "", sys.power_w);
            l2.add(tmp, kValR, kValG, kValB);
            any2 = true;
        }
        if (sys.battery_pct >= 0) {
            if (any2) l2.add("  ", kLblR, kLblG, kLblB);
            l2.add("BAT ", kLblR, kLblG, kLblB);
            std::snprintf(tmp, sizeof tmp, "%d%%%s", sys.battery_pct, (sys.charging && sys.power_w <= 0.0f) ? "+" : "");
            l2.add(tmp, kValR, kValG, kValB);
        }
    }

    const bool two_lines = l2.len > 0;
    const uint32_t pad_x = 12, pad_y = 8, line_h = 14, row_gap = 8;
    const uint32_t max_text_w = std::max(l1.width_px(), l2.width_px());
    const uint32_t hud_w = std::clamp<uint32_t>(max_text_w + pad_x * 2, 32u, kHudTexW);
    const uint32_t hud_h = two_lines ? (pad_y * 2 + line_h * 2 + row_gap) : (pad_y * 2 + line_h);

    if (g_hud.pixels.size() != kHudTexW * kHudTexH) g_hud.pixels.resize(kHudTexW * kHudTexH);
    std::memset(g_hud.pixels.data(), 0, kHudTexBytes);
    uint32_t* px = g_hud.pixels.data();

    const bool transparent_bg = (g_hud.bg == HudBg::Transparent);
    if (!transparent_bg) {
        // Sharp rectangular ink-black card (#0A0A0E @ 74% opacity) + cool silver hairline + 2px P5 crimson left accent.
        const uint32_t fill = pack_premul(10, 10, 14, 188);
        for (uint32_t y = 0; y < hud_h; y++) {
            uint32_t* row = px + y * kHudTexW;
            for (uint32_t x = 0; x < hud_w; x++) row[x] = fill;
        }
        for (uint32_t x = 2; x < hud_w; x++) {
            hud_plot(px, x, 0, 176, 176, 184, 145);
            hud_plot(px, x, hud_h - 1, 176, 176, 184, 145);
        }
        for (uint32_t y = 1; y + 1 < hud_h; y++) {
            hud_plot(px, hud_w - 1, y, 176, 176, 184, 145);
        }
        for (uint32_t y = 0; y < hud_h; y++) {
            hud_plot(px, 0, y, 185, 42, 52, 165);
            hud_plot(px, 1, y, 185, 42, 52, 165);
        }
    }

    hud_draw_line(px, l1, pad_x, pad_y, transparent_bg);
    if (two_lines) hud_draw_line(px, l2, pad_x, pad_y + line_h + row_gap, transparent_bg);

    Upload st = upload_alloc(kHudTexBytes, 256);
    if (!st.ptr) return;
    std::memcpy(st.ptr, px, kHudTexBytes);

    transition(cb, g_hud.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy reg{};
    reg.bufferOffset = st.offset;
    reg.bufferRowLength = kHudTexW;
    reg.bufferImageHeight = kHudTexH;
    reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    reg.imageExtent = {kHudTexW, kHudTexH, 1};
    p_vkCmdCopyBufferToImage(cb, st.buffer, g_hud.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
    transition(cb, g_hud.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    g_hud.content_w = hud_w;
    g_hud.content_h = hud_h;
    g_hud.has_texture = true;
}

// ---- Achievement Unlock Toast (lazy GPU image, zero cost when idle) -----------------------------------------------

constexpr uint32_t kToastTexW = 720;
constexpr uint32_t kToastTexH = 128;
constexpr uint32_t kToastTexBytes = kToastTexW * kToastTexH * 4;
constexpr uint64_t kToastTotalNs = 4'200'000'000ull;
constexpr uint64_t kToastSlideInNs = 350'000'000ull;
constexpr uint64_t kToastHoldEndNs = 3'850'000'000ull;

struct ToastItem {
    std::string badge;
    std::string title;
    std::string subtitle;
    uint32_t accent_rgba = 0xE40012FFu;  // R<<24 | G<<16 | B<<8 | A
    bool is_thieves_den = false;
    int emblem_kind = 4;
    std::string icon_path;
};

enum class ToastSize : uint8_t { Small = 0, Medium = 1, Large = 2 };
enum class ToastPos : uint8_t { TC = 0, TL = 1, TR = 2, BC = 3 };

struct ToastState {
    bool cfg_loaded = false;
    bool enabled = true;
    ToastSize size = ToastSize::Medium;
    ToastPos pos = ToastPos::TC;
    GpuImage img{};
    bool img_failed = false;
    bool has_texture = false;
    uint32_t content_w = kToastTexW;
    uint32_t content_h = kToastTexH;
    uint64_t start_ns = 0;
    uint64_t cur_elapsed_ns = 0;
    std::vector<uint32_t> pixels;
} g_toast;

std::mutex g_toast_mtx;
std::deque<ToastItem> g_toast_queue;
std::atomic<bool> g_toast_pending{false};
std::atomic<bool> g_toast_enabled{true};
bool g_toast_showing = false;
std::atomic<uint32_t> g_present_cfg_gen{1};
uint32_t g_present_cfg_seen = 0;
bool g_cfg_stretch = false;
bool g_cfg_shot_fps = false;
std::atomic<bool> g_cfg_shot_no_hud{false};

std::atomic<int> g_shot_delay{-1};
std::atomic<bool> g_shot_saving{false};
std::atomic<uint64_t> g_shot_last_req_ns{0};

struct ShotCapture {
    bool pending = false;
    uint32_t width = 0, height = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory img_mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer fb = VK_NULL_HANDLE;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory buf_mem = VK_NULL_HANDLE;

    void destroy(VkDevice d) {
        if (fb) p_vkDestroyFramebuffer(d, fb, nullptr);
        if (view) p_vkDestroyImageView(d, view, nullptr);
        if (image) p_vkDestroyImage(d, image, nullptr);
        if (img_mem) p_vkFreeMemory(d, img_mem, nullptr);
        if (buf) p_vkDestroyBuffer(d, buf, nullptr);
        if (buf_mem) p_vkFreeMemory(d, buf_mem, nullptr);
        *this = ShotCapture{};
    }
} g_shot;

void toast_reload_config_impl() {
    bool on = true;
    if (const char* e = std::getenv("NX_ACHIEVEMENT_TOAST"); e && e[0] == '0') on = false;
    ToastSize sz = ToastSize::Medium;
    if (const char* s = std::getenv("NX_ACH_TOAST_SIZE"); s && *s) {
        if (std::strcmp(s, "small") == 0) sz = ToastSize::Small;
        else if (std::strcmp(s, "large") == 0) sz = ToastSize::Large;
    }
    ToastPos pos = ToastPos::TC;
    if (const char* p = std::getenv("NX_ACH_TOAST_POS"); p && *p) {
        if (std::strcmp(p, "tl") == 0) pos = ToastPos::TL;
        else if (std::strcmp(p, "tr") == 0) pos = ToastPos::TR;
        else if (std::strcmp(p, "bc") == 0) pos = ToastPos::BC;
    }
    g_toast.enabled = on;
    g_toast.size = sz;
    g_toast.pos = pos;
    g_toast.cfg_loaded = true;
    g_toast_enabled.store(on, std::memory_order_release);
}

const uint8_t* toast_glyph(char raw_c) {
    static constexpr uint8_t kBlank[7]   = {0, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t kExcl[7]    = {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
    static constexpr uint8_t kQues[7]    = {0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04};
    static constexpr uint8_t kComma[7]   = {0x00, 0x00, 0x00, 0x00, 0x04, 0x04, 0x08};
    static constexpr uint8_t kApos[7]    = {0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00};
    static constexpr uint8_t kQuote[7]   = {0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00};
    static constexpr uint8_t kLParen[7]  = {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02};
    static constexpr uint8_t kRParen[7]  = {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08};
    static constexpr uint8_t kAmp[7]     = {0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D};
    static constexpr uint8_t kHash[7]    = {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A};
    static constexpr uint8_t kUndersc[7] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F};

    char c = raw_c;
    if (c >= 'a' && c <= 'z') c = char(c - ('a' - 'A'));
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
        c == '.' || c == '%' || c == '|' || c == '+' || c == '-' || c == ':' || c == '/')
        return hud_glyph(c);
    switch (c) {
        case '!': return kExcl;
        case '?': return kQues;
        case ',': return kComma;
        case '\'': return kApos;
        case '"': return kQuote;
        case '(': return kLParen;
        case ')': return kRParen;
        case '&': return kAmp;
        case '#': return kHash;
        case '_': return kUndersc;
        default: return kBlank;
    }
}

std::string toast_ascii_clean(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        const unsigned char b = static_cast<unsigned char>(in[i]);
        if (b >= 0x20 && b < 0x7F) {
            out.push_back(char(b));
        } else if (b == 0xC3 && i + 1 < in.size()) {
            const unsigned char c = static_cast<unsigned char>(in[++i]);
            // Fold common UTF-8 Latin-1 accented letters to crisp ASCII for the 5x7 bitmap font.
            if (c >= 0x80 && c <= 0x85) out.push_back('A');
            else if (c == 0x87) out.push_back('C');
            else if (c >= 0x88 && c <= 0x8B) out.push_back('E');
            else if (c >= 0x8C && c <= 0x8F) out.push_back('I');
            else if (c == 0x91) out.push_back('N');
            else if (c >= 0x92 && c <= 0x96) out.push_back('O');
            else if (c >= 0x99 && c <= 0x9C) out.push_back('U');
            else if (c >= 0xA0 && c <= 0xA5) out.push_back('a');
            else if (c == 0xA7) out.push_back('c');
            else if (c >= 0xA8 && c <= 0xAB) out.push_back('e');
            else if (c >= 0xAC && c <= 0xAF) out.push_back('i');
            else if (c == 0xB1) out.push_back('n');
            else if (c >= 0xB2 && c <= 0xB6) out.push_back('o');
            else if (c >= 0xB9 && c <= 0xBC) out.push_back('u');
            else if (c == 0x9F) { out.push_back('s'); out.push_back('s'); }
        } else if (b >= 0xC0) {
            // Skip multi-byte UTF-8 continuation bytes cleanly.
            while (i + 1 < in.size() && (static_cast<unsigned char>(in[i + 1]) & 0xC0) == 0x80) i++;
        }
    }
    return out;
}

uint32_t toast_char_advance(char c, int scale) {
    if (c == ' ') return uint32_t(4 * scale);
    if (c == '.' || c == ',' || c == '\'' || c == '!' || c == ':') return uint32_t(3 * scale);
    if (c == 'I' || c == 'i' || c == 'l') return uint32_t(4 * scale);
    return uint32_t(6 * scale);
}

void toast_draw_text(uint32_t* px, const std::string& raw, int32_t x0, int32_t y0, int scale, int32_t max_w,
                     uint8_t r, uint8_t g, uint8_t b) {
    std::string text = toast_ascii_clean(raw);
    int32_t total_w = 0;
    for (char ch : text) total_w += int32_t(toast_char_advance(ch, scale));
    if (total_w > max_w && max_w > int32_t(12 * scale)) {
        const int32_t ell_w = int32_t(toast_char_advance('.', scale) * 3);
        while (!text.empty() && total_w + ell_w > max_w) {
            total_w -= int32_t(toast_char_advance(text.back(), scale));
            text.pop_back();
        }
        text += "...";
    }
    int32_t cx = x0;
    const uint32_t col_px = pack_premul(r, g, b, 255);
    const uint32_t sh_px = pack_premul(0, 0, 0, 180);
    for (char ch : text) {
        const uint8_t* bits = toast_glyph(ch);
        const int32_t adv = int32_t(toast_char_advance(ch, scale));
        for (int row = 0; row < 7; row++) {
            const uint8_t rb = bits[row];
            if (!rb) continue;
            for (int col = 0; col < 5; col++) {
                if (!(rb & (0x10u >> col))) continue;
                const int32_t gx = cx + col * scale;
                const int32_t gy = y0 + row * scale;
                // Drop shadow + crisp foreground glyph
                for (int dy = 0; dy < scale; dy++) {
                    for (int dx = 0; dx < scale; dx++) {
                        const int32_t sx = gx + dx + 1, sy = gy + dy + 1;
                        if (sx >= 0 && sy >= 0 && uint32_t(sx) < kToastTexW && uint32_t(sy) < kToastTexH)
                            px[uint32_t(sy) * kToastTexW + uint32_t(sx)] = sh_px;
                    }
                }
            }
        }
        for (int row = 0; row < 7; row++) {
            const uint8_t rb = bits[row];
            if (!rb) continue;
            for (int col = 0; col < 5; col++) {
                if (!(rb & (0x10u >> col))) continue;
                const int32_t gx = cx + col * scale;
                const int32_t gy = y0 + row * scale;
                for (int dy = 0; dy < scale; dy++) {
                    for (int dx = 0; dx < scale; dx++) {
                        const int32_t tx = gx + dx, ty = gy + dy;
                        if (tx >= 0 && ty >= 0 && uint32_t(tx) < kToastTexW && uint32_t(ty) < kToastTexH)
                            px[uint32_t(ty) * kToastTexW + uint32_t(tx)] = col_px;
                    }
                }
            }
        }
        cx += adv;
    }
}

void toast_draw_trophy_icon(uint32_t* px, int32_t ox, int32_t oy, uint8_t ar, uint8_t ag, uint8_t ab) {
    // Crisp 12x12 pixel trophy emblem drawn at 3x scale (36x36 px).
    static const char* kCup[12] = {
        "  ########  ",
        "  ########  ",
        "# ######## #",
        "#  ######  #",
        "## ###### ##",
        "   ######   ",
        "    ####    ",
        "     ##     ",
        "     ##     ",
        "    ####    ",
        "   ######   ",
        "  ########  ",
    };
    const uint32_t fg = pack_premul(ar, ag, ab, 255);
    const uint32_t hi = pack_premul(uint8_t(std::min(255, int(ar) + 60)),
                                    uint8_t(std::min(255, int(ag) + 60)),
                                    uint8_t(std::min(255, int(ab) + 40)), 255);
    for (int r = 0; r < 12; r++) {
        for (int c = 0; c < 12; c++) {
            if (kCup[r][c] != '#') continue;
            const uint32_t col = (c == 4 || c == 5) && r < 5 ? hi : fg;
            for (int dy = 0; dy < 3; dy++) {
                for (int dx = 0; dx < 3; dx++) {
                    const int32_t tx = ox + c * 3 + dx;
                    const int32_t ty = oy + r * 3 + dy;
                    if (tx >= 0 && ty >= 0 && uint32_t(tx) < kToastTexW && uint32_t(ty) < kToastTexH)
                        px[uint32_t(ty) * kToastTexW + uint32_t(tx)] = col;
                }
            }
        }
    }
}

bool toast_ensure_image() {
    if (g_toast.img.image) return true;
    if (g_toast.img_failed) return false;
    VkDevice d = vk_device();
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {kToastTexW, kToastTexH, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (p_vkCreateImage(d, &ci, nullptr, &g_toast.img.image) != VK_SUCCESS) {
        g_toast.img_failed = true;
        return false;
    }
    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(d, g_toast.img.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (p_vkAllocateMemory(d, &ai, nullptr, &g_toast.img.memory) != VK_SUCCESS ||
        p_vkBindImageMemory(d, g_toast.img.image, g_toast.img.memory, 0) != VK_SUCCESS) {
        p_vkDestroyImage(d, g_toast.img.image, nullptr);
        if (g_toast.img.memory) p_vkFreeMemory(d, g_toast.img.memory, nullptr);
        g_toast.img = {};
        g_toast.img_failed = true;
        return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = g_toast.img.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (p_vkCreateImageView(d, &vi, nullptr, &g_toast.img.view) != VK_SUCCESS) {
        p_vkDestroyImage(d, g_toast.img.image, nullptr);
        p_vkFreeMemory(d, g_toast.img.memory, nullptr);
        g_toast.img = {};
        g_toast.img_failed = true;
        return false;
    }
    g_toast.img.format = VK_FORMAT_R8G8B8A8_UNORM;
    g_toast.img.width = kToastTexW;
    g_toast.img.height = kToastTexH;
    g_toast.img.levels = 1;
    g_toast.img.layers = 1;
    g_toast.img.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    g_toast.img.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

float toast_slide_factor() {
    const uint64_t t = g_toast.cur_elapsed_ns;
    if (t < kToastSlideInNs) {
        const float u = float(t) / float(kToastSlideInNs);
        const float inv = 1.0f - u;
        return 1.0f - inv * inv * inv;  // ease-out cubic
    }
    if (t > kToastHoldEndNs) {
        const float u = std::clamp(float(t - kToastHoldEndNs) / float(kToastTotalNs - kToastHoldEndNs), 0.0f, 1.0f);
        return 1.0f - u * u * u;  // ease-in cubic
    }
    return 1.0f;
}

void toast_render_and_upload(VkCommandBuffer cb, const ToastItem& item) {
    if (!toast_ensure_image()) return;
    if (g_toast.pixels.size() != kToastTexW * kToastTexH) g_toast.pixels.resize(kToastTexW * kToastTexH);
    uint32_t* px = g_toast.pixels.data();
    std::memset(px, 0, kToastTexBytes);

    bool rendered_jni = false;
#if defined(__ANDROID__)
    {
        std::vector<uint32_t> jni_px;
        uint32_t jw = 0, jh = 0;
        if (plat::render_achievement_toast(
                    item.badge.c_str(), item.title.c_str(), item.subtitle.c_str(),
                    item.accent_rgba, item.is_thieves_den, item.emblem_kind,
                    item.icon_path.empty() ? nullptr : item.icon_path.c_str(),
                    kToastTexW, kToastTexH, jni_px, jw, jh) &&
            jw >= 64u && jw <= kToastTexW && jh >= 32u && jh <= kToastTexH) {
            for (uint32_t y = 0; y < jh; y++) {
                std::memcpy(px + size_t(y) * kToastTexW, jni_px.data() + size_t(y) * jw, size_t(jw) * 4);
            }
            g_toast.content_w = jw;
            g_toast.content_h = jh;
            rendered_jni = true;
        }
    }
#endif

    if (!rendered_jni) {
        const uint8_t ar = uint8_t((item.accent_rgba >> 24) & 0xFFu);
        const uint8_t ag = uint8_t((item.accent_rgba >> 16) & 0xFFu);
        const uint8_t ab = uint8_t((item.accent_rgba >> 8) & 0xFFu);

        const std::string clean_badge = toast_ascii_clean(item.badge);
        const std::string clean_title = toast_ascii_clean(item.title);
        const std::string clean_sub = toast_ascii_clean(item.subtitle);
        int32_t badge_w = 0, title_w3 = 0, title_w2 = 0, sub_w = 0;
        for (char ch : clean_badge) badge_w += int32_t(toast_char_advance(ch, 2));
        for (char ch : clean_title) {
            title_w3 += int32_t(toast_char_advance(ch, 3));
            title_w2 += int32_t(toast_char_advance(ch, 2));
        }
        for (char ch : clean_sub) sub_w += int32_t(toast_char_advance(ch, 2));

        const int32_t tx = 112;
        const int32_t max_text_cap = 396;
        const int title_scale = (title_w3 <= max_text_cap) ? 3 : 2;
        const int32_t used_title_w = (title_scale == 3) ? title_w3 : std::min(title_w2, max_text_cap);
        const int32_t widest = std::max(badge_w + 18, std::max(used_title_w, sub_w));
        const uint32_t fb_w = std::clamp<uint32_t>(uint32_t(tx + widest + 42), 340u, 544u);
        const uint32_t fb_h = 92u;

        constexpr float kTopY = 2.0f;
        constexpr float kBotY = 84.0f;
        constexpr float kPlateH = kBotY - kTopY;
        constexpr float kSkew = 18.0f;
        const float plate_r_base = float(fb_w) - 12.0f;
        auto plate_left = [](float y) { return 8.0f + kSkew * (1.0f - (y - kTopY) / kPlateH); };
        auto plate_right = [plate_r_base](float y) { return plate_r_base - kSkew * ((y - kTopY) / kPlateH); };

        const uint32_t echo_px = pack_premul(ar, ag, ab, 215);
        const uint32_t shadow_px = pack_premul(10, 10, 12, 232);
        for (int32_t sy = int32_t(kTopY); sy <= int32_t(kBotY); sy++) {
            const int32_t ex_y = sy + 7;
            if (ex_y >= 0 && uint32_t(ex_y) < fb_h) {
                const int32_t l = std::max(0, int32_t(plate_left(float(sy))) + 9);
                const int32_t r = std::min(int32_t(fb_w) - 1, int32_t(plate_right(float(sy))) + 9);
                uint32_t* row = px + uint32_t(ex_y) * kToastTexW;
                for (int32_t x = l; x <= r; x++) row[x] = echo_px;
            }
        }
        for (int32_t sy = int32_t(kTopY); sy <= int32_t(kBotY); sy++) {
            const int32_t sh_y = sy + 5;
            if (sh_y >= 0 && uint32_t(sh_y) < fb_h) {
                const int32_t l = std::max(0, int32_t(plate_left(float(sy))) + 6);
                const int32_t r = std::min(int32_t(fb_w) - 1, int32_t(plate_right(float(sy))) + 6);
                uint32_t* row = px + uint32_t(sh_y) * kToastTexW;
                for (int32_t x = l; x <= r; x++) row[x] = shadow_px;
            }
        }

        const uint32_t border_px = pack_premul(246, 245, 240, 255);
        const uint32_t blade_px = pack_premul(ar, ag, ab, 255);
        const uint32_t seam_px = item.is_thieves_den ? pack_premul(255, 230, 0, 255) : border_px;
        const uint32_t body_px = item.is_thieves_den ? pack_premul(26, 10, 14, 246) : pack_premul(10, 10, 14, 244);
        const uint32_t band_px = item.is_thieves_den ? pack_premul(110, 10, 20, 244) : pack_premul(24, 24, 32, 244);
        for (int32_t y = int32_t(kTopY); y <= int32_t(kBotY); y++) {
            const float fy = float(y);
            const float fl = plate_left(fy);
            const float fr = plate_right(fy);
            const int32_t l = std::max(0, int32_t(std::floor(fl)));
            const int32_t r = std::min(int32_t(fb_w) - 1, int32_t(std::ceil(fr)));
            uint32_t* row = px + uint32_t(y) * kToastTexW;
            const bool h_border = (y < 5 || y >= 82);
            for (int32_t x = l; x <= r; x++) {
                const float fx = float(x);
                const float dl = fx - fl;
                const float dr = fr - fx;
                if (dl < 0.0f || dr < 0.0f) continue;
                if (h_border || dl < 3.2f || dr < 3.2f) row[x] = border_px;
                else if (dl < 21.0f) row[x] = blade_px;
                else if (dl < 24.0f) row[x] = seam_px;
                else if (dr >= 22.0f && dr <= 42.0f) row[x] = band_px;
                else row[x] = body_px;
            }
        }

        const uint32_t tile_fill = pack_premul(22, 22, 28, 255);
        const uint32_t tile_border = item.is_thieves_den ? pack_premul(255, 230, 0, 255) : blade_px;
        for (int32_t y = 16; y <= 70; y++) {
            const float fl = plate_left(float(y));
            const float tl = fl + 29.0f;
            const float tr = fl + 79.0f;
            const int32_t l = std::max(0, int32_t(std::floor(tl)));
            const int32_t r = std::min(int32_t(fb_w) - 1, int32_t(std::ceil(tr)));
            uint32_t* row = px + uint32_t(y) * kToastTexW;
            const bool h_eb = (y < 18 || y > 68);
            for (int32_t x = l; x <= r; x++) {
                const float fx = float(x);
                if (fx < tl || fx > tr) continue;
                const bool v_eb = (fx - tl < 2.2f || tr - fx < 2.2f);
                row[x] = (h_eb || v_eb) ? tile_border : tile_fill;
            }
        }
        toast_draw_trophy_icon(px, 52, 25, ar, ag, ab);

        const int32_t max_w = int32_t(fb_w) - tx - 28;
        const float tag_base_w = float(std::max(40, badge_w + 18));
        for (int32_t y = 10; y <= 29; y++) {
            const float shift = kSkew * (1.0f - (float(y) - kTopY) / kPlateH) - kSkew * (1.0f - (19.5f - kTopY) / kPlateH);
            const float tl = 108.0f + shift;
            const float tr = std::min(plate_right(float(y)) - 14.0f, tl + tag_base_w);
            const int32_t l = std::max(0, int32_t(std::floor(tl)));
            const int32_t r = std::min(int32_t(fb_w) - 1, int32_t(std::ceil(tr)));
            uint32_t* row = px + uint32_t(y) * kToastTexW;
            for (int32_t x = l; x <= r; x++) {
                if (float(x) >= tl && float(x) <= tr) row[x] = blade_px;
            }
        }
        const bool bright_accent = (int(ar) * 299 + int(ag) * 587 + int(ab) * 114) > 110000;
        const uint8_t btr = bright_accent ? 10 : 246;
        const uint8_t btg = bright_accent ? 10 : 245;
        const uint8_t btb = bright_accent ? 14 : 240;
        toast_draw_text(px, item.badge, tx + 2, 13, 2, max_w, btr, btg, btb);
        toast_draw_text(px, item.title, tx - 4, title_scale == 3 ? 35 : 39, title_scale, max_w, 246, 245, 240);
        toast_draw_text(px, item.subtitle, tx - 6, 63, 2, max_w, 255, 230, 0);

        g_toast.content_w = fb_w;
        g_toast.content_h = fb_h;
    }

    Upload st = upload_alloc(kToastTexBytes, 256);
    if (!st.ptr) return;
    std::memcpy(st.ptr, px, kToastTexBytes);

    transition(cb, g_toast.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy reg{};
    reg.bufferOffset = st.offset;
    reg.bufferRowLength = kToastTexW;
    reg.bufferImageHeight = kToastTexH;
    reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    reg.imageExtent = {kToastTexW, kToastTexH, 1};
    p_vkCmdCopyBufferToImage(cb, st.buffer, g_toast.img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
    transition(cb, g_toast.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_toast.has_texture = true;
}

void toast_tick_and_upload(VkCommandBuffer cb) {
    if (!g_toast.cfg_loaded) toast_reload_config_impl();
    if (!g_toast.enabled) {
        g_toast_showing = false;
        return;
    }
    if (!g_toast_showing && !g_toast_pending.load(std::memory_order_acquire)) return;
    if (!g.hud) return;

    const uint64_t now = plat::monotonic_ns();
    if (g_toast_showing) {
        g_toast.cur_elapsed_ns = (now >= g_toast.start_ns) ? (now - g_toast.start_ns) : 0;
        if (g_toast.cur_elapsed_ns < kToastTotalNs) return;
        g_toast_showing = false;
    }

    ToastItem next;
    bool have = false;
    {
        std::lock_guard<std::mutex> lk(g_toast_mtx);
        if (!g_toast_queue.empty()) {
            next = std::move(g_toast_queue.front());
            g_toast_queue.pop_front();
            have = true;
        }
        g_toast_pending.store(!g_toast_queue.empty(), std::memory_order_release);
    }
    if (!have) return;

    toast_render_and_upload(cb, next);
    if (g_toast.has_texture) {
        g_toast.start_ns = now;
        g_toast.cur_elapsed_ns = 0;
        g_toast_showing = true;
    }
}

void refresh_present_config() {
    g.cfg_sgsr = read_sgsr_env();
    g.cfg_fsr = read_fsr_env();
    g.cfg_cas = read_cas_env();
    g.cfg_fxaa = read_fxaa_env();
    hud_reload_config();
    toast_reload_config_impl();
    g.cfg_color = read_color_profile_env();
    g.cfg_cas_strength = read_cas_strength_env();
    g.cfg_fsr_sharp = read_fsr_sharpness_env();
    g.cfg_sgsr_sharp = read_sgsr_sharp_env();
    g.fsr_logged = false;
    g.enhance_logged = false;
    sampler_refresh_config();
    draw_refresh_config();
    pipeline_refresh_config();
}

bool sgsr_on() { return g.cfg_sgsr; }
float sgsr_sharpness() { return g.cfg_sgsr_sharp; }
bool fsr_on() { return g.cfg_fsr; }
bool cas_on() { return g.cfg_cas; }
float cas_strength() { return g.cfg_cas_strength; }
bool fxaa_on() { return g.cfg_fxaa; }
int color_profile() { return g.cfg_color; }
float fsr_sharpness() { return g.cfg_fsr_sharp; }

VkShaderModule module(const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    p_vkCreateShaderModule(vk_device(), &ci, nullptr, &m);
    return m;
}

void destroy_targets() {
    VkDevice d = vk_device();
    g_shot.destroy(d);
    shot_no_hud_release();
    for (VkFramebuffer f : g.framebuffers) p_vkDestroyFramebuffer(d, f, nullptr);
    for (VkImageView v : g.views) p_vkDestroyImageView(d, v, nullptr);
    g.framebuffers.clear(), g.views.clear();
    std::memset(g.set_cache, 0, sizeof g.set_cache);
    g.set_cache_next = 0;
}

VkDescriptorSet get_present_set(VkImageView view, VkBuffer ubo_buf, bool cache = true) {
    const uint64_t ep = (cache && async_gpu()) ? frame_descriptor_epoch(false) : 0;
    if (ep) {
        for (const auto& c : g.set_cache) {
            if (c.epoch == ep && c.view == view && c.ubo_buf == ubo_buf && c.set != VK_NULL_HANDLE)
                return c.set;
        }
    }
    VkDescriptorSet set = descriptor_set(g.set_layout);
    if (!set) return VK_NULL_HANDLE;
    VkDescriptorImageInfo ii{g.sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo bi{ubo_buf, 0, kOverlayBytes};
    VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    w[0].dstSet = set, w[0].descriptorCount = 1, w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].pImageInfo = &ii;
    w[1].dstSet = set, w[1].dstBinding = 1, w[1].descriptorCount = 1, w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w[1].pBufferInfo = &bi;
    p_vkUpdateDescriptorSets(vk_device(), 2, w, 0, nullptr);
    if (ep) {
        g.set_cache[g.set_cache_next & 7] = {ep, view, ubo_buf, set};
        g.set_cache_next++;
    }
    return set;
}

// A full-target triangle drawn with the fragment shader `code` in render pass `pass` (g.layout). With `vertex`: that
// vertex shader instead, a triangle strip, blended as overlay.frag wants (colour ONE + SRC_ALPHA, alpha kept).
bool build_pipeline(VkRenderPass pass, const uint32_t* code, size_t bytes, VkPipeline* out,
                    const uint32_t* vertex = nullptr, size_t vertex_bytes = 0) {
    VkDevice d = vk_device();
    VkShaderModule vs = vertex ? module(vertex, vertex_bytes) : module(kVertex, sizeof kVertex);
    VkShaderModule fs = module(code, bytes);
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT, stages[0].module = vs, stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT, stages[1].module = fs, stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = vertex ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL, rs.cullMode = VK_CULL_MODE_NONE, rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.colorWriteMask = 0xF;
    if (vertex) {
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE, blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend.colorBlendOp = VK_BLEND_OP_ADD;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1, cb.pAttachments = &blend;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2, ds.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2, gp.pStages = stages;
    gp.pVertexInputState = &vin, gp.pInputAssemblyState = &ia, gp.pViewportState = &vp;
    gp.pRasterizationState = &rs, gp.pMultisampleState = &ms, gp.pColorBlendState = &cb, gp.pDynamicState = &ds;
    gp.layout = g.layout, gp.renderPass = pass;
    VkResult r = p_vkCreateGraphicsPipelines(d, pipeline_cache(), 1, &gp, nullptr, out);
    p_vkDestroyShaderModule(d, vs, nullptr);
    p_vkDestroyShaderModule(d, fs, nullptr);
    return r == VK_SUCCESS;
}

// Single-pass FP16 SGSR v1 & Mobile FSR 1.0 pipelines (built directly on g.render_pass; no intermediate pass).
bool make_sgsr() {
    return build_pipeline(g.render_pass, kSgsr, sizeof kSgsr, &g.sgsr);
}

bool make_fsr() {
    return build_pipeline(g.render_pass, kRcas, sizeof kRcas, &g.rcas);
}

bool make_pipeline(VkFormat format) {
    VkDevice d = vk_device();
    VkAttachmentDescription color{};
    color.format = format;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;  // every pixel is written
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1, rpi.pAttachments = &color;
    rpi.subpassCount = 1, rpi.pSubpasses = &sub;
    rpi.dependencyCount = 1, rpi.pDependencies = &dep;
    if (p_vkCreateRenderPass(d, &rpi, nullptr, &g.render_pass) != VK_SUCCESS) return false;

    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (p_vkCreateSampler(d, &si, nullptr, &g.sampler) != VK_SUCCESS) return false;
    VkDescriptorSetLayoutBinding b[2] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, &g.sampler},
        {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = 2, dli.pBindings = b;
    if (p_vkCreateDescriptorSetLayout(d, &dli, nullptr, &g.set_layout) != VK_SUCCESS) return false;
    VkPushConstantRange push{kPushStages, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1, pli.pSetLayouts = &g.set_layout;
    pli.pushConstantRangeCount = 1, pli.pPushConstantRanges = &push;
    if (p_vkCreatePipelineLayout(d, &pli, nullptr, &g.layout) != VK_SUCCESS) return false;

    VkResult ok = build_pipeline(g.render_pass, kFragment, sizeof kFragment, &g.pipeline) ? VK_SUCCESS : VK_ERROR_UNKNOWN;
    if (ok == VK_SUCCESS && !build_pipeline(g.render_pass, kOverlayFragment, sizeof kOverlayFragment, &g.overlay,
                                            kOverlayVertex, sizeof kOverlayVertex)) {
        log("nvn/vk: touch controls pipeline unavailable: they are not drawn");
        g.overlay = VK_NULL_HANDLE;
    }
    if (ok == VK_SUCCESS && !build_pipeline(g.render_pass, kHudFragment, sizeof kHudFragment, &g.hud,
                                            kHudVertex, sizeof kHudVertex)) {
        log("nvn/vk: metrics HUD pipeline unavailable");
        g.hud = VK_NULL_HANDLE;
    }
    if (ok == VK_SUCCESS && sgsr_on() && !make_sgsr()) log("nvn/vk: SGSR unavailable: plain scaling");
    if (ok == VK_SUCCESS && fsr_on() && !make_fsr()) log("nvn/vk: FSR unavailable: plain scaling");
    if (ok == VK_SUCCESS && (cas_on() || drs_enabled()) && !fxaa_on() &&
        !build_pipeline(g.render_pass, kCas, sizeof kCas, &g.cas))
        log("nvn/vk: CAS unavailable: plain scaling");
    if (ok == VK_SUCCESS && fxaa_on() && !build_pipeline(g.render_pass, kFxaa, sizeof kFxaa, &g.fxaa))
        log("nvn/vk: FXAA unavailable: plain scaling");
    g.format = format;
    return ok == VK_SUCCESS;
}

}  // namespace

void present_reload_live_settings() {
    g_present_cfg_gen.fetch_add(1, std::memory_order_release);
}

void toast_reload_config() {
    toast_reload_config_impl();
}

void push_achievement_toast(const char* badge, const char* title, const char* subtitle, uint32_t accent_rgba,
                            bool is_thieves_den, int emblem_kind, const char* icon_path) {
    if (!g_toast_enabled.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lk(g_toast_mtx);
    if (g_toast_queue.size() >= 16) return;
    g_toast_queue.push_back({
        badge ? badge : "ACHIEVEMENT UNLOCKED",
        title ? title : "",
        subtitle ? subtitle : "",
        accent_rgba ? accent_rgba : 0xE40012FFu,
        is_thieves_den,
        emblem_kind,
        icon_path ? icon_path : "",
    });
    g_toast_pending.store(true, std::memory_order_release);
}

bool present_pass_wanted() {
    static const bool on = [] {
        const char* e = std::getenv("NX_PRESENT_PASS");
#if defined(__ANDROID__)
        return !e || e[0] != '0';
#else
        return (e && e[0] == '1') || fsr_on();  // FSR is a pass of this one
#endif
    }();
    return on;
}

void present_pass_release() { destroy_targets(); }  // before the swapchain whose images they view is destroyed
bool present_pass_failed() { return g.failed; }

bool present_pass_targets(VkFormat format, const std::vector<VkImage>& images, VkExtent2D extent,
                          VkSurfaceTransformFlagBitsKHR transform) {
    if (!present_pass_wanted() || g.failed) return false;
    destroy_targets();
    if (g.format != format && g.pipeline) {  // a new swapchain format: a new render pass and pipeline
        VkDevice d = vk_device();
        p_vkDestroyPipeline(d, g.pipeline, nullptr);
        if (g.overlay) p_vkDestroyPipeline(d, g.overlay, nullptr);
        if (g.hud) p_vkDestroyPipeline(d, g.hud, nullptr);
        p_vkDestroyRenderPass(d, g.render_pass, nullptr);
        g.pipeline = g.overlay = g.hud = VK_NULL_HANDLE, g.render_pass = VK_NULL_HANDLE;
        if (g.sgsr) p_vkDestroyPipeline(d, g.sgsr, nullptr);
        if (g.rcas) p_vkDestroyPipeline(d, g.rcas, nullptr);
        if (g.cas) p_vkDestroyPipeline(d, g.cas, nullptr);
        if (g.fxaa) p_vkDestroyPipeline(d, g.fxaa, nullptr);
        g.sgsr = g.rcas = g.cas = g.fxaa = VK_NULL_HANDLE;
    }
    refresh_present_config();
    if (!g.pipeline && !make_pipeline(format)) {
        log("nvn/vk: present pass unavailable: frames are blitted");
        g.failed = true;
        return false;
    }
    // Lazily build newly toggled enhancement pipelines when relaunching in the same process.
    if (g.render_pass) {
        if (sgsr_on() && !g.sgsr) make_sgsr();
        if (fsr_on() && !g.rcas) make_fsr();
        if ((cas_on() || drs_enabled()) && !fxaa_on() && !g.cas) build_pipeline(g.render_pass, kCas, sizeof kCas, &g.cas);
        if (fxaa_on() && !g.fxaa) build_pipeline(g.render_pass, kFxaa, sizeof kFxaa, &g.fxaa);
    }
    VkDevice d = vk_device();
    for (VkImage img : images) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = img, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView v = VK_NULL_HANDLE;
        p_vkCreateImageView(d, &vi, nullptr, &v);
        g.views.push_back(v);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = g.render_pass, fi.attachmentCount = 1, fi.pAttachments = &v;
        fi.width = extent.width, fi.height = extent.height, fi.layers = 1;
        VkFramebuffer fb = VK_NULL_HANDLE;
        if (p_vkCreateFramebuffer(d, &fi, nullptr, &fb) != VK_SUCCESS) return false;
        g.framebuffers.push_back(fb);
    }
    g.extent = extent, g.transform = transform;
    return true;
}

bool present_pass_record(VkCommandBuffer cb, GpuImage& src, const int32_t* crop, uint32_t index) {
    if (!g.pipeline || index >= g.framebuffers.size() || !src.view || src.levels != 1 || src.layers != 1 ||
        src.view_type != VK_IMAGE_VIEW_TYPE_2D || !(src.aspect & VK_IMAGE_ASPECT_COLOR_BIT))
        return false;
    const uint32_t cfg_gen = g_present_cfg_gen.load(std::memory_order_acquire);
    if (cfg_gen != g_present_cfg_seen) {
        g_present_cfg_seen = cfg_gen;
        g.cfg_sgsr = read_sgsr_env();
        g.cfg_fsr = read_fsr_env();
        g.cfg_cas = read_cas_env();
        g.cfg_fxaa = read_fxaa_env();
        g.cfg_color = read_color_profile_env();
        g.cfg_cas_strength = read_cas_strength_env();
        g.cfg_fsr_sharp = read_fsr_sharpness_env();
        g.cfg_sgsr_sharp = read_sgsr_sharp_env();
        g.fsr_logged = false;
        g.enhance_logged = false;
        const char* stretch_e = std::getenv("NX_STRETCH");
        g_cfg_stretch = stretch_e && (stretch_e[0] == '1' || std::strcmp(stretch_e, "true") == 0);
        const char* shot_fps_e = std::getenv("NX_SCREENSHOT_FPS");
        g_cfg_shot_fps = shot_fps_e && (shot_fps_e[0] == '1' || std::strcmp(shot_fps_e, "true") == 0);
        const char* shot_nh_e = std::getenv("NX_SCREENSHOT_NO_HUD");
        const bool shot_nh = shot_nh_e && (shot_nh_e[0] == '1' || std::strcmp(shot_nh_e, "true") == 0);
        g_cfg_shot_no_hud.store(shot_nh, std::memory_order_release);
        hud_reload_config();
        toast_reload_config_impl();
        draw_refresh_config();
        if (g.render_pass) {
            if (sgsr_on() && !g.sgsr) make_sgsr();
            if (fsr_on() && !g.rcas) make_fsr();
            if ((cas_on() || drs_enabled()) && !fxaa_on() && !g.cas)
                build_pipeline(g.render_pass, kCas, sizeof kCas, &g.cas);
            if (fxaa_on() && !g.fxaa) build_pipeline(g.render_pass, kFxaa, sizeof kFxaa, &g.fxaa);
        }
    }
    transition(cb, src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    hud_tick_and_upload(cb);
    toast_tick_and_upload(cb);

    Push p{};
    // Host uv -> upright uv, undoing the clockwise turn the display applies (as vk_present.cpp).
    static const float kRot[4][6] = {{1, 0, 0, 1, 0, 0}, {0, -1, 1, 0, 0, 1}, {-1, 0, 0, -1, 1, 1}, {0, 1, -1, 0, 1, 0}};
    int r = g.transform == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR    ? 1
            : g.transform == VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR ? 2
            : g.transform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR ? 3
                                                                     : 0;
    std::memcpy(p.rot, kRot[r], 4 * sizeof(float));
    p.off[0] = kRot[r][4], p.off[1] = kRot[r][5];
    // The part of the texture shown (nvnWindowSetCrop), fit into the upright target keeping its aspect.
    float cx = 0, cy = 0, cw = float(src.width), ch = float(src.height);
    if (crop && crop[2] > 0 && crop[3] > 0 && crop[0] + crop[2] <= int32_t(src.width) &&
        crop[1] + crop[3] <= int32_t(src.height))
        cx = float(crop[0]), cy = float(crop[1]), cw = float(crop[2]), ch = float(crop[3]);
    p.crop[0] = cx / float(src.width), p.crop[1] = cy / float(src.height);
    p.crop[2] = cw / float(src.width), p.crop[3] = ch / float(src.height);
    bool sideways = r == 1 || r == 3;
    float tw = float(sideways ? g.extent.height : g.extent.width), th = float(sideways ? g.extent.width : g.extent.height);
    float bw = 1.0f, bh = 1.0f;
    if (g_cfg_stretch) {
        p.box[0] = 0.0f, p.box[1] = 0.0f, p.box[2] = 1.0f, p.box[3] = 1.0f;
    } else {
        float scale = std::min(tw / cw, th / ch);
        bw = cw * scale / tw, bh = ch * scale / th;
        p.box[0] = (1 - bw) / 2, p.box[1] = (1 - bh) / 2, p.box[2] = bw, p.box[3] = bh;
    }
    // The touch controls (platform_android_input.cpp), in upright uv; none elsewhere.
    plat::OverlayShape shapes[kOverlayMax];
    size_t count = plat::touch_overlay(shapes, kOverlayMax);
    // The set is cached per (descriptor epoch, view, upload buffer) while dynamic UBO offsets change per frame.
    Upload ubo = upload_alloc(kOverlayBytes, 256);
    if (count) {
        std::memset(ubo.ptr, 0, kOverlayBytes);
        std::memcpy(static_cast<uint8_t*>(ubo.ptr) + 16 * kOverlayMax, kFont, sizeof kFont);
        auto* dst = reinterpret_cast<float*>(ubo.ptr);
        for (size_t k = 0; k < count; k++)
            dst[4 * k] = shapes[k].x, dst[4 * k + 1] = shapes[k].y, dst[4 * k + 2] = shapes[k].r,
            dst[4 * k + 3] = std::clamp(shapes[k].alpha, 0.0f, 1.0f) + 4.0f * float(shapes[k].label);  // overlay.frag
    }
    VkDescriptorSet set = get_present_set(src.view, ubo.buffer);
    if (!set) return false;
    uint32_t dyn_off = uint32_t(ubo.offset);
    p.off[3] = tw / th;

    // Single-pass FP16 SGSR v1, FP16 Mobile FSR 1.0, 9-tap luma CAS, Mobile FXAA, and 0-cost Color Profile grading.
    static const bool drs_auto_cas = [] {
        const char* e = std::getenv("NX_DRS_CAS");
        return e && e[0] == '1';
    }();
    const bool auto_cas_active = drs_auto_cas && drs_enabled() && low_3d_scale() < 0.99f;
    uint32_t out_w = uint32_t(bw * tw + 0.5f), out_h = uint32_t(bh * th + 0.5f);
    const bool upscaling = out_w > cw * 1.01f && out_h > ch * 1.01f;
    const bool prehud_ran = prehud_upscale_recent();
    const bool use_sgsr = sgsr_on() && g.sgsr != VK_NULL_HANDLE && upscaling;
    const bool use_fsr = !use_sgsr && fsr_on() && g.rcas != VK_NULL_HANDLE && upscaling;
    const bool use_fxaa = !use_sgsr && !use_fsr && fxaa_on() && g.fxaa != VK_NULL_HANDLE;
    const bool use_cas = !use_sgsr && !use_fsr && !use_fxaa &&
                         ((cas_on() && !prehud_ran) || (!cas_on() && auto_cas_active)) &&
                         g.cas != VK_NULL_HANDLE;
    const int cprof = color_profile();
    const float prehud_soften = prehud_ran ? 0.55f : 1.0f;
    p.off[2] = use_sgsr ? (sgsr_sharpness() * prehud_soften) : (std::exp2(-fsr_sharpness()) * prehud_soften);
    p.post[0] = cas_on() ? cas_strength() : (auto_cas_active ? 0.45f : 0.0f);
    fill_color_post(cprof, p.post);
    if (use_sgsr && !g.fsr_logged) {
        log("nvn/vk: SGSR v1 (FP16 present): %.0fx%.0f -> %ux%u (gain %.2f%s, color=%d)",
            cw, ch, out_w, out_h, p.off[2], prehud_ran ? ", pre-HUD active" : "", cprof);
        g.fsr_logged = true;
    } else if (sgsr_on() && !g.fsr_logged) {
        log("nvn/vk: SGSR v1 present 1:1 native (%.0fx%.0f -> %ux%u%s)",
            cw, ch, out_w, out_h, prehud_ran ? "; 3D upscaled pre-HUD" : "");
        g.fsr_logged = true;
    } else if (use_fsr && !g.fsr_logged) {
        log("nvn/vk: FSR 1 (FP16 mobile present): %.0fx%.0f -> %ux%u (sharpness %.2f stops%s, color=%d)",
            cw, ch, out_w, out_h, fsr_sharpness(), prehud_ran ? ", pre-HUD active" : "", cprof);
        g.fsr_logged = true;
    } else if (fsr_on() && g.rcas != VK_NULL_HANDLE && !g.fsr_logged) {
        log("nvn/vk: FSR 1 present 1:1 native (%.0fx%.0f -> %ux%u%s)",
            cw, ch, out_w, out_h, prehud_ran ? "; 3D upscaled pre-HUD" : "");
        g.fsr_logged = true;
    }
    if (!g.enhance_logged && (use_fxaa || use_cas || cprof > 0)) {
        log("nvn/vk: present enhance active (fxaa=%d, cas5=%d [%.2f], color=%d)",
            int(use_fxaa), int(use_cas), p.post[0], cprof);
        g.enhance_logged = true;
    }

    VkPipeline active_pipe = use_sgsr ? g.sgsr : (use_fsr ? g.rcas : (use_fxaa ? g.fxaa : (use_cas ? g.cas : g.pipeline)));

    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = g.render_pass, rb.framebuffer = g.framebuffers[index], rb.renderArea = {{0, 0}, g.extent};
    p_vkCmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport v{0, 0, float(g.extent.width), float(g.extent.height), 0, 1};
    VkRect2D sc{{0, 0}, g.extent};
    p_vkCmdSetViewport(cb, 0, 1, &v);
    p_vkCmdSetScissor(cb, 0, 1, &sc);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, active_pipe);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout, 0, 1, &set, 1, &dyn_off);
    p_vkCmdPushConstants(cb, g.layout, kPushStages, 0, sizeof p, &p);
    p_vkCmdDraw(cb, 3, 1, 0, 0);
    if (count && g.overlay) {  // the touch controls: a quad per control, blended over the picture (overlay.frag)
        p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.overlay);
        p_vkCmdDraw(cb, 4, uint32_t(count), 0, 0);
    }
    if (g_hud.mode != HudMode::Off && g_hud.has_texture && g.hud && g_hud.img.view && g_hud.content_w > 1 && g_hud.content_h > 1) {
        VkDescriptorSet hud_set = get_present_set(g_hud.img.view, ubo.buffer);
        if (hud_set) {
            const float ref_h = g_hud.size == HudSize::Small   ? 0.026f
                                : g_hud.size == HudSize::Large ? 0.044f
                                                               : 0.034f;
            const float px_per_tex = (ref_h * th) / 30.0f;
            float qw = (float(g_hud.content_w) * px_per_tex) / tw;
            float qh = (float(g_hud.content_h) * px_per_tex) / th;
            if (qw > 0.92f) {
                const float s = 0.92f / qw;
                qw *= s;
                qh *= s;
            }
            const float mx = 0.035f, my = 0.028f;
            float qx = mx, qy = my;
            if (g_hud.pos == HudPos::TC || g_hud.pos == HudPos::BC) qx = 0.5f - qw * 0.5f;
            else if (g_hud.pos == HudPos::TR || g_hud.pos == HudPos::BR) qx = 1.0f - mx - qw;
            if (g_hud.pos == HudPos::BL || g_hud.pos == HudPos::BC || g_hud.pos == HudPos::BR) qy = 1.0f - my - qh;

            Push hp = p;
            hp.box[0] = qx, hp.box[1] = qy, hp.box[2] = qw, hp.box[3] = qh;
            hp.crop[0] = 0.5f / float(kHudTexW);
            hp.crop[1] = 0.5f / float(kHudTexH);
            hp.crop[2] = float(g_hud.content_w - 1u) / float(kHudTexW);
            hp.crop[3] = float(g_hud.content_h - 1u) / float(kHudTexH);

            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.hud);
            p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout, 0, 1, &hud_set, 1, &dyn_off);
            p_vkCmdPushConstants(cb, g.layout, kPushStages, 0, sizeof hp, &hp);
            p_vkCmdDraw(cb, 4, 1, 0, 0);
        }
    }
    if (g_toast_showing && g_toast.has_texture && g.hud && g_toast.img.view && g_toast.content_w > 1 && g_toast.content_h > 1) {
        VkDescriptorSet toast_set = get_present_set(g_toast.img.view, ubo.buffer);
        if (toast_set) {
            const float target_h = g_toast.size == ToastSize::Small   ? 0.072f
                                 : g_toast.size == ToastSize::Large   ? 0.106f
                                                                      : 0.088f;
            const float px_per_tex = (target_h * th) / float(g_toast.content_h);
            float qw = (float(g_toast.content_w) * px_per_tex) / tw;
            float qh = target_h;
            if (qw > 0.48f) {
                const float s = 0.48f / qw;
                qw *= s;
                qh *= s;
            }
            const bool hud_on = (g_hud.mode != HudMode::Off);
            const float slide = toast_slide_factor();
            float qx = 0.5f - qw * 0.5f;
            float qy = 0.0f;
            if (g_toast.pos == ToastPos::TL) {
                qx = 0.032f;
                const float target_y = (hud_on && g_hud.pos == HudPos::TL) ? 0.095f : 0.028f;
                qy = -qh + (target_y + qh) * slide;
            } else if (g_toast.pos == ToastPos::TR) {
                qx = 1.0f - 0.032f - qw;
                const float target_y = (hud_on && g_hud.pos == HudPos::TR) ? 0.095f : 0.028f;
                qy = -qh + (target_y + qh) * slide;
            } else if (g_toast.pos == ToastPos::BC) {
                const float target_y = (hud_on && g_hud.pos == HudPos::BC) ? (1.0f - 0.095f - qh) : (1.0f - 0.030f - qh);
                qy = 1.0f - (1.0f - target_y) * slide;
            } else {
                const float target_y = (hud_on && g_hud.pos == HudPos::TC) ? 0.095f : 0.028f;
                qy = -qh + (target_y + qh) * slide;
            }

            Push tp = p;
            tp.box[0] = qx, tp.box[1] = qy, tp.box[2] = qw, tp.box[3] = qh;
            tp.crop[0] = 0.5f / float(kToastTexW);
            tp.crop[1] = 0.5f / float(kToastTexH);
            tp.crop[2] = float(g_toast.content_w - 1u) / float(kToastTexW);
            tp.crop[3] = float(g_toast.content_h - 1u) / float(kToastTexH);

            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.hud);
            p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout, 0, 1, &toast_set, 1, &dyn_off);
            p_vkCmdPushConstants(cb, g.layout, kPushStages, 0, sizeof tp, &tp);
            p_vkCmdDraw(cb, 4, 1, 0, 0);
        }
    }
    p_vkCmdEndRenderPass(cb);
    return true;
}

void request_screenshot(int delay_frames) {
    const uint64_t now = plat::monotonic_ns();
    const uint64_t prev = g_shot_last_req_ns.load(std::memory_order_relaxed);
    if (now < prev + 600'000'000ull) return;
    if (g_shot_saving.load(std::memory_order_acquire)) return;
    g_shot_last_req_ns.store(now, std::memory_order_relaxed);
    const int min_delay = g_cfg_shot_no_hud.load(std::memory_order_acquire) ? 1 : 0;
    g_shot_delay.store(std::max(min_delay, delay_frames), std::memory_order_release);
}

bool present_screenshot_record(VkCommandBuffer cb, GpuImage& src, const int32_t* crop) {
    int delay = g_shot_delay.load(std::memory_order_acquire);
    if (delay < 0) return false;
    if (delay > 0) {
        if (delay == 1 && g_cfg_shot_no_hud.load(std::memory_order_acquire)) {
            shot_no_hud_arm(true);
        }
        g_shot_delay.fetch_sub(1, std::memory_order_acq_rel);
        return false;
    }
    g_shot_delay.store(-1, std::memory_order_release);
    shot_no_hud_arm(false);

    GpuImage no_hud_src{};
    const bool have_no_hud = shot_no_hud_take(no_hud_src);
    const bool use_no_hud = have_no_hud && g_cfg_shot_no_hud.load(std::memory_order_acquire);
    GpuImage& cap_src = use_no_hud ? no_hud_src : src;

    if (g_shot.pending || !g.pipeline || !g.render_pass || !cap_src.view || cap_src.levels != 1 ||
        cap_src.layers != 1 || cap_src.view_type != VK_IMAGE_VIEW_TYPE_2D ||
        !(cap_src.aspect & VK_IMAGE_ASPECT_COLOR_BIT)) {
        return false;
    }

    const bool sideways = (g.transform == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ||
                           g.transform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);
    const float tw = float(sideways ? g.extent.height : g.extent.width);
    const float th = float(sideways ? g.extent.width : g.extent.height);
    if (tw < 16.0f || th < 16.0f) return false;

    float cx = 0.0f, cy = 0.0f, cw = float(cap_src.width), ch = float(cap_src.height);
    if ((!use_no_hud || (cap_src.width == src.width && cap_src.height == src.height)) &&
        crop && crop[2] > 0 && crop[3] > 0 && crop[0] >= 0 && crop[1] >= 0 &&
        crop[0] + crop[2] <= int32_t(cap_src.width) && crop[1] + crop[3] <= int32_t(cap_src.height)) {
        cx = float(crop[0]), cy = float(crop[1]), cw = float(crop[2]), ch = float(crop[3]);
    }
    float bw = 1.0f, bh = 1.0f;
    if (!g_cfg_stretch) {
        const float scale = std::min(tw / cw, th / ch);
        bw = cw * scale / tw;
        bh = ch * scale / th;
    }
    const uint32_t shot_w = std::max<uint32_t>(16u, uint32_t(std::lround(bw * tw)));
    const uint32_t shot_h = std::max<uint32_t>(16u, uint32_t(std::lround(bh * th)));
    const uint64_t bytes = uint64_t(shot_w) * uint64_t(shot_h) * 4ull;

    VkDevice d = vk_device();
    g_shot.destroy(d);
    g_shot.width = shot_w;
    g_shot.height = shot_h;
    g_shot.format = g.format;

    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = g.format;
    ci.extent = {shot_w, shot_h, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (p_vkCreateImage(d, &ci, nullptr, &g_shot.image) != VK_SUCCESS) { g_shot.destroy(d); return false; }

    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(d, g_shot.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (p_vkAllocateMemory(d, &ai, nullptr, &g_shot.img_mem) != VK_SUCCESS ||
        p_vkBindImageMemory(d, g_shot.image, g_shot.img_mem, 0) != VK_SUCCESS) {
        g_shot.destroy(d);
        return false;
    }

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = g_shot.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = g.format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (p_vkCreateImageView(d, &vi, nullptr, &g_shot.view) != VK_SUCCESS) { g_shot.destroy(d); return false; }

    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = g.render_pass;
    fi.attachmentCount = 1;
    fi.pAttachments = &g_shot.view;
    fi.width = shot_w;
    fi.height = shot_h;
    fi.layers = 1;
    if (p_vkCreateFramebuffer(d, &fi, nullptr, &g_shot.fb) != VK_SUCCESS) { g_shot.destroy(d); return false; }

    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = bytes;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (p_vkCreateBuffer(d, &bi, nullptr, &g_shot.buf) != VK_SUCCESS) { g_shot.destroy(d); return false; }
    VkMemoryRequirements breq{};
    p_vkGetBufferMemoryRequirements(d, g_shot.buf, &breq);
    VkMemoryAllocateInfo bai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bai.allocationSize = breq.size;
    bai.memoryTypeIndex = memory_type(breq.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (p_vkAllocateMemory(d, &bai, nullptr, &g_shot.buf_mem) != VK_SUCCESS ||
        p_vkBindBufferMemory(d, g_shot.buf, g_shot.buf_mem, 0) != VK_SUCCESS) {
        g_shot.destroy(d);
        return false;
    }

    transition(cb, cap_src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Upload ubo = upload_alloc(kOverlayBytes, 256);
    VkDescriptorSet set = get_present_set(cap_src.view, ubo.buffer, !use_no_hud);
    if (!set) { g_shot.destroy(d); return false; }
    uint32_t dyn_off = uint32_t(ubo.offset);

    Push p{};
    p.rot[0] = 1.0f; p.rot[1] = 0.0f; p.rot[2] = 0.0f; p.rot[3] = 1.0f;
    p.off[0] = 0.0f; p.off[1] = 0.0f;
    p.crop[0] = cx / float(cap_src.width);
    p.crop[1] = cy / float(cap_src.height);
    p.crop[2] = cw / float(cap_src.width);
    p.crop[3] = ch / float(cap_src.height);
    p.box[0] = 0.0f; p.box[1] = 0.0f; p.box[2] = 1.0f; p.box[3] = 1.0f;
    p.off[3] = float(shot_w) / float(shot_h);

    static const bool drs_auto_cas = [] {
        const char* e = std::getenv("NX_DRS_CAS");
        return e && e[0] == '1';
    }();
    const bool auto_cas_active = drs_auto_cas && drs_enabled() && low_3d_scale() < 0.99f;
    const bool upscaling = shot_w > cw * 1.01f && shot_h > ch * 1.01f;
    const bool prehud_ran = prehud_upscale_recent();
    const bool use_sgsr = sgsr_on() && g.sgsr != VK_NULL_HANDLE && upscaling;
    const bool use_fsr = !use_sgsr && fsr_on() && g.rcas != VK_NULL_HANDLE && upscaling;
    const bool use_fxaa = !use_sgsr && !use_fsr && fxaa_on() && g.fxaa != VK_NULL_HANDLE;
    const bool use_cas = !use_sgsr && !use_fsr && !use_fxaa &&
                         ((cas_on() && !prehud_ran) || (!cas_on() && auto_cas_active)) &&
                         g.cas != VK_NULL_HANDLE;
    const int cprof = color_profile();
    const float prehud_soften = prehud_ran ? 0.55f : 1.0f;
    p.off[2] = use_sgsr ? (sgsr_sharpness() * prehud_soften) : (std::exp2(-fsr_sharpness()) * prehud_soften);
    p.post[0] = cas_on() ? cas_strength() : (auto_cas_active ? 0.45f : 0.0f);
    fill_color_post(cprof, p.post);

    VkPipeline active_pipe = use_sgsr ? g.sgsr : (use_fsr ? g.rcas : (use_fxaa ? g.fxaa : (use_cas ? g.cas : g.pipeline)));
    const VkExtent2D shot_ext{shot_w, shot_h};
    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = g.render_pass;
    rb.framebuffer = g_shot.fb;
    rb.renderArea = {{0, 0}, shot_ext};
    p_vkCmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport v{0.0f, 0.0f, float(shot_w), float(shot_h), 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, shot_ext};
    p_vkCmdSetViewport(cb, 0, 1, &v);
    p_vkCmdSetScissor(cb, 0, 1, &sc);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, active_pipe);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout, 0, 1, &set, 1, &dyn_off);
    p_vkCmdPushConstants(cb, g.layout, kPushStages, 0, sizeof p, &p);
    p_vkCmdDraw(cb, 3, 1, 0, 0);

    // Touch overlay is intentionally skipped; optionally composite the live FPS HUD if NX_SCREENSHOT_FPS=1.
    if (g_cfg_shot_fps && g_hud.mode != HudMode::Off && g_hud.has_texture && g.hud && g_hud.img.view &&
        g_hud.content_w > 1 && g_hud.content_h > 1) {
        VkDescriptorSet hud_set = get_present_set(g_hud.img.view, ubo.buffer);
        if (hud_set) {
            const float ref_h = g_hud.size == HudSize::Small   ? 0.026f
                                : g_hud.size == HudSize::Large ? 0.044f
                                                               : 0.034f;
            const float px_per_tex = (ref_h * float(shot_h)) / 30.0f;
            float qw = (float(g_hud.content_w) * px_per_tex) / float(shot_w);
            float qh = (float(g_hud.content_h) * px_per_tex) / float(shot_h);
            if (qw > 0.92f) {
                const float s = 0.92f / qw;
                qw *= s;
                qh *= s;
            }
            const float mx = 0.035f, my = 0.028f;
            float qx = mx, qy = my;
            if (g_hud.pos == HudPos::TC || g_hud.pos == HudPos::BC) qx = 0.5f - qw * 0.5f;
            else if (g_hud.pos == HudPos::TR || g_hud.pos == HudPos::BR) qx = 1.0f - mx - qw;
            if (g_hud.pos == HudPos::BL || g_hud.pos == HudPos::BC || g_hud.pos == HudPos::BR) qy = 1.0f - my - qh;

            Push hp = p;
            hp.box[0] = qx, hp.box[1] = qy, hp.box[2] = qw, hp.box[3] = qh;
            hp.crop[0] = 0.5f / float(kHudTexW);
            hp.crop[1] = 0.5f / float(kHudTexH);
            hp.crop[2] = float(g_hud.content_w - 1u) / float(kHudTexW);
            hp.crop[3] = float(g_hud.content_h - 1u) / float(kHudTexH);

            p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.hud);
            p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout, 0, 1, &hud_set, 1, &dyn_off);
            p_vkCmdPushConstants(cb, g.layout, kPushStages, 0, sizeof hp, &hp);
            p_vkCmdDraw(cb, 4, 1, 0, 0);
        }
    }
    p_vkCmdEndRenderPass(cb);

    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = g_shot.image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                           0, nullptr, 0, nullptr, 1, &barrier);

    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {shot_w, shot_h, 1};
    p_vkCmdCopyImageToBuffer(cb, g_shot.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_shot.buf, 1, &copy);

    g_shot.pending = true;
    return true;
}

void present_screenshot_finish() {
    if (!g_shot.pending) return;
    VkDevice d = vk_device();
    const uint32_t w = g_shot.width;
    const uint32_t h = g_shot.height;
    const bool bgra = (g_shot.format == VK_FORMAT_B8G8R8A8_UNORM || g_shot.format == VK_FORMAT_B8G8R8A8_SRGB);
    const size_t bytes = size_t(w) * size_t(h) * 4u;
    std::vector<uint8_t> pixels;
    void* mapped = nullptr;
    if (p_vkMapMemory(d, g_shot.buf_mem, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS && mapped) {
        pixels.resize(bytes);
        std::memcpy(pixels.data(), mapped, bytes);
        p_vkUnmapMemory(d, g_shot.buf_mem);
        for (size_t i = 0; i + 3 < bytes; i += 4) {
            if (bgra) std::swap(pixels[i], pixels[i + 2]);
            pixels[i + 3] = 255u;
        }
    }
    g_shot.destroy(d);
    shot_no_hud_release();
    if (pixels.empty()) return;

#if defined(__ANDROID__)
    g_shot_saving.store(true, std::memory_order_release);
    std::thread([rgba = std::move(pixels), w, h] {
        plat::save_screenshot_png(rgba.data(), w, h);
        g_shot_saving.store(false, std::memory_order_release);
    }).detach();
#endif
}

// NX_PRESENT_TEST=<w>x<h>[:<90|180|270>] (headless, with NX_DUMP_FRAMES): the pass draws into an offscreen image
// of that size and transform, and that image is dumped in place of the window texture. It checks the rotation, the
// fit and the alpha without a phone (a Galaxy S23 held sideways: 1080x2340:90).
GpuImage* present_pass_test_target() {
    static GpuImage img;
    static bool tried = false;
    if (tried) return img.image ? &img : nullptr;
    tried = true;
    const char* e = std::getenv("NX_PRESENT_TEST");
    uint32_t w = 0, h = 0, deg = 0;
    if (!e || std::sscanf(e, "%ux%u:%u", &w, &h, &deg) < 2 || !w || !h) return nullptr;
    VkDevice d = vk_device();
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = VK_FORMAT_R8G8B8A8_UNORM, ci.extent = {w, h, 1};
    ci.mipLevels = 1, ci.arrayLayers = 1, ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (p_vkCreateImage(d, &ci, nullptr, &img.image) != VK_SUCCESS) return nullptr;
    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(d, img.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size, ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    p_vkAllocateMemory(d, &ai, nullptr, &img.memory);
    p_vkBindImageMemory(d, img.image, img.memory, 0);
    img.format = VK_FORMAT_R8G8B8A8_UNORM, img.width = w, img.height = h;
    VkSurfaceTransformFlagBitsKHR t = deg == 90    ? VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR
                                      : deg == 180 ? VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR
                                      : deg == 270 ? VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR
                                                   : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    if (!present_pass_targets(img.format, {img.image}, {w, h}, t)) {
        log("nvn/vk: present test: the pass is off (NX_PRESENT_PASS=1)");
        return nullptr;
    }
    log("nvn/vk: present test: %ux%u, turned %u degrees", w, h, deg);
    return &img;
}

}  // namespace nx::nvn
