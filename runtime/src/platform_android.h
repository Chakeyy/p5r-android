// Shared between the Android platform files (platform_android*.cpp).
#pragma once

#include <cstdint>
#include <vector>
#include <android/input.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>

namespace nx::plat {

ANativeWindow* android_window();                   // platform_android.cpp: the current window, or null
int32_t on_input(android_app*, AInputEvent* e);    // platform_android_input.cpp: the glue's input callback
void show_toast(const char* msg);                  // platform_android.cpp: short Android Toast on UI thread
void touch_haptic(uint32_t ms, int amp);           // platform_android.cpp: short tactile touch pulse on phone vibrator
void play_achievement_sfx(int kind);               // platform_android.cpp: 0=Trophy, 1=Platinum, 2=Thieves Den
bool render_achievement_toast(const char* badge, const char* title, const char* subtitle,
                              uint32_t accent_rgba, bool is_thieves_den, int emblem_kind,
                              const char* icon_path, uint32_t max_w, uint32_t max_h,
                              std::vector<uint32_t>& out_pixels, uint32_t& out_w, uint32_t& out_h);
// platform_android.cpp: the input device the player's buttons and sticks came from (rumble goes to its motors when it
// is an external controller that has some).
void note_controller(int32_t device_id);
void input_reload_live_settings();                 // platform_android_input.cpp: refresh NX_* live atomics
void clear_held_inputs();                          // platform_android_input.cpp: release sticks/buttons
void request_quick_menu();                         // platform_android.cpp: toggle QuickMenuOverlay on UI thread
void request_quick_menu_drag(float x_px);          // platform_android.cpp: update left-edge swipe position
void request_quick_menu_release(float x_px, float vx_px_s);  // platform_android.cpp: finish left-edge swipe
void set_touch_active_from_menu();                 // platform_android_input.cpp: clear g_gamepad on ON
void maybe_show_controller_toast();                // platform_android.cpp: one-time controller shortcut hint
bool save_screenshot_png(const uint8_t* rgba, uint32_t width, uint32_t height);  // platform_android.cpp: MediaStore PNG save

}  // namespace nx::plat
