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

}  // namespace nx::plat
