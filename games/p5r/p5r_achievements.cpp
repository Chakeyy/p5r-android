#include "p5r_achievements.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <sys/stat.h>

#include <nx/runtime.h>

#include "nvn/nvn_vk.h"
#include "platform.h"
#if defined(__ANDROID__)
#include "platform_android.h"
#endif

namespace nx::p5r_ach {

namespace {

constexpr int kTrophyCount = 53;
constexpr int kAwardCount = 53;
constexpr int kUnusedAwardId = 33;
constexpr uint64_t kValidTrophyMask = 0x001FFFFFFFFFFFFFull;  // bits 0..52
constexpr uint32_t kValidAwardWord1Mask = 0x001FFFFFu;        // bits 32..52 (21 bits)
constexpr uint32_t kMaxProgressVal = 100000000u;

enum Tier : uint8_t { kBronze = 0, kSilver = 1, kGold = 2, kPlatinum = 3 };

struct TrophyDef {
    const char* title;
    Tier tier;
};

// Clean, original factual milestone labels (0..52) for in-game popup toasts.
// Users may optionally override titles/descriptions via <data>/achievements/trophies_override.json.
constexpr TrophyDef kTrophies[kTrophyCount] = {
    {"All Milestones Earned", kPlatinum},       // 0
    {"First Palace Cleared", kBronze},          // 1
    {"Second Palace Cleared", kBronze},         // 2
    {"Third Palace Cleared", kBronze},          // 3
    {"Fourth Palace Cleared", kBronze},         // 4
    {"Fifth Palace Cleared", kBronze},          // 5
    {"Sixth Palace Cleared", kBronze},          // 6
    {"Seventh Palace Cleared", kBronze},        // 7
    {"Mementos Depths Cleared", kBronze},       // 8
    {"Every Palace Conquered", kBronze},        // 9
    {"Journey Completed", kGold},               // 10
    {"First Persona Awakened", kBronze},        // 11
    {"Team Formed", kBronze},                   // 12
    {"First Request Complete", kBronze},        // 13
    {"Top Exam Score", kSilver},                // 14
    {"All Social Stats Maxed", kSilver},        // 15
    {"Hangout Spot Visited", kBronze},          // 16
    {"Special Bond Started", kSilver},          // 17
    {"First Bond Maxed", kSilver},              // 18
    {"Ally Persona Evolved", kBronze},          // 19
    {"Persona Negotiated", kBronze},            // 20
    {"First Baton Pass", kBronze},              // 21
    {"Disaster Chain Victory", kBronze},        // 22
    {"Grappling Hook Used", kBronze},           // 23
    {"Technical Hit Scored", kBronze},          // 24
    {"Ruler Accessory Claimed", kSilver},       // 25
    {"Treasure Demon Caught", kBronze},         // 26
    {"Showtime Executed", kBronze},             // 27
    {"Flowers Traded", kBronze},                // 28
    {"Stamps Redeemed", kBronze},               // 29
    {"Mementos Cognition Maxed", kSilver},      // 30
    {"Mementos Anomaly Found", kBronze},        // 31
    {"Reaper Defeated", kSilver},               // 32
    {"First Fusion Executed", kBronze},         // 33
    {"Group Fusion Performed", kBronze},        // 34
    {"Lockdown Incense Used", kBronze},         // 35
    {"Gallows Ritual Used", kBronze},           // 36
    {"Fusion Alarm Ritual", kBronze},           // 37
    {"Electric Chair Ritual", kBronze},         // 38
    {"Cafe Cleaned Up", kBronze},               // 39
    {"Part-Time Shift Worked", kBronze},        // 40
    {"Batting Cage Hit", kBronze},              // 41
    {"Bathhouse Heat Endured", kBronze},        // 42
    {"Lottery Prize Won", kBronze},             // 43
    {"Crane Game Prize Won", kBronze},          // 44
    {"Old Clothes Sold", kBronze},              // 45
    {"Darts Game Played", kBronze},             // 46
    {"Billiards Game Played", kBronze},         // 47
    {"Jazz Club Visited", kBronze},             // 48
    {"Temple Meditation Done", kBronze},        // 49
    {"Firearm Customized", kBronze},            // 50
    {"First Fish Caught", kBronze},             // 51
    {"Special Cafe Menu", kBronze},             // 52
};

uint32_t tier_color(Tier t) {
    switch (t) {
        case kPlatinum: return 0x7CE8FFFFu;
        case kGold:     return 0xFFE600FFu;
        case kSilver:   return 0xD8E2ECFFu;
        default:        return 0xE4824BFFu;
    }
}

const char* tier_label(Tier t) {
    switch (t) {
        case kPlatinum: return "PLATINUM";
        case kGold:     return "GOLD";
        case kSilver:   return "SILVER";
        default:        return "BRONZE";
    }
}

struct AwardMeta {
    std::string name;
    int pmed = 0;
};

struct State {
    bool enabled = false;
    bool initialized = false;
    uint64_t main_base = 0;
    uint64_t trophy_mask_addr = 0;
    uint64_t award_bits_addr = 0;
    uint64_t award_progress_addr = 0;
    uint64_t award_name_table_ptr = 0;

    uint64_t trophy_ts[kTrophyCount] = {};
    uint64_t award_ts[kAwardCount] = {};
    uint32_t award_prog[kAwardCount] = {};

    std::map<int, std::string> trophy_override_titles;
    std::map<int, AwardMeta> award_meta;
};

std::mutex g_mtx;
State g_st;
std::atomic<bool> g_enabled{false};
std::atomic<bool> g_sync_requested{false};
uint64_t g_award_set_bit_orig = 0;
uint64_t g_load_slot_orig = 0;
uint64_t g_load_sys_orig = 0;
uint64_t g_last_logged_slot_mask = 0xFFFFFFFFFFFFFFFFull;
int g_tick_div = 0;

std::string ach_dir() { return plat::data_root() + "/achievements"; }
std::string progress_path() { return ach_dir() + "/progress.json"; }

void ensure_dir(const std::string& p) {
#if !defined(_WIN32)
    mkdir(p.c_str(), 0755);
#endif
}

std::string read_whole_file(const std::string& path) {
    FILE* f = plat::fopen_utf8(path, "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    if (sz <= 0 || sz > 2 * 1024 * 1024) {
        std::fclose(f);
        return {};
    }
    std::fseek(f, 0, SEEK_SET);
    std::string buf(size_t(sz), '\0');
    const size_t n = std::fread(buf.data(), 1, size_t(sz), f);
    std::fclose(f);
    buf.resize(n);
    return buf;
}

void skip_ws(const std::string& s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) i++;
}

bool parse_json_int(const std::string& s, size_t& i, uint64_t& out) {
    skip_ws(s, i);
    if (i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    uint64_t v = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
        v = v * 10 + uint64_t(s[i] - '0');
        i++;
    }
    out = v;
    return true;
}

bool parse_json_string(const std::string& s, size_t& i, std::string& out) {
    skip_ws(s, i);
    if (i >= s.size() || s[i] != '"') return false;
    i++;
    out.clear();
    while (i < s.size() && s[i] != '"') {
        if (s[i] == '\\' && i + 1 < s.size()) {
            i++;
            char esc = s[i];
            if (esc == 'n') out.push_back(' ');
            else if (esc == 't') out.push_back(' ');
            else if (esc == 'r') {}
            else out.push_back(esc);
        } else {
            out.push_back(s[i]);
        }
        i++;
    }
    if (i < s.size() && s[i] == '"') i++;
    return true;
}

void save_progress_locked() {
    const std::string dir = ach_dir();
    ensure_dir(dir);
    const std::string nm_path = dir + "/.nomedia";
    struct stat nm_st{};
    if (stat(nm_path.c_str(), &nm_st) != 0) {
        if (FILE* nm = plat::fopen_utf8(nm_path, "wb")) std::fclose(nm);
    }
    std::string body = "{\n  \"version\": 1,\n  \"trophies\": {\n";
    bool first = true;
    for (int id = 0; id < kTrophyCount; id++) {
        if (!g_st.trophy_ts[id]) continue;
        if (!first) body += ",\n";
        first = false;
        body += "    \"" + std::to_string(id) + "\": " + std::to_string(g_st.trophy_ts[id]);
    }
    body += "\n  },\n  \"awards\": {\n";
    first = true;
    for (int id = 0; id < kAwardCount; id++) {
        if (id == kUnusedAwardId) continue;
        if (!g_st.award_ts[id] && !g_st.award_prog[id]) continue;
        if (!first) body += ",\n";
        first = false;
        body += "    \"" + std::to_string(id) + "\": {\"ts\": " + std::to_string(g_st.award_ts[id]) +
                ", \"progress\": " + std::to_string(g_st.award_prog[id]) + "}";
    }
    body += "\n  }\n}\n";

    const std::string dst = progress_path();
    const std::string tmp = dst + ".tmp";
    FILE* f = plat::fopen_utf8(tmp, "wb");
    if (!f) return;
    const bool ok = std::fwrite(body.data(), 1, body.size(), f) == body.size();
    std::fclose(f);
    if (ok) std::rename(tmp.c_str(), dst.c_str());
    else std::remove(tmp.c_str());
}

void load_progress_locked() {
    const std::string s = read_whole_file(progress_path());
    if (s.empty()) return;

    // Parse "trophies": { "id": ts, ... }
    if (size_t pos = s.find("\"trophies\""); pos != std::string::npos) {
        size_t ob = s.find('{', pos);
        if (ob != std::string::npos) {
            size_t i = ob + 1;
            while (i < s.size()) {
                skip_ws(s, i);
                if (i >= s.size() || s[i] == '}') break;
                if (s[i] == ',') { i++; continue; }
                std::string k;
                if (!parse_json_string(s, i, k)) break;
                skip_ws(s, i);
                if (i < s.size() && s[i] == ':') i++;
                uint64_t ts = 0;
                if (!parse_json_int(s, i, ts)) break;
                int id = std::atoi(k.c_str());
                if (id >= 0 && id < kTrophyCount) g_st.trophy_ts[id] = std::max(g_st.trophy_ts[id], ts);
            }
        }
    }

    // Parse "awards": { "id": { "ts": ..., "progress": ... }, ... }
    if (size_t pos = s.find("\"awards\""); pos != std::string::npos) {
        size_t ob = s.find('{', pos);
        if (ob != std::string::npos) {
            size_t i = ob + 1;
            while (i < s.size()) {
                skip_ws(s, i);
                if (i >= s.size() || s[i] == '}') break;
                if (s[i] == ',') { i++; continue; }
                std::string k;
                if (!parse_json_string(s, i, k)) break;
                skip_ws(s, i);
                if (i < s.size() && s[i] == ':') i++;
                skip_ws(s, i);
                if (i >= s.size() || s[i] != '{') break;
                size_t end_obj = s.find('}', i);
                if (end_obj == std::string::npos) break;
                const std::string sub = s.substr(i, end_obj - i + 1);
                int id = std::atoi(k.c_str());
                if (id >= 0 && id < kAwardCount && id != kUnusedAwardId) {
                    if (size_t tp = sub.find("\"ts\""); tp != std::string::npos) {
                        size_t c = sub.find(':', tp);
                        if (c != std::string::npos) {
                            size_t ti = c + 1;
                            uint64_t ts = 0;
                            if (parse_json_int(sub, ti, ts)) g_st.award_ts[id] = std::max(g_st.award_ts[id], ts);
                        }
                    }
                    if (size_t pp = sub.find("\"progress\""); pp != std::string::npos) {
                        size_t c = sub.find(':', pp);
                        if (c != std::string::npos) {
                            size_t pi = c + 1;
                            uint64_t pv = 0;
                            if (parse_json_int(sub, pi, pv) && pv <= kMaxProgressVal)
                                g_st.award_prog[id] = std::max(g_st.award_prog[id], uint32_t(pv));
                        }
                    }
                }
                i = end_obj + 1;
            }
        }
    }
}

void load_meta_locked() {
    // Optional awards_meta.json extracted from user's NSP
    const std::string am = read_whole_file(ach_dir() + "/awards_meta.json");
    if (!am.empty()) {
        size_t pos = 0;
        while ((pos = am.find('{', pos)) != std::string::npos) {
            size_t end = am.find('}', pos);
            if (end == std::string::npos) break;
            const std::string obj = am.substr(pos, end - pos + 1);
            pos = end + 1;
            size_t idp = obj.find("\"id\"");
            if (idp == std::string::npos) continue;
            size_t c = obj.find(':', idp);
            if (c == std::string::npos) continue;
            size_t ii = c + 1;
            uint64_t id = 0;
            if (!parse_json_int(obj, ii, id) || id >= kAwardCount) continue;
            AwardMeta meta;
            if (size_t np = obj.find("\"name\""); np != std::string::npos) {
                size_t nc = obj.find(':', np);
                if (nc != std::string::npos) {
                    size_t ni = nc + 1;
                    parse_json_string(obj, ni, meta.name);
                }
            }
            if (size_t pp = obj.find("\"pmed\""); pp != std::string::npos) {
                size_t pc = obj.find(':', pp);
                if (pc != std::string::npos) {
                    size_t pi = pc + 1;
                    uint64_t pm = 0;
                    if (parse_json_int(obj, pi, pm)) meta.pmed = int(pm);
                }
            }
            if (!meta.name.empty() || meta.pmed > 0) g_st.award_meta[int(id)] = std::move(meta);
        }
    }

    // Optional user trophies_override.json
    const std::string to = read_whole_file(ach_dir() + "/trophies_override.json");
    if (!to.empty()) {
        size_t pos = 0;
        while ((pos = to.find('{', pos)) != std::string::npos) {
            size_t end = to.find('}', pos);
            if (end == std::string::npos) break;
            const std::string obj = to.substr(pos, end - pos + 1);
            pos = end + 1;
            size_t idp = obj.find("\"id\"");
            if (idp == std::string::npos) continue;
            size_t c = obj.find(':', idp);
            if (c == std::string::npos) continue;
            size_t ii = c + 1;
            uint64_t id = 0;
            if (!parse_json_int(obj, ii, id) || id >= kTrophyCount) continue;
            if (size_t tp = obj.find("\"title\""); tp != std::string::npos) {
                size_t tc = obj.find(':', tp);
                if (tc != std::string::npos) {
                    size_t ti = tc + 1;
                    std::string title;
                    if (parse_json_string(obj, ti, title) && !title.empty())
                        g_st.trophy_override_titles[int(id)] = std::move(title);
                }
            }
        }
    }
}

std::string decode_p5_name(const uint8_t* raw, size_t max_len) {
    std::string out;
    for (size_t i = 0; i < max_len && raw[i] != 0; i++) {
        const uint8_t b = raw[i];
        if (b >= 0x20 && b < 0x7F) {
            out.push_back(char(b));
        } else if (b == 0x80 && i + 1 < max_len && raw[i + 1] != 0) {
            const uint8_t x = raw[++i];
            if (x >= 0x80 && x <= 0xDE) out.push_back(char(x - 0x60));
        } else if (b == 0x82 && i + 1 < max_len) {
            i++;
            out.push_back(' ');
        } else if (b == 0x84 && i + 1 < max_len) {
            const uint8_t x = raw[++i];
            if (x >= 0x95 && x <= 0x9B) out.push_back('a');
            else if (x >= 0x9C && x <= 0xA0) out.push_back('e');
            else if (x >= 0xA1 && x <= 0xA4) out.push_back('i');
            else if (x == 0xA6) out.push_back('n');
            else if (x >= 0xA7 && x <= 0xAC) out.push_back('o');
            else if (x >= 0xAD && x <= 0xB0) out.push_back('u');
        } else if (b >= 0x80 && i + 1 < max_len) {
            i++;
        }
    }
    return out;
}

std::string lookup_award_name_locked(int id) {
    auto it = g_st.award_meta.find(id);
    if (it != g_st.award_meta.end() && !it->second.name.empty()) return it->second.name;
    // Live RAM fallback from mypAwardNameTable.mtd pointer when available
    if (g_st.award_name_table_ptr && id >= 0 && id < kAwardCount) {
        const uint64_t hdr = ld<uint64_t>(g_st.award_name_table_ptr);
        if (hdr > 0x10000000ull) {
            const uint32_t tbl_off = ld<uint32_t>(hdr + 16);
            if (tbl_off > 0 && tbl_off < 0x10000u) {
                const uint32_t cnt = ld<uint32_t>(hdr + tbl_off + 8);
                if (uint32_t(id) < cnt && cnt <= 256u) {
                    uint8_t buf[64] = {};
                    const uint64_t entry = hdr + tbl_off + 16 + uint64_t(id) * 64;
                    for (size_t i = 0; i < 64; i++) buf[i] = ld<uint8_t>(entry + i);
                    std::string decoded = decode_p5_name(buf, 64);
                    if (!decoded.empty()) return decoded;
                }
            }
        }
    }
    return "Award #" + std::to_string(id + 1);
}

int lookup_award_pmed_locked(int id) {
    auto it = g_st.award_meta.find(id);
    return (it != g_st.award_meta.end()) ? it->second.pmed : 0;
}

std::string lookup_trophy_title_locked(int id) {
    auto it = g_st.trophy_override_titles.find(id);
    if (it != g_st.trophy_override_titles.end() && !it->second.empty()) return it->second;
    if (id >= 0 && id < kTrophyCount) return kTrophies[id].title;
    return "Trophy #" + std::to_string(id);
}

int trophy_emblem(int id) {
    static constexpr int kEmblems[kTrophyCount] = {
        0, // 0 Crown
        1, 1, 1, 1, 1, 1, 1, // 1..7 Palace
        1, 0, 0, // 8..10
        2, 2, 4, 4, 0, // 11..15
        4, 4, 0, 2, 2, // 16..20
        4, 4, 1, 4, 1, // 21..25
        2, 2, 4, 4, 0, // 26..30
        1, 0, 3, 3, 3, // 31..35
        3, 3, 3, 4, 4, // 36..40
        4, 4, 4, 4, 4, // 41..45
        4, 4, 4, 4, 4, // 46..50
        4, 4 // 51..52
    };
    return (id >= 0 && id < kTrophyCount) ? kEmblems[id] : 4;
}

void unlock_haptic() {
#if defined(__ANDROID__)
    const char* toast_env = std::getenv("NX_ACHIEVEMENT_TOAST");
    if (toast_env && toast_env[0] == '0') return;
    const char* th = std::getenv("NX_TOUCH_HAPTICS");
    const char* vib = std::getenv("NX_VIBRATION");
    const bool th_on = th && (th[0] == '1' || th[0] == '2');
    const bool vib_on = vib && std::atoi(vib) > 0;
    if (th_on || vib_on) plat::touch_haptic(35, 165);
#endif
}

void unlock_sfx(int kind) {
#if defined(__ANDROID__)
    const char* toast_env = std::getenv("NX_ACHIEVEMENT_TOAST");
    if (toast_env && toast_env[0] == '0') return;
    const char* sfx_env = std::getenv("NX_ACH_TOAST_SFX");
    if (sfx_env && sfx_env[0] == '0') return;
    plat::play_achievement_sfx(kind);
#else
    (void)kind;
#endif
}

bool check_platinum_locked(uint64_t ts, bool notify) {
    if (g_st.trophy_ts[0]) return false;
    for (int id = 1; id < kTrophyCount; id++) {
        if (!g_st.trophy_ts[id]) return false;
    }
    g_st.trophy_ts[0] = ts;
    if (notify) {
        const std::string title = lookup_trophy_title_locked(0);
        nvn::push_achievement_toast("PLATINUM TROPHY", title.c_str(), "ALL TROPHIES EARNED",
                                    tier_color(kPlatinum), false, 0, nullptr);
        unlock_haptic();
        unlock_sfx(1);
    }
    return true;
}

void trophy_unlock_hook(CPU& c) {
    const int id = int(c.x[0]);
    if (id < 1 || id >= kTrophyCount) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.enabled || g_st.trophy_ts[id]) return;
    const uint64_t now = uint64_t(std::time(nullptr));
    g_st.trophy_ts[id] = now > 1 ? now : 2;
    const std::string title = lookup_trophy_title_locked(id);
    const Tier tier = kTrophies[id].tier;
    const std::string badge = std::string(tier_label(tier)) + " TROPHY";
    nvn::push_achievement_toast(badge.c_str(), title.c_str(), tier_label(tier),
                                tier_color(tier), false, trophy_emblem(id), nullptr);
    unlock_haptic();
    unlock_sfx(0);
    check_platinum_locked(g_st.trophy_ts[id], true);
    save_progress_locked();
    log("p5r ach: unlocked trophy #%d (%s)", id, title.c_str());
}

void award_set_bit_hook(CPU& c) {
    const int id = int(c.x[0]);
    const int val = int(c.x[1]);
    if (g_award_set_bit_orig) call(c, g_award_set_bit_orig);
    if (val == 0 || id < 0 || id >= kAwardCount || id == kUnusedAwardId) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.enabled || g_st.award_ts[id]) return;
    const uint64_t now = uint64_t(std::time(nullptr));
    g_st.award_ts[id] = now > 1 ? now : 2;
    const std::string name = lookup_award_name_locked(id);
    const int pmed = lookup_award_pmed_locked(id);
    const std::string sub = pmed > 0 ? ("+" + std::to_string(pmed) + " P-MEDALS") : "THIEVES DEN";
    char icon_name[32];
    std::snprintf(icon_name, sizeof icon_name, "/icons/award_%02d.png", id);
    const std::string icon_path = ach_dir() + icon_name;
    nvn::push_achievement_toast("THIEVES DEN AWARD", name.c_str(), sub.c_str(),
                                0xE40012FFu, true, 4, icon_path.c_str());
    unlock_haptic();
    unlock_sfx(2);
    save_progress_locked();
    log("p5r ach: unlocked award #%d (%s, +%d P)", id, name.c_str(), pmed);
}

void load_slot_hook(CPU& c) {
    if (g_load_slot_orig) call(c, g_load_slot_orig);
    g_sync_requested.store(true, std::memory_order_release);
    if (g_st.trophy_mask_addr) {
        const uint64_t mask = ld<uint64_t>(g_st.trophy_mask_addr);
        if (mask != g_last_logged_slot_mask) {
            g_last_logged_slot_mask = mask;
            log("p5r ach: DATA.DAT loaded (mask=0x%llx)", (unsigned long long)mask);
        }
    }
}

void load_sys_hook(CPU& c) {
    if (g_load_sys_orig) call(c, g_load_sys_orig);
    g_sync_requested.store(true, std::memory_order_release);
}

// Decode AArch64 ADRP target page
uint64_t decode_adrp(uint64_t pc, uint32_t insn) {
    const int64_t immlo = (insn >> 29) & 3;
    const int64_t immhi = int64_t(int32_t(insn << 8)) >> 13;
    return (pc & ~0xFFFull) + (((immhi << 2) | immlo) << 12);
}

// Decode AArch64 B / BL target address
uint64_t decode_branch(uint64_t pc, uint32_t insn) {
    int32_t imm26 = int32_t(insn & 0x03FFFFFFu);
    if (imm26 & (1 << 25)) imm26 -= (1 << 26);
    return pc + int64_t(imm26) * 4;
}

}  // namespace

void init(uint64_t main_base, uint64_t text_size) {
    if (const char* e = std::getenv("NX_ACHIEVEMENTS"); e && e[0] == '0') {
        log("p5r ach: disabled via NX_ACHIEVEMENTS=0");
        return;
    }
    if (!main_base || !text_size) return;

    std::lock_guard<std::mutex> lk(g_mtx);
    if (g_st.initialized) return;
    g_st.initialized = true;
    g_st.main_base = main_base;

    uint64_t trophy_stub = 0;
    uint64_t award_set_bit = 0;

    // 1. Fast verified US 1.0.0 offsets (BID 708BCACA873EA32B)
    const uint64_t us_trophy_stub = main_base + 0x1071280ull;
    const uint64_t us_trophy_b = main_base + 0x0cb5a08ull;
    const uint64_t us_award_fn = main_base + 0x0898c50ull;
    if (us_trophy_stub - main_base < text_size &&
        ld<uint32_t>(us_trophy_stub) == 0xd65f03c0u &&
        (ld<uint32_t>(us_trophy_b) >> 26) == 0x05u &&
        decode_branch(us_trophy_b, ld<uint32_t>(us_trophy_b)) == us_trophy_stub &&
        ld<uint32_t>(us_award_fn) == 0x53053c09u) {
        trophy_stub = us_trophy_stub;
        g_st.trophy_mask_addr = main_base + 0x2286520ull;
        award_set_bit = us_award_fn;
        g_st.award_bits_addr = main_base + 0x22a2c60ull;
        g_st.award_progress_addr = main_base + 0x22a06e0ull;
        g_st.award_name_table_ptr = main_base + 0x22c9738ull;
        log("p5r ach: matched US 1.0.0 addresses");
    } else {
        // 2. Multi-region AArch64 instruction signature scan fallback (EU/JP/Asia)
        for (uint64_t off = 0; off + 64 < text_size; off += 4) {
            const uint64_t pc = main_base + off;
            const uint32_t w = ld<uint32_t>(pc);
            // TrophyUnlockCpp signature: subs w0, w19, #0x64 (0x71019260)
            if (!trophy_stub && w == 0x71019260u) {
                bool has_orr = false, has_str = false;
                uint64_t b_target = 0;
                for (int k = 1; k <= 18; k++) {
                    const uint64_t kp = pc + uint64_t(k) * 4;
                    const uint32_t ni = ld<uint32_t>(kp);
                    if (ni == 0xaa090149u) has_orr = true;
                    else if (ni == 0xf9004109u) has_str = true;
                    else if (has_orr && has_str && (ni >> 26) == 0x05u) {
                        const uint64_t dst = decode_branch(kp, ni);
                        if (dst > main_base && dst - main_base < text_size && ld<uint32_t>(dst) == 0xd65f03c0u) {
                            b_target = dst;
                        }
                        break;
                    }
                }
                if (b_target) {
                    trophy_stub = b_target;
                    const uint32_t bl_prev = ld<uint32_t>(pc - 8);
                    if ((bl_prev >> 26) == 0x25u) {
                        const uint64_t getter = decode_branch(pc - 8, bl_prev);
                        if (getter > main_base && getter - main_base + 12 < text_size) {
                            const uint32_t g0 = ld<uint32_t>(getter);
                            const uint32_t g1 = ld<uint32_t>(getter + 4);
                            if ((g0 & 0x9f000000u) == 0x90000000u && (g1 & 0xffc00000u) == 0x91000000u) {
                                const uint32_t add_imm = (g1 >> 10) & 0xfffu;
                                g_st.trophy_mask_addr = decode_adrp(getter, g0) + add_imm + 0x80u;
                            }
                        }
                    }
                }
            }
            // AwardSetBit signature: ubfx w9, w0, #5, #11; adrp x10; add x10; mov w8, #1; ...; lsl w8, w8, w0
            if (!award_set_bit && w == 0x53053c09u) {
                const uint32_t i1 = ld<uint32_t>(pc + 4);
                const uint32_t i2 = ld<uint32_t>(pc + 8);
                const uint32_t i3 = ld<uint32_t>(pc + 12);
                const uint32_t i5 = ld<uint32_t>(pc + 20);
                if ((i1 & 0x9f000000u) == 0x90000000u && (i2 & 0xffc00000u) == 0x91000000u &&
                    i3 == 0x52800028u && i5 == 0x1ac02108u) {
                    const uint32_t i7 = ld<uint32_t>(pc + 28);
                    const uint64_t base = decode_adrp(pc + 4, i1) + ((i2 >> 10) & 0xfffu);
                    // ldr w10, [x9, #imm12*4]
                    if ((i7 & 0xffc00000u) == 0xb9400000u) {
                        const uint32_t disp = ((i7 >> 10) & 0xfffu) * 4u;
                        award_set_bit = pc;
                        g_st.award_bits_addr = base + disp;
                        g_st.award_progress_addr = base + 1044u;
                    }
                }
            }
            if (trophy_stub && award_set_bit) break;
        }
        log("p5r ach: pattern scan trophy_stub=%llx mask=%llx award_fn=%llx bits=%llx",
            (unsigned long long)(trophy_stub ? trophy_stub - main_base : 0),
            (unsigned long long)(g_st.trophy_mask_addr ? g_st.trophy_mask_addr - main_base : 0),
            (unsigned long long)(award_set_bit ? award_set_bit - main_base : 0),
            (unsigned long long)(g_st.award_bits_addr ? g_st.award_bits_addr - main_base : 0));
    }

    load_progress_locked();
    load_meta_locked();

    bool hooked_any = false;
    if (trophy_stub) {
        if (hook_function(trophy_stub, trophy_unlock_hook)) {
            hooked_any = true;
            log("p5r ach: hooked trophy unlock at main+%llx", (unsigned long long)(trophy_stub - main_base));
        }
    }
    if (award_set_bit) {
        g_award_set_bit_orig = hook_function(award_set_bit, award_set_bit_hook);
        if (g_award_set_bit_orig) {
            hooked_any = true;
            log("p5r ach: hooked award unlock at main+%llx", (unsigned long long)(award_set_bit - main_base));
        }
    }
    // Optional US 1.0.0 save-load hooks so retroactive sync runs immediately on DATA.DAT / SYSTEM.DAT load.
    const uint64_t us_load_slot = main_base + 0x008892e0ull;
    if (us_load_slot - main_base < text_size && ld<uint32_t>(us_load_slot) == 0xd10403ffu) {
        g_load_slot_orig = hook_function(us_load_slot, load_slot_hook);
        if (g_load_slot_orig) log("p5r ach: hooked DATA.DAT load at main+8892e0");
    }
    const uint64_t us_load_sys = main_base + 0x00899670ull;
    if (us_load_sys - main_base < text_size && ld<uint32_t>(us_load_sys) == 0xa9bc7bfdu) {
        g_load_sys_orig = hook_function(us_load_sys, load_sys_hook);
        if (g_load_sys_orig) log("p5r ach: hooked SYSTEM.DAT load at main+899670");
    }

    g_st.enabled = hooked_any || g_st.trophy_mask_addr || g_st.award_bits_addr;
    g_enabled.store(g_st.enabled, std::memory_order_release);
}

void tick() {
    if (!g_enabled.load(std::memory_order_acquire)) return;
    const bool forced = g_sync_requested.exchange(false, std::memory_order_acq_rel);
    if (!forced && ++g_tick_div < 30) return;
    g_tick_div = 0;

    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.enabled) return;

    bool dirty = false;
    uint64_t log_mask = 0;
    uint32_t log_aw0 = 0, log_aw1 = 0;

    // 1. Live trophy bitfield silent backfill (records ts=1 = synced from save, no toast spam)
    if (g_st.trophy_mask_addr) {
        const uint64_t raw_mask = ld<uint64_t>(g_st.trophy_mask_addr);
        if (raw_mask != 0xFFFFFFFFFFFFFFFFull) {
            const uint64_t mask = raw_mask & kValidTrophyMask;
            log_mask = mask;
            if (mask != 0) {
                for (int id = 1; id < kTrophyCount; id++) {
                    if (((mask >> id) & 1ull) && !g_st.trophy_ts[id]) {
                        g_st.trophy_ts[id] = 1;
                        dirty = true;
                    }
                }
                if (check_platinum_locked(1, false)) dirty = true;
            }
        }
    }

    // 2. Live Thieves Den award bitfield silent backfill (53 bits across uint32_t[2])
    if (g_st.award_bits_addr) {
        const uint32_t w0 = ld<uint32_t>(g_st.award_bits_addr);
        const uint32_t w1 = ld<uint32_t>(g_st.award_bits_addr + 4);
        if (!(w0 == 0xFFFFFFFFu && w1 == 0xFFFFFFFFu)) {
            log_aw0 = w0;
            log_aw1 = w1;
            const uint64_t bits = uint64_t(w0) | (uint64_t(w1 & kValidAwardWord1Mask) << 32);
            for (int id = 0; id < kAwardCount; id++) {
                if (id == kUnusedAwardId) continue;
                if (((bits >> id) & 1ull) && !g_st.award_ts[id]) {
                    g_st.award_ts[id] = 1;
                    dirty = true;
                }
            }
        }
    }

    // 3. Live Thieves Den award progress counters (monotonically take max)
    if (g_st.award_progress_addr) {
        for (int id = 0; id < kAwardCount; id++) {
            if (id == kUnusedAwardId) continue;
            const uint32_t pv = ld<uint32_t>(g_st.award_progress_addr + uint64_t(id) * 4);
            if (pv > 0 && pv <= kMaxProgressVal && pv > g_st.award_prog[id]) {
                g_st.award_prog[id] = pv;
                dirty = true;
            }
        }
    }

    if (dirty) {
        save_progress_locked();
        int t_cnt = 0, a_cnt = 0;
        for (int id = 0; id < kTrophyCount; id++) if (g_st.trophy_ts[id]) t_cnt++;
        for (int id = 0; id < kAwardCount; id++) if (id != kUnusedAwardId && g_st.award_ts[id]) a_cnt++;
        log("p5r ach: synced save progress -> trophies=%d/53 awards=%d/52 (mask=0x%llx aw0=0x%x aw1=0x%x)",
            t_cnt, a_cnt, (unsigned long long)log_mask, log_aw0, log_aw1);
    }
}

}  // namespace nx::p5r_ach
