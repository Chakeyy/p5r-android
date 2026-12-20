#pragma once

#include <string>

#include "nxgame.h"

namespace p5r {

// Extracts localized Thieves Den award metadata (awards_meta.json) and 53 downsampled 96x96 ARGB icons
// (icons_96.bin) directly from the player's own NSP/XCI CPK into out_dir. Zero copyrighted assets live in git/APK.
bool extract_achievements(const nxi::GameImage& game, const std::string& out_dir, const std::string& lang_code,
                          std::string& error);

}  // namespace p5r
