// Drawn touch controls: the per-game button layout (touch_layout.cpp).
#pragma once

#include <cstddef>
#include <cstdint>

#include "platform.h"

namespace nx::plat {

// Labels drawn on the buttons: glyphs of kFont in nvn/nvn_present.cpp (read by tools/shaders/present/overlay.frag).
enum Glyph : uint32_t {
    kGlyphNone, kGlyphA, kGlyphB, kGlyphX, kGlyphY, kGlyphL, kGlyphR, kGlyphZ, kGlyphPlus, kGlyphMinus,
    kGlyphUp, kGlyphDown, kGlyphLeft, kGlyphRight, kGlyph3, kGlyphDigit0,  // ..kGlyphDigit0 + 9
};
constexpr uint32_t touch_label(Glyph first, Glyph second = kGlyphNone) { return first | uint32_t(second) << 5; }

// Procedural SDF shape kinds rendered by tools/shaders/present/overlay.frag (bits 10..13 of OverlayShape::label).
enum OverlayKind : uint32_t {
    kOverlayCircle = 0,
    kOverlayBumper = 1,
    kOverlayTriggerL = 2,
    kOverlayTriggerR = 3,
    kOverlayDpadCross = 4,
    kOverlayOctagon = 5,
    kOverlayUtilityPill = 6,
    kOverlayStickWell = 7,
    kOverlayStickCap = 8,
    kOverlayCamera = 9,
};
constexpr uint32_t touch_shape_payload(uint32_t label, OverlayKind kind, bool pressed = false) {
    return (label & 0x3FFu) | (uint32_t(kind) << 10) | (pressed ? (1u << 14) : 0u);
}

struct TouchButton {
    float x, y, r;  // centre across the landscape screen (0..1), radius as a fraction of its height
    uint64_t button;
    uint32_t label = 0;  // touch_label()
    OverlayKind kind = kOverlayCircle;
};
// The game's layout (count 0: the game handles touch its own way).
const TouchButton* touch_buttons(size_t& count);
// Launcher settings (config.txt NX_TOUCH_*): drawn and accepted at all, stick on the right half, brightness scale.
bool touch_enabled();
bool touch_hidden();
bool touch_mirrored();
bool touch_stick_visible();
bool touch_rstick_visible();
float touch_opacity_scale();
void touch_reload_live_settings();
// The button under (x, y) (0..1 across the screen; aspect = width / height), or 0.
uint64_t touch_hit(float x, float y, float aspect);
// Smooth D-pad slide query while a finger is already steering the D-pad (extended capture radius).
uint64_t touch_hit_dpad_slide(float x, float y, float aspect);
// The other half of the screen (not the stick's), where no button is, drags the right stick (P5R: the camera).
bool touch_right_stick();
constexpr float kStickRing = 0.125f;  // the stick ring's radius at rest, a fraction of the screen height
// Where the stick's ring is drawn at rest (x, y across the screen, r a fraction of its height). The left stick takes
// the touches of that half of the screen that miss the buttons.
void touch_stick_rest(float& x, float& y, float& r);
void touch_rstick_rest(float& x, float& y, float& r);
bool touch_shot_hidden();
void touch_shot_rest(float& x, float& y, float& r);
bool touch_stick_side(float x);  // x (0..1 across the screen) is on the stick's half
// What the left stick pushed nearly all the way also holds (Wonder: Y, dash), or 0.
uint64_t touch_stick_full_button();

}  // namespace nx::plat
