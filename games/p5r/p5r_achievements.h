#pragma once

#include <cstdint>

namespace nx::p5r_ach {

// Installs trophy and Thieves Den award hooks (guarded by NX_ACHIEVEMENTS=0) and loads persisted progress.
void init(uint64_t main_base, uint64_t text_size);

// Periodically polls live in-memory bitfields and award progress counters to backfill existing saves silently.
void tick();

}  // namespace nx::p5r_ach
