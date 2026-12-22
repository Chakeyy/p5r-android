// A VkPipelineCache kept on disk (<data root>/pipelines_<vendor>_<device>.bin), and the cost of what the replay
// creates on the fly. Pipelines are compiled the first time a draw needs them, inside the replay: the course's
// stutters when new objects come in (16-42 ms replays on the RTX 3050). The driver checks the cache header itself
// (vendor, device, driver build): a stale file is ignored. Saved every 600 presents when it grew.
// NX_PIPELINE_CACHE=0: no cache (bisecting, or to measure first-run stutter).
#include <cstdio>
#include <cstdlib>
#include <vector>
#if defined(__linux__)
#include <fcntl.h>
#endif

#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_set>

#include "nvn_pipeline.h"
#include "nvn_vk.h"
#include "platform.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

VkPipelineCache g_cache = VK_NULL_HANDLE;
bool g_tried = false;
size_t g_saved_size = 0;
std::string g_path;
uint64_t g_alias = 0, g_modules = 0, g_module_ns = 0, g_astc = 0, g_astc_ns = 0;
std::atomic<uint64_t> g_pipelines{0}, g_pipeline_ns{0}, g_worker_pipelines{0}, g_worker_ns{0};  // also counted from the compile worker threads
uint64_t g_waited = 0, g_waited_ns = 0, g_skipped = 0, g_prewarmed = 0;
std::mutex g_warm_lock;
std::mutex g_disk_lock;
std::shared_mutex g_cache_rwlock;
std::atomic<bool> g_cache_dirty{false};
std::atomic<bool> g_keys_dirty{false};
std::atomic<uint32_t> g_new_pipelines_since_save{0};
std::atomic<bool> g_save_in_flight{false};
std::unordered_set<uint64_t> g_known;  // hashes of the records in the .keys file or already queued to it
std::vector<WarmRec> g_new_recs;
constexpr uint32_t kKeysMagic = 0x314b5750;  // "PWK1"

void warm_save();

bool valid_cache_blob(const std::vector<uint8_t>& data, const VkPhysicalDeviceProperties& p) {
    struct CacheHeader {
        uint32_t headerSize;
        uint32_t headerVersion;
        uint32_t vendorID;
        uint32_t deviceID;
        uint8_t  pipelineCacheUUID[VK_UUID_SIZE];
    };
    if (data.size() < sizeof(CacheHeader)) return false;
    const auto* h = reinterpret_cast<const CacheHeader*>(data.data());
    return h->headerSize >= sizeof(CacheHeader) &&
           h->headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           h->vendorID == p.vendorID &&
           h->deviceID == p.deviceID &&
           std::memcmp(h->pipelineCacheUUID, p.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

std::vector<uint8_t> read_cache_file(const std::string& path) {
    std::vector<uint8_t> data;
    if (FILE* f = plat::fopen_utf8(path, "rb")) {
        plat::fseek64(f, 0, SEEK_END);
        int64_t n = plat::ftell64(f);
        plat::fseek64(f, 0, SEEK_SET);
        if (n > 0) {
            data.resize(size_t(n));
            size_t read_bytes = std::fread(data.data(), 1, data.size(), f);
            data.resize(read_bytes);
        }
#if defined(__linux__)
        posix_fadvise(fileno(f), 0, 0, POSIX_FADV_DONTNEED);
#endif
        std::fclose(f);
    }
    return data;
}

}  // namespace

std::shared_mutex& pipeline_cache_mutex() { return g_cache_rwlock; }

VkPipelineCache pipeline_cache() {
    if (g_tried) return g_cache;
    g_tried = true;
    if (const char* e = std::getenv("NX_PIPELINE_CACHE"); e && e[0] == '0') return VK_NULL_HANDLE;
    VkPhysicalDeviceProperties p{};
    p_vkGetPhysicalDeviceProperties(vk_physical(), &p);
    char name[80];
    std::snprintf(name, sizeof name, "/pipelines_%04x_%04x%s_v4%s.bin", p.vendorID, p.deviceID,
                  is_panvk() ? "_panvk" : "", vk_push_descriptor_enabled() ? "_pd" : "");
    g_path = plat::data_root() + name;

    std::vector<uint8_t> data = read_cache_file(g_path);
    const size_t max_mb = []() -> size_t {
        if (const char* e = std::getenv("NX_PIPELINE_CACHE_MAX_MB")) return size_t(std::max(0, std::atoi(e)));
#if defined(__ANDROID__)
        return 256u;
#else
        return 0u;
#endif
    }();
    if (max_mb > 0 && data.size() > (max_mb << 20)) {
        log("nvn/vk: pipeline cache %s exceeded %zu MB (%.1f MB), resetting binary cache (NX_PIPELINE_CACHE_MAX_MB)",
            g_path.c_str(), max_mb, double(data.size()) / (1024.0 * 1024.0));
        data.clear();
        std::remove(g_path.c_str());
    }
    if (!data.empty() && !valid_cache_blob(data, p)) {
        log("nvn/vk: pipeline cache %s has mismatched header, resetting", g_path.c_str());
        data.clear();
    }
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = data.size();
    ci.pInitialData = data.empty() ? nullptr : data.data();
    if (p_vkCreatePipelineCache(vk_device(), &ci, nullptr, &g_cache) != VK_SUCCESS) {
        ci.initialDataSize = 0, ci.pInitialData = nullptr;  // a cache the driver refuses: start empty
        p_vkCreatePipelineCache(vk_device(), &ci, nullptr, &g_cache);
    }
    const size_t loaded_sz = data.size();
    std::vector<uint8_t>().swap(data);
    plat::purge_heap();
    g_saved_size = loaded_sz;
    log("nvn/vk: pipeline cache %s (%zu bytes loaded)", g_path.c_str(), loaded_sz);
    return g_cache;
}

void pipeline_cache_save() {
    if (!g_cache) return;
    warm_save();
    std::lock_guard dlk(g_disk_lock);
    std::vector<uint8_t> data;
    size_t n = 0;
    {
        std::unique_lock<std::shared_mutex> cache_lk(g_cache_rwlock);
        if (p_vkGetPipelineCacheData(vk_device(), g_cache, &n, nullptr) != VK_SUCCESS || n <= g_saved_size) return;
        data.resize(n);
        if (p_vkGetPipelineCacheData(vk_device(), g_cache, &n, data.data()) != VK_SUCCESS) return;
    }
    std::string tmp = g_path + ".tmp";
    if (FILE* f = plat::fopen_utf8(tmp, "wb")) {
        bool ok = std::fwrite(data.data(), 1, n, f) == n;
        std::fflush(f);
#if defined(__linux__)
        posix_fadvise(fileno(f), 0, 0, POSIX_FADV_DONTNEED);
#endif
        ok = std::fclose(f) == 0 && ok;
        std::remove(g_path.c_str());
        if (ok && std::rename(tmp.c_str(), g_path.c_str()) == 0) g_saved_size = n;
    }
    std::vector<uint8_t>().swap(data);
    plat::purge_heap();
}

void note_pipeline_created(uint64_t ns, bool worker) {
    (worker ? g_worker_pipelines : g_pipelines)++, (worker ? g_worker_ns : g_pipeline_ns) += ns;
    g_new_pipelines_since_save.fetch_add(1, std::memory_order_relaxed);
    g_cache_dirty.store(true, std::memory_order_release);
}
void note_pipeline_waited(uint64_t ns) { g_waited++, g_waited_ns += ns; }
void note_pipeline_skipped() { g_skipped++; }
void note_pipeline_prewarmed() { g_prewarmed++; }

// ---- the keys of earlier sessions (<cache path minus .bin>.keys) ---------------------------------------------------
// Header {magic, sizeof(WarmRec)} then WarmRec records. A file of another layout is ignored (and rewritten).

static std::string keys_path() {
    pipeline_cache();  // sets g_path
    return (g_path.size() > 4 ? g_path.substr(0, g_path.size() - 4) : g_path) + ".keys";
}

static uint64_t rec_hash(const WarmRec& r) { return hash_bytes(reinterpret_cast<const unsigned char*>(&r), sizeof r); }

bool warm_load(std::vector<WarmRec>& out) {
    if (!pipeline_cache()) return false;
    bool ok = false;
    bool need_save = false;
    std::vector<std::string> obsolete_bins;
    std::vector<std::string> obsolete_keys;
    {
        std::lock_guard lk(g_warm_lock);
        auto load_from = [&](const std::string& path, bool mark_new) -> bool {
            FILE* f = plat::fopen_utf8(path, "rb");
            if (!f) return false;
            uint32_t head[2] = {};
            bool file_ok = std::fread(head, 4, 2, f) == 2 && head[0] == kKeysMagic && head[1] == sizeof(WarmRec);
            WarmRec r;
            while (file_ok && std::fread(&r, sizeof r, 1, f) == 1) {
                if (g_known.insert(rec_hash(r)).second) {
                    out.push_back(r);
                    if (mark_new && g_new_recs.size() < 16384) g_new_recs.push_back(r);
                }
            }
            std::fclose(f);
            return file_ok;
        };
        ok = load_from(keys_path(), false);
        const bool is_pd = vk_push_descriptor_enabled();
        const std::string suf = is_pd ? "_v4_pd.bin" : "_v4.bin";
        if (g_path.size() > suf.size() && g_path.substr(g_path.size() - suf.size()) == suf) {
            const std::string base = g_path.substr(0, g_path.size() - suf.size());
            const std::string pd = is_pd ? "_pd" : "";
            auto import_keys = [&](const std::string& p) {
                size_t before = out.size();
                if (load_from(p, true) && out.size() > before) {
                    log("nvn/vk: imported %zu pipeline keys from %s", out.size() - before, p.c_str());
                    ok = true;
                }
            };
            // Cross-import sibling v4 keys so switching NX_PUSH_DESCRIPTORS=0/1 stays prewarmed.
            import_keys(base + (is_pd ? "_v4.keys" : "_v4_pd.keys"));
            const std::string v3_keys = base + "_v3" + pd + ".keys";
            const std::string v3_bin = base + "_v3" + pd + ".bin";
            import_keys(v3_keys);
            obsolete_bins.push_back(v3_bin);
            obsolete_keys.push_back(v3_keys);
            if (is_pd) {
                const std::string v3_std_keys = base + "_v3.keys";
                const std::string v3_std_bin = base + "_v3.bin";
                import_keys(v3_std_keys);
                obsolete_bins.push_back(v3_std_bin);
                obsolete_keys.push_back(v3_std_keys);
            }
            const std::string v2_keys = base + "_v2" + pd + ".keys";
            const std::string v2_bin = base + "_v2" + pd + ".bin";
            import_keys(v2_keys);
            obsolete_bins.push_back(v2_bin);
            obsolete_keys.push_back(v2_keys);
            if (is_pd) {
                const std::string v2_std_keys = base + "_v2.keys";
                const std::string v2_std_bin = base + "_v2.bin";
                import_keys(v2_std_keys);
                obsolete_bins.push_back(v2_std_bin);
                obsolete_keys.push_back(v2_std_keys);
            }
            const std::string v1_keys = base + ".keys";
            const std::string v1_bin = base + ".bin";
            import_keys(v1_keys);
            obsolete_bins.push_back(v1_bin);
            obsolete_keys.push_back(v1_keys);
        }
        if (const char* legacy = plat::get_pipeline_cache_path(); legacy && *legacy) {
            std::string leg = legacy;
            std::string leg_keys = (leg.size() > 4 ? leg.substr(0, leg.size() - 4) : leg) + ".keys";
            if (leg_keys != keys_path()) {
                size_t before = out.size();
                if (load_from(leg_keys, true) && out.size() > before) {
                    log("nvn/vk: imported %zu pipeline keys from %s", out.size() - before, leg_keys.c_str());
                    ok = true;
                }
            }
        }
        need_save = !g_new_recs.empty();
    }
    // Release g_warm_lock before calling warm_save(), which locks g_warm_lock itself.
    if (need_save) warm_save();
    auto prune_file = [](const std::string& p) -> uint64_t {
        FILE* f = plat::fopen_utf8(p, "rb");
        if (!f) return 0;
        plat::fseek64(f, 0, SEEK_END);
        int64_t sz = plat::ftell64(f);
        std::fclose(f);
        if (std::remove(p.c_str()) == 0 && sz > 0) return uint64_t(sz);
        return 0;
    };
    uint64_t pruned_bytes = 0;
    for (const std::string& p : obsolete_bins) pruned_bytes += prune_file(p);
    bool v4_keys_ready = false;
    if (FILE* f = plat::fopen_utf8(keys_path(), "rb")) {
        v4_keys_ready = true;
        std::fclose(f);
    }
    if (v4_keys_ready) {
        for (const std::string& p : obsolete_keys) pruned_bytes += prune_file(p);
    }
    if (pruned_bytes > 0) {
        log("nvn/vk: pruned %.1f MB of obsolete v1/v2/v3 pipeline cache files", double(pruned_bytes) / (1024.0 * 1024.0));
    }
    return ok;
}

void warm_record(const PipelineKey& k) {
    WarmRec r;
    std::memset(&r, 0, sizeof r);
    if (!k.vs || k.vs->hash.size() >= sizeof r.vs || (k.fs && k.fs->hash.size() >= sizeof r.fs)) return;
    if (k.fs && k.fs->hash.rfind("nx_", 0) == 0) return;
    std::memcpy(r.vs, k.vs->hash.c_str(), k.vs->hash.size());
    if (k.fs) std::memcpy(r.fs, k.fs->hash.c_str(), k.fs->hash.size());
    r.key = k;
    r.key.vs = nullptr, r.key.fs = nullptr;
    std::lock_guard lk(g_warm_lock);
    if (g_known.size() < 16384 && g_known.insert(rec_hash(r)).second) {
        g_new_recs.push_back(r);  // ~700 bytes each
        g_keys_dirty.store(true, std::memory_order_release);
    }
}

namespace {
void warm_save() {
    std::vector<WarmRec> recs;
    {
        std::lock_guard lk(g_warm_lock);
        if (g_new_recs.empty() || !g_cache) return;
        recs.swap(g_new_recs);
    }
    std::lock_guard dlk(g_disk_lock);
    std::string path = keys_path();
    bool fresh = true;
    if (FILE* t = plat::fopen_utf8(path, "rb")) {
        uint32_t head[2] = {};
        fresh = !(std::fread(head, 4, 2, t) == 2 && head[0] == kKeysMagic && head[1] == sizeof(WarmRec));
        std::fclose(t);
    }
    if (FILE* f = plat::fopen_utf8(path, fresh ? "wb" : "ab")) {
        if (fresh) {
            uint32_t head[2] = {kKeysMagic, uint32_t(sizeof(WarmRec))};
            std::fwrite(head, 4, 2, f);
        }
        std::fwrite(recs.data(), sizeof(WarmRec), recs.size(), f);
        std::fclose(f);
    }
}
}  // namespace
void note_pipeline_alias() { g_alias++; }
void note_module_created(uint64_t ns) { g_modules++, g_module_ns += ns; }
void note_astc_decoded(uint64_t ns) { g_astc++, g_astc_ns += ns; }

// One line per timing window (nvn_vk.cpp log_timing): what the replay created, and the time it took.
void creation_log(uint64_t frames) {
    if (g_pipelines || g_astc)
        log("nvn/vk: created over %llu frames: %llu pipelines (%.1f ms), %llu ASTC textures decoded (%.1f ms)",
            (unsigned long long)frames, (unsigned long long)g_pipelines.load(), double(g_pipeline_ns.load()) / 1e6,
            (unsigned long long)g_astc, double(g_astc_ns) / 1e6);
    if (g_alias || g_modules)
        log("nvn/vk: over %llu frames: %llu raw keys shared an existing pipeline, %llu shader modules (%.1f ms)",
            (unsigned long long)frames, (unsigned long long)g_alias, (unsigned long long)g_modules, double(g_module_ns) / 1e6);
    g_alias = g_modules = g_module_ns = 0;
    if (g_prewarmed || g_skipped || g_waited || g_worker_pipelines)
        log("nvn/vk: over %llu frames: %llu pipelines sent to workers, %llu compiled there (%.1f ms), the replay waited for %llu (%.1f ms), %llu draws skipped",
            (unsigned long long)frames, (unsigned long long)g_prewarmed, (unsigned long long)g_worker_pipelines.load(),
            double(g_worker_ns.load()) / 1e6, (unsigned long long)g_waited, double(g_waited_ns) / 1e6,
            (unsigned long long)g_skipped);
    g_worker_pipelines = 0, g_worker_ns = 0;
    g_prewarmed = g_waited = g_waited_ns = g_skipped = 0;
    g_pipelines = 0, g_pipeline_ns = 0, g_astc = g_astc_ns = 0;
    static uint64_t last_bin_save_ns = 0;
    static uint64_t last_keys_save_ns = 0;
    const uint64_t now_ns = plat::monotonic_ns();
    const uint32_t new_pipes = g_new_pipelines_since_save.load(std::memory_order_relaxed);
    const bool want_bin = g_cache && g_cache_dirty.load(std::memory_order_acquire) &&
                          ((new_pipes >= 32u && now_ns - last_bin_save_ns >= 30ULL * 1'000'000'000ULL) ||
                           (new_pipes >= 1u && now_ns - last_bin_save_ns >= 180ULL * 1'000'000'000ULL));
    const bool want_keys = g_cache && g_keys_dirty.load(std::memory_order_acquire) &&
                           now_ns - last_keys_save_ns >= 20ULL * 1'000'000'000ULL;
    if ((want_bin || want_keys) && !pipeline_workers_busy() &&
        !g_save_in_flight.exchange(true, std::memory_order_acq_rel)) {
        if (want_bin) {
            last_bin_save_ns = now_ns;
            last_keys_save_ns = now_ns;
            g_cache_dirty.store(false, std::memory_order_release);
            g_keys_dirty.store(false, std::memory_order_release);
            g_new_pipelines_since_save.store(0, std::memory_order_relaxed);
        } else {
            last_keys_save_ns = now_ns;
            g_keys_dirty.store(false, std::memory_order_release);
        }
        std::thread([want_bin] {
            plat::set_thread_name("cache-writer");
            plat::pin_current_thread_to_little_cores("cache-writer");
            plat::set_thread_priority(15);
            if (want_bin)
                pipeline_cache_save();
            else
                warm_save();
            g_save_in_flight.store(false, std::memory_order_release);
        }).detach();
    }
}

}  // namespace nx::nvn
