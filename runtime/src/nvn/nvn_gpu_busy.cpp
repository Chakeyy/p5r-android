// The GPU's busy time per frame at the real load (NX_GPU_PROFILE=3/4; docs/nvn/android-perf/PHASE4.md G0). The
// per-pass profile (NX_GPU_PROFILE=1, nvn_debug.cpp) waits for every submit, so the GPU idles between frames and its
// clock drops. Here each queued part of a submit or present gets a timestamp at its start and its end in its slot's
// own query pool, and the results are read when the slot is retired (no wait). When NX_GPU_PROFILE=4 or a draw trace
// is active, per-pass and per-compute timestamps are also recorded into g_pass_pools[slot] and summarized on retire.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "nvn_draw_state.h"
#include "nvn_vk.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

constexpr uint32_t kSlots = 32, kParts = 8, kMaxPasses = 64;
VkQueryPool g_pools[kSlots] = {};
VkQueryPool g_pass_pools[kSlots] = {};
uint64_t g_pass_keys[kSlots][kMaxPasses] = {};
uint32_t g_pass_cnt[kSlots] = {};
bool g_slot_traced[kSlots] = {};
uint32_t g_active_slot = UINT32_MAX;
int32_t g_open_pass = -1;
int32_t g_open_compute = -1;
double g_period_ns = 1.0;
double g_busy_ns = 0, g_span_ns = 0, g_present_ns = 0;  // present: the parts of submits that replay nothing
std::atomic<int64_t> g_last_gpu_frame_ns{0};
std::atomic<int64_t> g_last_gpu_present_ns{0};
std::atomic<bool> g_hud_gpu_busy{false};
uint64_t g_parts = 0, g_not_ready = 0;

struct PassGpuStat {
    double ns = 0.0;
    uint64_t count = 0;
};
std::unordered_map<uint64_t, PassGpuStat> g_pass_gpu;
std::unordered_map<uint64_t, PassGpuStat> g_trace_pass_gpu;
uint32_t g_trace_frames = 0;

std::string format_pass_key(uint64_t pk) {
    static constexpr char kOp[4] = {'L', 'C', 'D', '-'};
    char buf[64];
    if (pk >> 63) {
        std::snprintf(buf, sizeof buf, "cs:%08x", uint32_t(pk & 0xFFFFFFFFu));
    } else {
        const uint32_t w = uint32_t((pk >> 51) & 0x1FFFu);
        const uint32_t h = uint32_t((pk >> 38) & 0x1FFFu);
        const uint32_t cc = uint32_t((pk >> 35) & 0x7u);
        const uint32_t l0 = uint32_t((pk >> 33) & 0x3u);
        const uint32_t dl = uint32_t((pk >> 31) & 0x3u);
        const uint32_t f0 = uint32_t((pk >> 22) & 0x1FFu);
        const uint32_t df = uint32_t((pk >> 13) & 0x1FFu);
        std::snprintf(buf, sizeof buf, "%ux%u(c%u f%u/%u %c%c)", w, h, cc, f0, df, kOp[l0], kOp[dl]);
    }
    return buf;
}

std::string format_pass_stats(const std::unordered_map<uint64_t, PassGpuStat>& stats, double divisor,
                              size_t max_entries) {
    std::vector<std::pair<uint64_t, PassGpuStat>> pv(stats.begin(), stats.end());
    std::sort(pv.begin(), pv.end(), [](const auto& a, const auto& b) { return a.second.ns > b.second.ns; });
    double total_ms = 0.0;
    uint64_t total_cnt = 0;
    for (const auto& kv : pv) {
        total_ms += kv.second.ns / 1e6 / divisor;
        total_cnt += kv.second.count;
    }
    static constexpr char kOp[4] = {'L', 'C', 'D', '-'};
    std::string s;
    const size_t n = std::min<size_t>(pv.size(), max_entries);
    for (size_t i = 0; i < n; i++) {
        const uint64_t pk = pv[i].first;
        char buf[96];
        if (pk >> 63) {
            const uint32_t tag = uint32_t(pk & 0xFFFFFFFFu);
            std::snprintf(buf, sizeof buf, "%scs:%08x=%.2fms(%.1f/f)",
                          i ? " " : "", tag, pv[i].second.ns / 1e6 / divisor,
                          double(pv[i].second.count) / divisor);
        } else {
            const uint32_t w = uint32_t((pk >> 51) & 0x1FFFu);
            const uint32_t h = uint32_t((pk >> 38) & 0x1FFFu);
            const uint32_t cc = uint32_t((pk >> 35) & 0x7u);
            const uint32_t l0 = uint32_t((pk >> 33) & 0x3u);
            const uint32_t dl = uint32_t((pk >> 31) & 0x3u);
            const uint32_t f0 = uint32_t((pk >> 22) & 0x1FFu);
            const uint32_t df = uint32_t((pk >> 13) & 0x1FFu);
            std::snprintf(buf, sizeof buf, "%s%ux%u(c%u f%u/%u %c%c)=%.2fms(%.1f/f)",
                          i ? " " : "", w, h, cc, f0, df, kOp[l0], kOp[dl],
                          pv[i].second.ns / 1e6 / divisor,
                          double(pv[i].second.count) / divisor);
        }
        s += buf;
    }
    char tail[96];
    std::snprintf(tail, sizeof tail, " [sum=%.2fms/%.1fops %zu keys]", total_ms, double(total_cnt) / divisor, pv.size());
    s += tail;
    return s;
}

uint64_t read_sysfs(const char* path) {
    FILE* f = std::fopen(path, "r");
    if (!f) return 0;
    unsigned long long v = 0;
    if (std::fscanf(f, "%llu", &v) != 1) v = 0;
    std::fclose(f);
    return v;
}

}  // namespace

bool gpu_busy_profile_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_GPU_PROFILE");
        int v = e ? std::atoi(e) : 0;
        return v == 3 || v == 4;
    }();
    return on;
}

bool gpu_busy_on() {
    return gpu_busy_profile_on() || g_hud_gpu_busy.load(std::memory_order_relaxed) || drs_enabled() ||
           replay::draw_trace_active();
}

void gpu_busy_set_hud_enabled(bool on) { g_hud_gpu_busy.store(on, std::memory_order_relaxed); }

bool gpu_busy_passes_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_GPU_PROFILE");
        return e && std::atoi(e) == 4;
    }();
    return on;
}

void gpu_busy_part_begin(uint32_t slot, uint32_t part, VkCommandBuffer cb) {
    if (!gpu_busy_on() || slot >= kSlots || part >= kParts) return;
    if (!g_pools[slot]) {
        static bool once = false;
        if (!once) {
            once = true;
            VkPhysicalDeviceProperties props{};
            p_vkGetPhysicalDeviceProperties(vk_physical(), &props);
            g_period_ns = props.limits.timestampPeriod;
            if (gpu_busy_profile_on())
                log("gpu busy: timestamps on (NX_GPU_PROFILE=%s), period %.2f ns",
                    gpu_busy_passes_on() ? "4" : "3", g_period_ns);
        }
        if (g_period_ns <= 0.0) return;
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2 * kParts;
        if (p_vkCreateQueryPool(vk_device(), &qi, nullptr, &g_pools[slot]) != VK_SUCCESS || !g_pools[slot]) return;
    }
    const bool want_passes = gpu_busy_passes_on() || replay::draw_trace_active();
    if (want_passes && !g_pass_pools[slot]) {
        VkQueryPoolCreateInfo pqi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        pqi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        pqi.queryCount = 2 * kMaxPasses;
        p_vkCreateQueryPool(vk_device(), &pqi, nullptr, &g_pass_pools[slot]);
    }
    if (part == 0) {
        g_pass_cnt[slot] = 0;
        g_slot_traced[slot] = want_passes;
        if (want_passes && g_pass_pools[slot]) p_vkCmdResetQueryPool(cb, g_pass_pools[slot], 0, 2 * kMaxPasses);
    }
    g_active_slot = slot;
    g_open_pass = -1;
    g_open_compute = -1;
    p_vkCmdResetQueryPool(cb, g_pools[slot], 2 * part, 2);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_pools[slot], 2 * part);
}

void gpu_busy_part_end(uint32_t slot, uint32_t part, VkCommandBuffer cb) {
    if (slot >= kSlots || part >= kParts || !g_pools[slot] || g_active_slot != slot) return;
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pools[slot], 2 * part + 1);
    g_active_slot = UINT32_MAX;
    g_open_pass = -1;
    g_open_compute = -1;
}

void gpu_busy_pass_begin(VkCommandBuffer cb, uint64_t pass_key) {
    if (g_active_slot >= kSlots || !g_slot_traced[g_active_slot] || !g_pass_pools[g_active_slot]) return;
    const uint32_t idx = g_pass_cnt[g_active_slot];
    if (idx >= kMaxPasses) {
        g_open_pass = -1;
        return;
    }
    g_pass_keys[g_active_slot][idx] = pass_key & ((1ull << 63) - 1);
    g_open_pass = int32_t(idx);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_pass_pools[g_active_slot], 2 * idx);
}

void gpu_busy_pass_end(VkCommandBuffer cb) {
    if (g_active_slot >= kSlots || g_open_pass < 0 || !g_pass_pools[g_active_slot]) return;
    const uint32_t idx = uint32_t(g_open_pass);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pass_pools[g_active_slot], 2 * idx + 1);
    g_pass_cnt[g_active_slot] = idx + 1;
    g_open_pass = -1;
}

void gpu_busy_compute_begin(VkCommandBuffer cb, uint64_t shader_tag) {
    if (g_active_slot >= kSlots || !g_slot_traced[g_active_slot] || !g_pass_pools[g_active_slot]) return;
    const uint32_t idx = g_pass_cnt[g_active_slot];
    if (idx >= kMaxPasses) {
        g_open_compute = -1;
        return;
    }
    g_pass_keys[g_active_slot][idx] = (1ull << 63) | (shader_tag & 0xFFFFFFFFull);
    g_open_compute = int32_t(idx);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_pass_pools[g_active_slot], 2 * idx);
}

void gpu_busy_compute_end(VkCommandBuffer cb) {
    if (g_active_slot >= kSlots || g_open_compute < 0 || !g_pass_pools[g_active_slot]) return;
    const uint32_t idx = uint32_t(g_open_compute);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pass_pools[g_active_slot], 2 * idx + 1);
    g_pass_cnt[g_active_slot] = idx + 1;
    g_open_compute = -1;
}

void gpu_busy_retired(uint32_t slot, uint32_t queued, bool replay) {
    if (!gpu_busy_passes_on() && !g_trace_pass_gpu.empty() && !replay::draw_trace_active() &&
        (slot >= kSlots || !g_slot_traced[slot])) {
        const double div = std::max<double>(1.0, double(g_trace_frames));
        log("td: gpu pass-ms (avg/%.0ff): %s", div, format_pass_stats(g_trace_pass_gpu, div, 22).c_str());
        g_trace_pass_gpu.clear();
        g_trace_frames = 0;
    }
    if (slot >= kSlots || !g_pools[slot] || !queued || (!gpu_busy_on() && !g_slot_traced[slot])) return;
    uint64_t first = UINT64_MAX, last = 0;
    double slot_parts_ms = 0.0;
    uint32_t slot_parts_n = 0;
    for (uint32_t p = 0; p < kParts; p++) {
        if (!(queued >> p & 1)) continue;
        uint64_t t[2] = {};
        if (p_vkGetQueryPoolResults(vk_device(), g_pools[slot], 2 * p, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) !=
            VK_SUCCESS) {
            g_not_ready++;
            continue;
        }
        if (t[1] < t[0]) continue;
        const double d_ns = double(t[1] - t[0]) * g_period_ns;
        g_busy_ns += d_ns, g_parts++;
        slot_parts_ms += d_ns / 1e6, slot_parts_n++;
        if (!replay) g_present_ns += d_ns;
        first = std::min(first, t[0]), last = std::max(last, t[1]);
    }
    if (last > first) g_span_ns += double(last - first) * g_period_ns;
    static int64_t s_cur_frame_gpu_ns = 0;
    if (slot_parts_ms > 0.0) {
        if (replay) {
            s_cur_frame_gpu_ns += int64_t(slot_parts_ms * 1e6);
        } else {
            const int64_t pres_only_ns = int64_t(slot_parts_ms * 1e6);
            const int64_t total_ns = s_cur_frame_gpu_ns + pres_only_ns;
            s_cur_frame_gpu_ns = 0;
            g_last_gpu_present_ns.store(pres_only_ns, std::memory_order_relaxed);
            g_last_gpu_frame_ns.store(total_ns, std::memory_order_relaxed);
        }
    }
    const uint32_t pcnt = g_pass_cnt[slot];
    const bool was_traced = g_slot_traced[slot];
    g_slot_traced[slot] = false;
    if (!gpu_busy_passes_on() && was_traced && !replay) g_trace_frames++;
    if (pcnt > 0 && g_pass_pools[slot]) {
        uint64_t pt[2 * kMaxPasses] = {};
        if (p_vkGetQueryPoolResults(vk_device(), g_pass_pools[slot], 0, 2 * pcnt, sizeof(uint64_t) * 2 * pcnt, pt, 8,
                                    VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            auto& target_map = gpu_busy_passes_on() ? g_pass_gpu : g_trace_pass_gpu;
            double pass_sum_ms = 0.0, gaps_ms = 0.0, max_gap_ms = 0.0;
            uint32_t max_gap_idx = 0;
            struct GapInfo { double ms; uint32_t idx; };
            std::vector<GapInfo> top_gaps;
            for (uint32_t i = 0; i < pcnt; i++) {
                if (pt[2 * i + 1] >= pt[2 * i]) {
                    const double d_ns = double(pt[2 * i + 1] - pt[2 * i]) * g_period_ns;
                    auto& st = target_map[g_pass_keys[slot][i]];
                    st.ns += d_ns;
                    st.count++;
                    pass_sum_ms += d_ns / 1e6;
                }
                if (i > 0 && pt[2 * i] > pt[2 * (i - 1) + 1]) {
                    const double g_ms = double(pt[2 * i] - pt[2 * (i - 1) + 1]) * g_period_ns / 1e6;
                    gaps_ms += g_ms;
                    if (g_ms > max_gap_ms) max_gap_ms = g_ms, max_gap_idx = i;
                    if (was_traced && !gpu_busy_passes_on() && g_ms >= 0.15) top_gaps.push_back({g_ms, i});
                }
            }
            if (was_traced && !gpu_busy_passes_on()) {
                const double head_ms = (first != UINT64_MAX && pt[0] > first) ? double(pt[0] - first) * g_period_ns / 1e6 : 0.0;
                const double tail_ms = (last > pt[2 * (pcnt - 1) + 1]) ? double(last - pt[2 * (pcnt - 1) + 1]) * g_period_ns / 1e6 : 0.0;
                log("td: gpu slot-detail: replay=%d parts=%u part_ms=%.2f pass_sum=%.2f ops=%u head=%.2f gaps=%.2f tail=%.2f max_gap=%.2f(@op%u)",
                    replay ? 1 : 0, slot_parts_n, slot_parts_ms, pass_sum_ms, pcnt, head_ms, gaps_ms, tail_ms,
                    max_gap_ms, max_gap_idx);
                if (!top_gaps.empty()) {
                    std::sort(top_gaps.begin(), top_gaps.end(), [](const GapInfo& a, const GapInfo& b) { return a.ms > b.ms; });
                    std::string gs;
                    const size_t gn = std::min<size_t>(top_gaps.size(), 6);
                    for (size_t gi = 0; gi < gn; gi++) {
                        const uint32_t k = top_gaps[gi].idx;
                        char gb[160];
                        std::snprintf(gb, sizeof gb, "%s@op%u=%.2fms(%s->%s)",
                                      gi ? " " : "", k, top_gaps[gi].ms,
                                      format_pass_key(g_pass_keys[slot][k - 1]).c_str(),
                                      format_pass_key(g_pass_keys[slot][k]).c_str());
                        gs += gb;
                    }
                    log("td: gpu gaps-top: %s", gs.c_str());
                }
            }
        }
        g_pass_cnt[slot] = 0;
    } else if (was_traced && !gpu_busy_passes_on()) {
        log("td: gpu slot-detail: replay=%d parts=%u part_ms=%.2f pass_sum=0.00 ops=0",
            replay ? 1 : 0, slot_parts_n, slot_parts_ms);
    }
    if (!gpu_busy_passes_on() && !g_trace_pass_gpu.empty() && !replay::draw_trace_active() && !was_traced) {
        const double div = std::max<double>(1.0, double(g_trace_frames));
        log("td: gpu pass-ms (avg/%.0ff): %s", div, format_pass_stats(g_trace_pass_gpu, div, 22).c_str());
        g_trace_pass_gpu.clear();
        g_trace_frames = 0;
    }
}

void gpu_busy_log(uint64_t frames) {
    if (!gpu_busy_profile_on() || !frames) {
        g_busy_ns = g_span_ns = g_present_ns = 0, g_parts = g_not_ready = 0;
        return;
    }
    uint64_t clk = read_sysfs("/sys/class/kgsl/kgsl-3d0/gpuclk");
    uint64_t busy_pct = read_sysfs("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage");
    log("gpu busy: %.2f ms/frame (%.1f parts/frame, presents %.2f ms), span %.2f ms/frame, %llu not ready; clock %llu "
        "MHz, busy %llu%%",
        g_busy_ns / 1e6 / double(frames), double(g_parts) / double(frames), g_present_ns / 1e6 / double(frames),
        g_span_ns / 1e6 / double(frames),
        (unsigned long long)g_not_ready, (unsigned long long)(clk / 1000000), (unsigned long long)busy_pct);
    if (!g_pass_gpu.empty()) {
        log("gpu pass-ms: %s", format_pass_stats(g_pass_gpu, double(frames), 12).c_str());
        g_pass_gpu.clear();
    }
    if (!g_trace_pass_gpu.empty() && !replay::draw_trace_active()) {
        const double div = std::max<double>(1.0, double(g_trace_frames));
        log("td: gpu pass-ms (avg/%.0ff): %s", div, format_pass_stats(g_trace_pass_gpu, div, 22).c_str());
        g_trace_pass_gpu.clear();
        g_trace_frames = 0;
    }
    g_busy_ns = g_span_ns = g_present_ns = 0, g_parts = g_not_ready = 0;
}

int64_t gpu_busy_last_frame_ns() {
    return g_last_gpu_frame_ns.load(std::memory_order_relaxed);
}

int64_t gpu_busy_last_present_ns() {
    return g_last_gpu_present_ns.load(std::memory_order_relaxed);
}

}  // namespace nx::nvn
