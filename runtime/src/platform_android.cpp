#include <cstdlib>
// Android host (NativeActivity): memory (mmap at fixed addresses), pthreads, the app's window (ANativeWindow),
// game controllers + touch, AAudio, the Vulkan loader and android surface, a signal crash handler and
// android_main. Game data lives in the app's external files dir (see docs/ANDROID.md):
//   <files>/analysis/{main,sdk}.bin   module images (tools/nso2bin.py)
//   <files>/extract/romfs/...         the RomFS
//   <files>/user/...                  saves
//   <files>/config.txt                optional: resolution=WxH
#include <aaudio/AAudio.h>
#include <android/api-level.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/sensor.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <malloc.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#if defined(NX_CUSTOM_DRIVER)
#include <adrenotools/driver.h>
#endif

#include <nx/game.h>
#include <nx/runtime.h>

#include "kernel.h"
#include "platform.h"
#include "platform_android.h"
#include "touch_layout.h"
#if NX_NCE
#include "nce/nce.h"
#endif

namespace nx::nvn {
void pipeline_cache_save();
void present_reload_live_settings();
void draw_refresh_config();
void request_screenshot(int delay_frames = 0);
}

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

namespace nx {
void boot();
}

namespace nx::plat {

namespace {
android_app* g_app = nullptr;
std::string g_root;
std::string g_internal_dir;  // ANativeActivity::internalDataPath (the imported GPU driver lives under it)
std::atomic<ANativeWindow*> g_window{nullptr};
std::atomic<uint64_t> g_window_gen{0};  // bumped for every new window
std::atomic<bool> g_visible{false};
}  // namespace

// ---- memory ---------------------------------------------------------------------------------------------------

bool reserve(uint64_t addr, uint64_t size) {
    void* p = mmap(reinterpret_cast<void*>(addr), size, PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return false;
    if (uint64_t(p) != addr) {  // old kernels ignore the flag and treat addr as a hint
        munmap(p, size);
        return false;
    }
    return true;
}

bool commit(uint64_t addr, uint64_t size) {
    uint64_t a = addr & ~0xFFFull, e = (addr + size + 0xFFF) & ~0xFFFull;
    return mprotect(reinterpret_cast<void*>(a), e - a, PROT_READ | PROT_WRITE) == 0;
}

void decommit(uint64_t addr, uint64_t size) {
    madvise(reinterpret_cast<void*>(addr), size, MADV_DONTNEED);
    mprotect(reinterpret_cast<void*>(addr), size, PROT_NONE);
}

void release_pages(uint64_t addr, uint64_t size) {
    const uint64_t lo = (addr + 0xFFFull) & ~0xFFFull;
    const uint64_t hi = (addr + size) & ~0xFFFull;
    if (hi > lo) madvise(reinterpret_cast<void*>(lo), hi - lo, MADV_DONTNEED);
}

void purge_heap() {
#ifndef M_PURGE
#define M_PURGE (-101)
#endif
    mallopt(M_PURGE, 0);
}

// ---- threads and time -----------------------------------------------------------------------------------------

struct ThreadStart {
    ThreadFn fn;
    void* arg;
};

static void* thread_entry(void* p) {
    if (const char* e = getenv("NX_MALLOC_TUNE"); !(e && e[0] == '0')) {
        mallopt(M_BIONIC_ZERO_INIT, 1);
    }
    ThreadStart s = *static_cast<ThreadStart*>(p);
    delete static_cast<ThreadStart*>(p);
    s.fn(s.arg);
    return nullptr;
}

void start_thread(ThreadFn fn, void* arg, size_t stack_size) {
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack_size);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t t;
    pthread_create(&t, &a, thread_entry, new ThreadStart{fn, arg});
    pthread_attr_destroy(&a);
}

void exit_thread() { pthread_exit(nullptr); }
void exit_process(int code) { _exit(code); }

void sleep_ns(int64_t ns) {
    timespec ts{time_t(ns / 1000000000), long(ns % 1000000000)};
    nanosleep(&ts, nullptr);
}

// Wonder's job system yields after every job item and in its barriers (svc YieldThread; DEBUG.md #44). NX_YIELD=spin:
// a short pause on the core instead of the scheduler (the main thread made ~52 voluntary context switches per frame
// in course, PHASE3.md B5); unset or sched: sched_yield, as before.
void yield() {
    static const bool spin = [] {
        const char* e = std::getenv("NX_YIELD");
        return e && std::strcmp(e, "spin") == 0;
    }();
    if (!spin) {
        sched_yield();
        return;
    }
    for (int k = 0; k < 64; k++) asm volatile("yield" ::: "memory");
}
void set_thread_name(const char* name) { pthread_setname_np(pthread_self(), name); }
int64_t current_thread_id() { return gettid(); }

namespace {
struct CpuMasks {
    long num_cores = 0;
    cpu_set_t big{};
    cpu_set_t main_non_replay{};
    cpu_set_t little{};
    bool valid = false;
};

const CpuMasks& get_cpu_masks() {
    static const CpuMasks masks = [] {
        CpuMasks m{};
        m.num_cores = sysconf(_SC_NPROCESSORS_CONF);
        if (m.num_cores < 8) return m;
        int n = int(std::min<long>(m.num_cores, CPU_SETSIZE));
        unsigned long freqs[CPU_SETSIZE] = {};
        unsigned long min_f = ~0ul, max_f = 0;
        bool any_freq = false;
        for (int i = 0; i < n; ++i) {
            char path[96];
            std::snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", i);
            FILE* f = std::fopen(path, "r");
            if (f) {
                unsigned long khz = 0;
                if (std::fscanf(f, "%lu", &khz) == 1 && khz > 0) {
                    freqs[i] = khz;
                    min_f = std::min(min_f, khz);
                    max_f = std::max(max_f, khz);
                    any_freq = true;
                }
                std::fclose(f);
            }
        }
        CPU_ZERO(&m.big);
        CPU_ZERO(&m.main_non_replay);
        CPU_ZERO(&m.little);
        if (any_freq && max_f > min_f) {
            unsigned long threshold = min_f + (max_f - min_f) / 4;
            int last_big = -1;
            int big_count = 0;
            for (int i = 0; i < n; ++i) {
                if (freqs[i] > threshold) {
                    CPU_SET(i, &m.big);
                    last_big = i;
                    big_count++;
                } else {
                    CPU_SET(i, &m.little);
                }
            }
            if (CPU_COUNT(&m.big) > 0 && CPU_COUNT(&m.little) > 0) {
                for (int i = 0; i < n; ++i) {
                    if (big_count >= 2 && i == last_big) continue;
                    CPU_SET(i, &m.main_non_replay);
                }
                m.valid = true;
                return m;
            }
        }
        // Fallback for 6+2 8-core SoCs if sysfs frequencies are unreadable
        CPU_ZERO(&m.big);
        CPU_ZERO(&m.main_non_replay);
        CPU_ZERO(&m.little);
        for (int i = 0; i < 6; ++i) {
            CPU_SET(i, &m.little);
            CPU_SET(i, &m.main_non_replay);
        }
        CPU_SET(6, &m.big);
        CPU_SET(6, &m.main_non_replay);
        CPU_SET(7, &m.big);
        m.valid = true;
        return m;
    }();
    return masks;
}
}  // namespace

void pin_current_thread_to_big_cores(const char* thread_name) {
    const CpuMasks& m = get_cpu_masks();
    if (!m.valid) return;

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &m.big);
    if (rc != 0) {
        __android_log_print(ANDROID_LOG_WARN, "p5r", "Failed to pin thread '%s': errno %d", thread_name, rc);
    }
}

void pin_current_thread_to_core(int core_id, const char* thread_name) {
    long num_cores = sysconf(_SC_NPROCESSORS_CONF);
    if (core_id < 0 || core_id >= num_cores) return;

    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(core_id, &cpuset);

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        __android_log_print(ANDROID_LOG_WARN, "p5r", "Failed to pin thread '%s' to Core %d: errno %d", thread_name, core_id, rc);
    }
}

void pin_current_thread_to_little_cores(const char* thread_name) {
    const CpuMasks& m = get_cpu_masks();
    if (!m.valid) return;

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &m.little);
    if (rc != 0) {
        __android_log_print(ANDROID_LOG_WARN, "p5r", "Failed to pin thread '%s' to Little Cores: errno %d", thread_name, rc);
    }
}

void reset_current_thread_affinity(const char* thread_name) {
    long num_cores = sysconf(_SC_NPROCESSORS_CONF);
    if (num_cores <= 0) return;

    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    for (int i = 0; i < num_cores; ++i) {
        CPU_SET(i, &cpuset);
    }

    int rc = sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
    if (rc != 0) {
        __android_log_print(ANDROID_LOG_WARN, "p5r", "Failed to reset affinity for thread '%s': errno %d", thread_name, rc);
    }
}

void set_thread_priority(int priority) {
    int rc = setpriority(PRIO_PROCESS, 0, priority);
    if (rc != 0) {
        __android_log_print(ANDROID_LOG_WARN, "p5r", "Failed to set thread priority %d: errno %d", priority, errno);
    }
}

void pin_thread_tid_to_little_cores(int64_t tid) {
    if (tid <= 0) return;
    const CpuMasks& m = get_cpu_masks();
    if (!m.valid) return;
    (void)sched_setaffinity(static_cast<pid_t>(tid), sizeof(cpu_set_t), &m.little);
    (void)setpriority(PRIO_PROCESS, static_cast<id_t>(tid), 0);
}

void pin_thread_tid_to_big_cores(int64_t tid, int priority) {
    if (tid <= 0) return;
    const CpuMasks& m = get_cpu_masks();
    if (!m.valid) return;
    const bool use_non_replay = is_low_big_core_soc() && priority > -10 && CPU_COUNT(&m.main_non_replay) > 0;
    const cpu_set_t* target = use_non_replay ? &m.main_non_replay : &m.big;
    (void)sched_setaffinity(static_cast<pid_t>(tid), sizeof(cpu_set_t), target);
    (void)setpriority(PRIO_PROCESS, static_cast<id_t>(tid), priority);
}

// ---- sampling profiler (simpleperf is not always allowed on retail phones) ------------------------------------

namespace {
constexpr uint32_t kMaxSamples = 1u << 18;
constexpr int kFrames = 12;
struct Sample {
    int32_t tid;
    uint64_t guest_lr;
    uint64_t pc[kFrames];  // host pc, lr, then return addresses from the frame-pointer chain
};
std::atomic<uint32_t> g_nsamples{0};
Sample* g_samples = nullptr;
const int64_t* g_prof_tids = nullptr;
const uint64_t* const* g_prof_lr = nullptr;
size_t g_prof_count = 0;

void on_sample(int, siginfo_t*, void* uc) {
    uint32_t i = g_nsamples.fetch_add(1, std::memory_order_relaxed);
    if (i >= kMaxSamples) return;
    Sample& s = g_samples[i];
    const mcontext_t& m = static_cast<ucontext_t*>(uc)->uc_mcontext;
    s.tid = gettid();
    s.guest_lr = 0;
    for (size_t k = 0; k < g_prof_count; k++)
        if (g_prof_tids[k] == s.tid) s.guest_lr = *g_prof_lr[k];
    std::memset(s.pc, 0, sizeof s.pc);
    s.pc[0] = m.pc;
    s.pc[1] = m.regs[30];
    // Frame records (fp -> [prev fp, lr]) on this thread's stack only: between sp and sp + 256 MiB, going up.
    uint64_t fp = m.regs[29], lo = m.sp, hi = m.sp + (256ull << 20);
    for (int k = 2; k < kFrames && fp >= lo && fp < hi && (fp & 7) == 0; k++) {
        const uint64_t* rec = reinterpret_cast<const uint64_t*>(fp);
        s.pc[k] = rec[1];
        if (rec[0] <= fp) break;
        fp = rec[0];
    }
}
}  // namespace

bool profile(const int64_t* tids, const uint64_t* const* guest_lr, size_t count, int seconds, const std::string& path) {
    if (!g_samples) g_samples = new Sample[kMaxSamples];
    g_prof_tids = tids;
    g_prof_lr = guest_lr;
    g_prof_count = count;
    g_nsamples = 0;
    struct sigaction sa{};
    sa.sa_sigaction = on_sample;
    sa.sa_flags = SA_SIGINFO | SA_RESTART | SA_ONSTACK;  // never on a guest stack (native execution)
    sigaction(SIGPROF, &sa, nullptr);
    std::vector<timer_t> timers;
    for (size_t k = 0; k < count; k++) {
        // The thread's CPU-time clock (Linux: MAKE_THREAD_CPUCLOCK(tid, CPUCLOCK_SCHED)).
        clockid_t clock = clockid_t((~uint32_t(tids[k]) << 3) | 6);
        sigevent sev{};
        sev.sigev_notify = SIGEV_THREAD_ID;
        sev.sigev_signo = SIGPROF;
        sev.sigev_notify_thread_id = int(tids[k]);
        timer_t t;
        if (timer_create(clock, &sev, &t) != 0) continue;
        itimerspec its{{0, 1'000'000}, {0, 1'000'000}};
        timer_settime(t, 0, &its, nullptr);
        timers.push_back(t);
    }
    sleep_ns(int64_t(seconds) * 1'000'000'000);
    for (timer_t t : timers) timer_delete(t);
    sleep_ns(10'000'000);
    g_prof_count = 0;
    uint32_t n = std::min(g_nsamples.load(), kMaxSamples);
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    Dl_info self{};
    dladdr(reinterpret_cast<void*>(&on_sample), &self);
    for (uint32_t i = 0; i < n; i++) {
        const Sample& s = g_samples[i];
        std::fprintf(f, "%d %llx", s.tid, (unsigned long long)s.guest_lr);
        for (int k = 0; k < kFrames && s.pc[k]; k++) {
            Dl_info d{};
            if (dladdr(reinterpret_cast<void*>(s.pc[k]), &d) && d.dli_fbase) {
                const char* name = d.dli_fbase == self.dli_fbase ? "self" : d.dli_fname;
                const char* slash = std::strrchr(name, '/');
                std::fprintf(f, " %s:%llx", slash ? slash + 1 : name,
                             (unsigned long long)(s.pc[k] - uint64_t(d.dli_fbase)));
            } else {
                std::fprintf(f, " ?:%llx", (unsigned long long)s.pc[k]);
            }
        }
        std::fputc('\n', f);
    }
    std::fclose(f);
    return true;
}

uint64_t monotonic_ns() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
}

// ---- files and output -----------------------------------------------------------------------------------------

FILE* fopen_utf8(const std::string& path, const char* mode) { return std::fopen(path.c_str(), mode); }
int64_t ftell64(FILE* f) { return ftello(f); }
int fseek64(FILE* f, int64_t off, int origin) { return fseeko(f, off, origin); }
uint64_t read_at(FILE* f, int64_t off, void* buf, uint64_t size) {
    // A size that does not fit ssize_t (the game passes -1) reads nothing, as fread did (and the game expects).
    if (size > uint64_t(SSIZE_MAX)) return 0;
    int fd = fileno(f);
    uint64_t done = 0;
    while (done < size) {
        ssize_t n = pread(fd, static_cast<uint8_t*>(buf) + done, size_t(size - done), off + int64_t(done));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        done += uint64_t(n);
    }
    return done;
}
bool make_dirs(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return !ec;
}

void log_line(const char* line) { __android_log_write(ANDROID_LOG_INFO, nx::game::kInfo.id, line); }

std::string data_root() { return g_root; }

const char* get_pipeline_cache_path() {
    static std::string path;
    if (path.empty() && g_app && g_app->activity && g_app->activity->internalDataPath) {
        path = std::string(g_app->activity->internalDataPath) + "/vk_pipeline_cache.bin";
    }
    return path.empty() ? nullptr : path.c_str();
}

// The device's locale (Settings > System > Languages) as "es-MX".
std::string system_language() {
    if (!g_app || !g_app->config) return "";
    char lang[2] = {}, country[2] = {};
    AConfiguration_getLanguage(g_app->config, lang);
    AConfiguration_getCountry(g_app->config, country);
    if (!lang[0]) return "";
    std::string s(lang, lang[1] ? 2 : 1);
    if (country[0]) s += "-" + std::string(country, country[1] ? 2 : 1);
    return s;
}

std::string setting(const std::string& key) {
    std::ifstream f(g_root + "/config.txt");
    std::string line;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        auto eq = line.find('=');
        if (eq != std::string::npos && line.substr(0, eq) == key) return line.substr(eq + 1);
    }
    return {};
}

// ---- window ---------------------------------------------------------------------------------------------------

// The window handed out stays valid for good (we hold a reference): Android destroys the activity's window when
// the app goes to the background or the screen locks (APP_CMD_TERM_WINDOW), and until then we wait for one.
void* create_window() {
    ANativeWindow* w;
    while (!(w = g_window.load())) sleep_ns(10'000'000);
    ANativeWindow_acquire(w);
    return w;
}

void release_window(void* w) { ANativeWindow_release(static_cast<ANativeWindow*>(w)); }

uint64_t window_generation() { return g_window_gen; }

ANativeWindow* android_window() { return g_window.load(); }  // platform_android.h

bool window_minimized() { return !g_visible || !g_window; }

void screen_size(uint32_t& w, uint32_t& h) {
    ANativeWindow* win = static_cast<ANativeWindow*>(create_window());
    int32_t a = ANativeWindow_getWidth(win), b = ANativeWindow_getHeight(win);
    ANativeWindow_release(win);
    w = uint32_t(std::max(a, b));  // landscape
    h = uint32_t(std::min(a, b));
}

float screen_smallest_width_dp() {
    if (g_app && g_app->config) {
        const int32_t sw = AConfiguration_getSmallestScreenWidthDp(g_app->config);
        if (sw > 0) return float(sw);
    }
    return 392.0f;
}

// The render size: resolution=WxH if set, else the screen's size times the render scale (render_scale=0.5..1, or
// the GPU's default), never taller than 1080 (the game's art is made for 720p/1080p; more only costs GPU time).
void window_size(uint32_t& w, uint32_t& h) {
    uint32_t sw = 0, sh = 0;
    screen_size(sw, sh);
    if (!sw || !sh) { w = 1280; h = 720; return; }

    std::string nr = setting("NX_RES");
    std::string res = setting("RESOLUTION");
    std::string r = setting("resolution");
    std::string hud1080 = setting("NX_HUD_1080");
    const uint32_t ui_h = (hud1080 == "1") ? 1080u : 720u;

    auto parse_target_h = [ui_h](const std::string& s) -> uint32_t {
        if (s == "360p" || s == "360") return ui_h;
        if (s == "480p" || s == "480") return ui_h;
        if (s == "540p" || s == "540") return ui_h;
        if (s == "720p" || s == "720") return ui_h;
        if (s == "1080p" || s == "1080") return 1080;
        unsigned cw = 0, ch = 0;
        if (!s.empty() && std::sscanf(s.c_str(), "%ux%u", &cw, &ch) == 2 && ch) return ch;
        return 0;
    };

    uint32_t target_h = parse_target_h(nr);
    if (!target_h) target_h = parse_target_h(res);
    if (!target_h) target_h = parse_target_h(r);

    if (target_h) {
        float scale = float(target_h) / float(sh);
        w = uint32_t(float(sw) * scale + 0.5f) & ~1u;
        h = target_h & ~1u;
        return;
    }
    std::string rs = setting("render_scale");
    float scale = rs.empty() ? default_render_scale() : std::strtof(rs.c_str(), nullptr);
    scale = std::clamp(scale, 0.25f, 1.0f);
    scale = std::min(scale, 1080.0f / float(sh));
    w = uint32_t(float(sw) * scale + 0.5f) & ~1u;
    h = uint32_t(float(sh) * scale + 0.5f) & ~1u;
}

// A GPU tier from the Vulkan device name (queried once, before the game starts its renderer): current Adreno 7xx
// and 8xx, Mali-G7xx and newer, Immortalis, Xclipse render at 1; Adreno 6xx at 0.85; anything older at 2/3
// (about 720p, the Switch's handheld resolution).
float default_render_scale() {
    static float scale = [] {
        auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(vulkan_get_instance_proc_addr());
        if (!gipa) return 2.0f / 3;
        auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo = &app;
        VkInstance inst = VK_NULL_HANDLE;
        if (!create || create(&ci, nullptr, &inst) != VK_SUCCESS) return 2.0f / 3;
        auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
        auto props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
        auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance"));
        uint32_t n = 1;
        VkPhysicalDevice pd = VK_NULL_HANDLE;
        float s = 2.0f / 3;
        if (enumerate(inst, &n, &pd) >= 0 && n && pd) {
            VkPhysicalDeviceProperties p{};
            props(pd, &p);
            std::string name = p.deviceName;
            int adreno = 0, mali = 0;
            std::sscanf(name.c_str() + (name.find("Adreno") != std::string::npos ? name.find("Adreno") : name.size()),
                        "Adreno (TM) %d", &adreno);
            if (auto m = name.find("Mali-G"); m != std::string::npos) std::sscanf(name.c_str() + m, "Mali-G%d", &mali);
            if (adreno >= 700 || mali >= 710 || name.find("Immortalis") != std::string::npos ||
                name.find("Xclipse") != std::string::npos)
                s = 1.0f;
            else if (adreno >= 610 || mali >= 76)
                s = 0.85f;
            nx::log("gpu: %s -> default render scale %.2f", p.deviceName, s);
        }
        destroy(inst, nullptr);
        return s;
    }();
    return scale;
}

// ---- Vulkan ---------------------------------------------------------------------------------------------------

#if defined(NX_CUSTOM_DRIVER)
// A GPU driver the user imported (the launcher's "Import GPU driver", e.g. Turnip for Adreno or custom/PanVK for Mali),
// opened with libadrenotools in place of the system driver, or directly via dlopen for standalone ICDs (Mali/PanVK).
// <files>/gpu_driver/active.txt holds the driver's file name; without it, or with NX_SYSTEM_DRIVER=1 in config.txt,
// or if the driver fails to open, the system libvulkan.so is used.
static void* g_custom_gipa = nullptr;

void* open_custom_vulkan() {
    if (const char* e = getenv("NX_SYSTEM_DRIVER"); e && e[0] == '1') {
        nx::log("gpu driver: NX_SYSTEM_DRIVER=1 set, using system driver");
        return nullptr;
    }

    std::string dir;
    if (const char* env_d = getenv("NX_GPU_DRIVER_DIR"); env_d && env_d[0]) {
        dir = env_d;
    } else if (!g_internal_dir.empty()) {
        dir = g_internal_dir + "/gpu_driver";
    } else if (g_app && g_app->activity && g_app->activity->internalDataPath) {
        dir = std::string(g_app->activity->internalDataPath) + "/gpu_driver";
    } else if (const char* env_int = getenv("NX_INTERNAL_DIR"); env_int && env_int[0]) {
        dir = std::string(env_int) + "/gpu_driver";
    }
    if (dir.empty()) {
        nx::log("gpu driver: internal directory unknown, using system driver");
        return nullptr;
    }
    if (dir.back() != '/') dir += '/';

    std::string name;
    if (const char* env_n = getenv("NX_GPU_DRIVER_NAME"); env_n && env_n[0]) {
        name = env_n;
    } else {
        std::ifstream f(dir + "active.txt");
        std::getline(f, name);
    }
    while (!name.empty() && (name.back() == '\r' || name.back() == '\n' || name.back() == ' ')) name.pop_back();
    if (name.empty() || name == "system" || name == "default") {
        nx::log("gpu driver: active driver empty/system, using system driver");
        return nullptr;
    }

    std::string full_path = dir + name;
    if (access(full_path.c_str(), R_OK) != 0) {
        nx::log("gpu driver: active driver not readable: %s (errno %d)", full_path.c_str(), errno);
        return nullptr;
    }

    // Determine whether this driver is a Mali / PanVK / Mesa ICD
    bool is_mali_driver = false;
    std::string lower_name = name;
    std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(), ::tolower);
    if (lower_name.find("pan") != std::string::npos ||
        lower_name.find("mali") != std::string::npos ||
        lower_name.find("bifrost") != std::string::npos ||
        lower_name.find("valhall") != std::string::npos ||
        lower_name.find("midgard") != std::string::npos) {
        is_mali_driver = true;
    }

    {
        std::ifstream meta_file(dir + "meta.json");
        if (meta_file.is_open()) {
            std::string meta_content((std::istreambuf_iterator<char>(meta_file)),
                                      std::istreambuf_iterator<char>());
            std::string lower_meta = meta_content;
            std::transform(lower_meta.begin(), lower_meta.end(), lower_meta.begin(), ::tolower);
            if (lower_meta.find("panvk") != std::string::npos ||
                lower_meta.find("panfrost") != std::string::npos ||
                lower_meta.find("mali") != std::string::npos) {
                is_mali_driver = true;
            }
        }
    }

    void* h = nullptr;
    void* gipa = nullptr;

    if (is_mali_driver) {
        nx::log("gpu driver: opening Mali/PanVK ICD directly: %s", full_path.c_str());
        h = dlopen(full_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (h) {
            gipa = dlsym(h, "vk_icdGetInstanceProcAddr");
            if (!gipa) gipa = dlsym(h, "vkGetInstanceProcAddr");
            if (gipa) {
                nx::log("gpu driver: direct Mali ICD opened successfully, gipa=%p", gipa);
                g_custom_gipa = gipa;
                return h;
            } else {
                nx::log("gpu driver: direct dlopen succeeded but neither vk_icdGetInstanceProcAddr nor vkGetInstanceProcAddr found");
                dlclose(h);
                h = nullptr;
            }
        } else {
            nx::log("gpu driver: direct dlopen of %s failed: %s", full_path.c_str(), dlerror());
        }
    }

    // Try adrenotools for Adreno/Turnip or as fallback
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(&open_custom_vulkan), &info) && info.dli_fname) {
        std::string libdir = info.dli_fname;
        libdir = libdir.substr(0, libdir.rfind('/') + 1);
        nx::log("gpu driver: trying adrenotools for %s (hooks in %s)", full_path.c_str(), libdir.c_str());
        h = adrenotools_open_libvulkan(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr, libdir.c_str(),
                                       dir.c_str(), name.c_str(), nullptr, nullptr);
        if (h) {
            gipa = dlsym(h, "vkGetInstanceProcAddr");
            if (!gipa) gipa = dlsym(h, "vk_icdGetInstanceProcAddr");
            if (gipa) {
                nx::log("gpu driver: adrenotools custom driver opened successfully, gipa=%p", gipa);
                g_custom_gipa = gipa;
                return h;
            } else {
                nx::log("gpu driver: adrenotools opened library but no GIPA found");
                dlclose(h);
                h = nullptr;
            }
        } else {
            nx::log("gpu driver: adrenotools returned null");
        }
    }

    // Generic direct dlopen fallback if neither was successful
    if (!h) {
        nx::log("gpu driver: trying generic direct dlopen fallback: %s", full_path.c_str());
        h = dlopen(full_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (h) {
            gipa = dlsym(h, "vkGetInstanceProcAddr");
            if (!gipa) gipa = dlsym(h, "vk_icdGetInstanceProcAddr");
            if (gipa) {
                nx::log("gpu driver: generic direct dlopen succeeded, gipa=%p", gipa);
                g_custom_gipa = gipa;
                return h;
            } else {
                nx::log("gpu driver: generic direct dlopen has no GIPA symbol");
                dlclose(h);
                h = nullptr;
            }
        } else {
            nx::log("gpu driver: generic direct dlopen of %s failed: %s", full_path.c_str(), dlerror());
        }
    }

    nx::log("gpu driver: %s", h ? "custom driver opened" : "failed, the system driver is used");
    return h;
}
#endif

void* vulkan_get_instance_proc_addr() {
    static void* gipa = []() -> void* {  // once: the custom driver is opened only once
#if defined(NX_CUSTOM_DRIVER)
        void* custom_lib = open_custom_vulkan();
        if (custom_lib && g_custom_gipa) {
            return g_custom_gipa;
        }
#endif
        nx::log("gpu driver: loading system libvulkan.so");
        void* lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib) {
            nx::log("gpu driver: failed to open system libvulkan.so: %s", dlerror());
            return nullptr;
        }
        void* p = dlsym(lib, "vkGetInstanceProcAddr");
        if (!p) p = dlsym(lib, "vk_icdGetInstanceProcAddr");
        return p;
    }();
    return gipa;
}

const char* vulkan_surface_extension() { return VK_KHR_ANDROID_SURFACE_EXTENSION_NAME; }

int vulkan_create_surface(void* instance, void* native_window, uint64_t* surface, void* gipa) {
    ANativeWindow* win = static_cast<ANativeWindow*>(native_window);
    const char* fsr_env = std::getenv("NX_FSR");
    const std::string fsr_cfg = setting("NX_FSR");
    const bool fsr_enabled = (fsr_env && fsr_env[0] == '1') || fsr_cfg == "1";
    uint32_t rw = 0, rh = 0;
    window_size(rw, rh);
    if (win && rw && rh && !fsr_enabled) {
        int32_t cur_w = ANativeWindow_getWidth(win), cur_h = ANativeWindow_getHeight(win);
        bool portrait = cur_w < cur_h;
        int32_t bw = int32_t(portrait ? std::min(rw, rh) : std::max(rw, rh));
        int32_t bh = int32_t(portrait ? std::max(rw, rh) : std::min(rw, rh));
        int r_geom = ANativeWindow_setBuffersGeometry(win, bw, bh, 0);
        nx::log("android: setBuffersGeometry %dx%d (screen %dx%d) -> %d", bw, bh, cur_w, cur_h, r_geom);
    }
    auto create = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(reinterpret_cast<PFN_vkGetInstanceProcAddr>(gipa)(
        static_cast<VkInstance>(instance), "vkCreateAndroidSurfaceKHR"));
    VkAndroidSurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    ci.window = win;
    VkSurfaceKHR s = VK_NULL_HANDLE;
    VkResult r = create(static_cast<VkInstance>(instance), &ci, nullptr, &s);
    *surface = reinterpret_cast<uint64_t>(s);
    return r;
}

}  // namespace nx::plat

// ---- crash handler and entry ----------------------------------------------------------------------------------

namespace nx::nvn {
void log_recent_passes();  // nvn_renderpass.cpp: the last render passes begun
}

namespace {

struct sigaction g_previous[32];  // the handlers before ours (debuggerd's)

void crash(int sig, siginfo_t* info, void* uc) {
    if ((sig == SIGSEGV || sig == SIGBUS) && nx::plat::write_watch_fault(info->si_addr)) return;  // write_watch.cpp
    nx::begin_crash_log();
    nx::log("CRASH: signal %d, fault address %p", sig, info->si_addr);
#if NX_NCE
    // In the game's own code: its registers are in the signal's context, not in the thread's CPU.
    bool in_guest = false;
    if (nx::self_thread()) {
        static nx::CPU fault;
        uint64_t pc = 0;
        if (nx::nce::guest_fault_context(uc, fault, pc)) {
            in_guest = true;
            nx::log("  in guest code at %s, lr %s, sp %llx", nx::describe(pc).c_str(), nx::describe(fault.x[30]).c_str(),
                    (unsigned long long)fault.x[31]);
            for (int k = 0; k < 32; k += 4)
                nx::log("  x%-2d %016llx %016llx %016llx %016llx", k, (unsigned long long)fault.x[k],
                        (unsigned long long)fault.x[k + 1], (unsigned long long)fault.x[k + 2], (unsigned long long)fault.x[k + 3]);
            nx::backtrace(fault);
        }
    }
    if (!in_guest && uc) {
        const mcontext_t& m = static_cast<const ucontext_t*>(uc)->uc_mcontext;
        const uintptr_t host_pc = uintptr_t(m.pc);
        const uintptr_t host_lr = uintptr_t(m.regs[30]);
        Dl_info dpc{}, dlr{};
        const bool has_pc = dladdr(reinterpret_cast<const void*>(host_pc), &dpc) != 0;
        const bool has_lr = dladdr(reinterpret_cast<const void*>(host_lr), &dlr) != 0;
        const char* active_hle = nullptr;
        if (nx::KThread* kt = nx::self_thread()) active_hle = kt->hle.load(std::memory_order_relaxed);
        nx::log("  in host code: hle=%s", active_hle ? active_hle : "(none)");
        nx::log("  host pc %#llx (%s+%#llx %s+%#llx)", (unsigned long long)host_pc,
                has_pc && dpc.dli_fname ? dpc.dli_fname : "?",
                (unsigned long long)(has_pc && dpc.dli_fbase ? host_pc - uintptr_t(dpc.dli_fbase) : 0),
                has_pc && dpc.dli_sname ? dpc.dli_sname : "?",
                (unsigned long long)(has_pc && dpc.dli_saddr ? host_pc - uintptr_t(dpc.dli_saddr) : 0));
        nx::log("  host lr %#llx (%s+%#llx %s+%#llx)", (unsigned long long)host_lr,
                has_lr && dlr.dli_fname ? dlr.dli_fname : "?",
                (unsigned long long)(has_lr && dlr.dli_fbase ? host_lr - uintptr_t(dlr.dli_fbase) : 0),
                has_lr && dlr.dli_sname ? dlr.dli_sname : "?",
                (unsigned long long)(has_lr && dlr.dli_saddr ? host_lr - uintptr_t(dlr.dli_saddr) : 0));
    }
#endif
    if (nx::self_thread()) {
        nx::CPU& c = nx::current_cpu();
        nx::log("  guest lr %s  sp %llx", nx::describe(c.x[30]).c_str(), (unsigned long long)c.x[31]);
        for (int k = 0; k < 32; k += 4)
            nx::log("  x%-2d %016llx %016llx %016llx %016llx", k, (unsigned long long)c.x[k],
                    (unsigned long long)c.x[k + 1], (unsigned long long)c.x[k + 2], (unsigned long long)c.x[k + 3]);
        nx::backtrace(c);
        nx::log_recent_files();
        nx::nvn::log_recent_passes();
    }
    // Hand the signal to the previous handler, Android's debuggerd: it logs the host backtrace (a tombstone).
    const struct sigaction& prev = g_previous[sig];
    if (prev.sa_flags & SA_SIGINFO) {
        if (prev.sa_sigaction) prev.sa_sigaction(sig, info, uc);
    } else if (prev.sa_handler != SIG_DFL && prev.sa_handler != SIG_IGN && prev.sa_handler) {
        prev.sa_handler(sig);
    }
    _exit(128 + sig);
}

void game_thread(void*) {
    nx::plat::pin_thread_tid_to_big_cores(nx::plat::current_thread_id(), -4);
    nx::plat::perf_hint_thread();
    try {
        nx::boot();
    } catch (const nx::LongJmp& j) {
        nx::fatal("longjmp to buffer %llx with no setjmp frame", (unsigned long long)j.buf);
    } catch (const std::exception& e) {
        nx::fatal("host exception: %s", e.what());
    }
}

void request_immersive();  // below: runs on the UI thread
void maybe_check_initial_controller();  // below: runs on the UI thread

// The panel's refresh while the game shows (Android 11+): 60 Hz, the rate of our vsync event (hle_vi.cpp) and the
// most the game presents. A 90 Hz panel (Lenovo Tab M11) showed a 30 fps frame for 3 refreshes or, when a present
// landed next to a refresh, 2 or 4: uneven motion in films and cutscenes. NX_WINDOW_HZ=<hz>: another rate, 0: leave
// the panel's own.
void request_frame_rate(ANativeWindow* w) {
    // Android 12+: the switch even when it is not seamless (60 <-> 90 Hz on the Tab M11 is not: the plain request
    // was accepted and ignored); Android 11: the plain request.
    using SetFrameRate = int32_t (*)(ANativeWindow*, float, int8_t);
    using SetFrameRateStrategy = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);
    static void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    static const auto set = reinterpret_cast<SetFrameRate>(lib ? dlsym(lib, "ANativeWindow_setFrameRate") : nullptr);
    static const auto set_always = reinterpret_cast<SetFrameRateStrategy>(
        lib ? dlsym(lib, "ANativeWindow_setFrameRateWithChangeStrategy") : nullptr);
    const char* e = getenv("NX_WINDOW_HZ");
    const float hz = e ? float(std::atof(e)) : 60.0f;
    if (!w || hz <= 0) return;
    if (!set && !set_always) return nx::log("android: no ANativeWindow_setFrameRate (Android 10 or older): the panel's own rate");
    int32_t r = set_always ? set_always(w, hz, 1 /* COMPATIBILITY_FIXED_SOURCE */, 1 /* CHANGE_FRAME_RATE_ALWAYS */)
                           : set(w, hz, 1);
    nx::log("android: window frame rate %.0f Hz requested (%d%s)", double(hz), int(r), set_always ? ", even if not seamless" : "");
}

void on_cmd(android_app* app, int32_t cmd) {
    using namespace nx::plat;
    switch (cmd) {
        case APP_CMD_INIT_WINDOW: {
            g_window = app->window;
            g_window_gen++;
            g_visible = true;
            const char* fsr = std::getenv("NX_FSR");
            const std::string fsr_cfg = setting("NX_FSR");
            if (!((fsr && fsr[0] == '1') || fsr_cfg == "1")) {
                uint32_t rw = 0, rh = 0;
                window_size(rw, rh);
                if (rw && rh && app->window) {
                    int32_t sw = ANativeWindow_getWidth(app->window);
                    int32_t sh = ANativeWindow_getHeight(app->window);
                    bool portrait = sw > 0 && sh > 0 && sw < sh;
                    int32_t bw = int32_t(portrait ? std::min(rw, rh) : std::max(rw, rh));
                    int32_t bh = int32_t(portrait ? std::max(rw, rh) : std::min(rw, rh));
                    ANativeWindow_setBuffersGeometry(app->window, bw, bh, 0);
                    nx::log("android: ANativeWindow buffer geometry set to %dx%d (screen %dx%d)", bw, bh, sw, sh);
                }
            }
            request_frame_rate(app->window);
            request_immersive();
            break;
        }
        case APP_CMD_TERM_WINDOW:  // the window goes away once this returns
            g_window = nullptr;
            g_visible = false;
            nx::nvn::pipeline_cache_save();
            break;
        case APP_CMD_GAINED_FOCUS:
            g_visible = g_window != nullptr;
            request_immersive();  // bars shown by a swipe hide again
            maybe_check_initial_controller();
            break;
        case APP_CMD_LOST_FOCUS:
            break;
        case APP_CMD_PAUSE:  // home, app switcher, screen off: the game holds (no window), so does its sound
            audio_pause(true);
            nx::nvn::pipeline_cache_save();
            break;
        case APP_CMD_STOP:
        case APP_CMD_DESTROY:
            nx::nvn::pipeline_cache_save();
            break;
        case APP_CMD_RESUME:
            audio_pause(false);
            break;
    }
}

}  // namespace

// ---- immersive mode: the status and navigation bars hidden (a swipe from an edge shows them for a moment) --------
// Only the UI thread may touch the window's views; android_main runs on another. Our ANativeActivity_onCreate (on
// the UI thread) registers a pipe with the UI thread's looper: writing a byte to it runs the request there.

extern "C" void glue_ANativeActivity_onCreate(ANativeActivity* activity, void* saved, size_t size);
extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeApplySetting(
        JNIEnv* env, jclass, jstring jkey, jstring jval);
extern "C" JNIEXPORT jstring JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeGetTelemetry(
        JNIEnv* env, jclass);
extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeSaveAndExit(
        JNIEnv*, jclass);
extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeOnClosed(
        JNIEnv*, jclass);
extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeTakeScreenshot(
        JNIEnv*, jclass);

namespace {

ANativeActivity* g_activity = nullptr;
int g_ui_pipe[2] = {-1, -1};

void hide_system_bars(JNIEnv* env, jobject activity) {
    jclass act = env->GetObjectClass(activity);
    jobject window = env->CallObjectMethod(activity, env->GetMethodID(act, "getWindow", "()Landroid/view/Window;"));
    if (env->ExceptionCheck() || !window) {
        env->ExceptionClear();
        return;
    }
    jclass winc = env->GetObjectClass(window);
    bool hid = false;
    // InsetsController.setSystemBarsBehavior() was added in API 30; some Android 10 (API 29) ROMs expose an internal
    // getInsetsController() without that method, causing NoSuchMethodError / CheckJNI abort if called unconditionally.
    if (android_get_device_api_level() >= 30) {
        jmethodID get_ctl = env->GetMethodID(winc, "getInsetsController", "()Landroid/view/WindowInsetsController;");
        if (env->ExceptionCheck()) env->ExceptionClear(), get_ctl = nullptr;
        jobject ctl = get_ctl ? env->CallObjectMethod(window, get_ctl) : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear(), ctl = nullptr;
        if (ctl) {  // Android 11+
            jclass cc = env->GetObjectClass(ctl);
            jclass types = env->FindClass("android/view/WindowInsets$Type");
            jmethodID sys_bars = types ? env->GetStaticMethodID(types, "systemBars", "()I") : nullptr;
            jmethodID set_beh = cc ? env->GetMethodID(cc, "setSystemBarsBehavior", "(I)V") : nullptr;
            jmethodID hide = cc ? env->GetMethodID(cc, "hide", "(I)V") : nullptr;
            if (!env->ExceptionCheck() && types && sys_bars && set_beh && hide) {
                jint bars = env->CallStaticIntMethod(types, sys_bars);
                env->CallVoidMethod(ctl, set_beh, 2);  // show transient by swipe
                env->CallVoidMethod(ctl, hide, bars);
                if (!env->ExceptionCheck()) hid = true;
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
    if (!hid) {  // Android 10: immersive sticky | hide navigation | fullscreen | layout stable/hide navigation/fullscreen
        jmethodID get_decor = env->GetMethodID(winc, "getDecorView", "()Landroid/view/View;");
        jobject decor = get_decor && !env->ExceptionCheck() ? env->CallObjectMethod(window, get_decor) : nullptr;
        if (decor && !env->ExceptionCheck()) {
            jmethodID set_vis = env->GetMethodID(env->GetObjectClass(decor), "setSystemUiVisibility", "(I)V");
            if (set_vis && !env->ExceptionCheck()) env->CallVoidMethod(decor, set_vis, 0x1706);
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
}

std::mutex g_toast_m;
std::string g_toast_msg;

void show_toast_ui(JNIEnv* env, jobject activity, const std::string& msg) {
    if (!env || !activity || msg.empty()) return;
    jclass toast_cls = env->FindClass("android/widget/Toast");
    jmethodID make_text = toast_cls
                              ? env->GetStaticMethodID(toast_cls, "makeText",
                                                       "(Landroid/content/Context;Ljava/lang/CharSequence;I)Landroid/widget/Toast;")
                              : nullptr;
    jmethodID show_mid = toast_cls ? env->GetMethodID(toast_cls, "show", "()V") : nullptr;
    jstring jmsg = (make_text && show_mid && !env->ExceptionCheck()) ? env->NewStringUTF(msg.c_str()) : nullptr;
    jobject toast = (jmsg && !env->ExceptionCheck())
                        ? env->CallStaticObjectMethod(toast_cls, make_text, activity, jmsg, jint(0))
                        : nullptr;
    if (toast && !env->ExceptionCheck()) env->CallVoidMethod(toast, show_mid);
    if (toast) env->DeleteLocalRef(toast);
    if (jmsg) env->DeleteLocalRef(jmsg);
    if (toast_cls) env->DeleteLocalRef(toast_cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

jclass load_app_class(JNIEnv* env, jobject activity, const char* dotted_name) {
    if (!env || !activity || !dotted_name) return nullptr;
    jclass act_cls = env->GetObjectClass(activity);
    if (!act_cls || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    jmethodID get_cl = env->GetMethodID(act_cls, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject loader = (get_cl && !env->ExceptionCheck()) ? env->CallObjectMethod(activity, get_cl) : nullptr;
    jclass out_cls = nullptr;
    if (loader && !env->ExceptionCheck()) {
        jclass cl_cls = env->GetObjectClass(loader);
        jmethodID load_mid = cl_cls ? env->GetMethodID(cl_cls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        jstring jname = (load_mid && !env->ExceptionCheck()) ? env->NewStringUTF(dotted_name) : nullptr;
        if (jname && !env->ExceptionCheck()) {
            out_cls = static_cast<jclass>(env->CallObjectMethod(loader, load_mid, jname));
        }
        if (jname) env->DeleteLocalRef(jname);
        if (cl_cls) env->DeleteLocalRef(cl_cls);
    }
    if (loader) env->DeleteLocalRef(loader);
    env->DeleteLocalRef(act_cls);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (out_cls) env->DeleteLocalRef(out_cls);
        return nullptr;
    }
    return out_cls;
}

void play_achievement_sfx_ui(JNIEnv* env, jobject activity, int kind) {
    if (!env || !activity) return;
    jclass fb_cls = load_app_class(env, activity, "io.github.p5rrecomp.P5Feedback");
    if (!fb_cls) return;
    jmethodID mid = env->GetStaticMethodID(fb_cls, "playAchievementFromNative", "(Landroid/content/Context;I)V");
    if (mid && !env->ExceptionCheck()) {
        env->CallStaticVoidMethod(fb_cls, mid, activity, jint(kind));
    }
    env->DeleteLocalRef(fb_cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

std::atomic<float> g_qm_drag_x{0.f};
std::atomic<float> g_qm_release_vx{0.f};

jclass ensure_quick_menu_class(JNIEnv* env, jobject activity) {
    if (!env || !activity) return nullptr;
    jclass cls = load_app_class(env, activity, "io.github.p5rrecomp.QuickMenuOverlay");
    if (!cls) return nullptr;
    static bool s_qm_natives_registered = false;
    if (!s_qm_natives_registered) {
        static const JNINativeMethod kMethods[] = {
            {"nativeApplySetting", "(Ljava/lang/String;Ljava/lang/String;)V",
             reinterpret_cast<void*>(Java_io_github_p5rrecomp_QuickMenuOverlay_nativeApplySetting)},
            {"nativeGetTelemetry", "()Ljava/lang/String;",
             reinterpret_cast<void*>(Java_io_github_p5rrecomp_QuickMenuOverlay_nativeGetTelemetry)},
            {"nativeSaveAndExit", "()V",
             reinterpret_cast<void*>(Java_io_github_p5rrecomp_QuickMenuOverlay_nativeSaveAndExit)},
            {"nativeOnClosed", "()V",
             reinterpret_cast<void*>(Java_io_github_p5rrecomp_QuickMenuOverlay_nativeOnClosed)},
            {"nativeTakeScreenshot", "()V",
             reinterpret_cast<void*>(Java_io_github_p5rrecomp_QuickMenuOverlay_nativeTakeScreenshot)},
        };
        const jint rc = env->RegisterNatives(cls, kMethods, jint(sizeof(kMethods) / sizeof(kMethods[0])));
        if (rc == JNI_OK && !env->ExceptionCheck()) {
            s_qm_natives_registered = true;
            nx::log("quickmenu: registered %zu JNI native methods", sizeof(kMethods) / sizeof(kMethods[0]));
        } else {
            nx::log("quickmenu: RegisterNatives failed (rc=%d)", int(rc));
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
    return cls;
}

void install_edge_exclusion_ui(JNIEnv* env, jobject activity) {
    jclass cls = ensure_quick_menu_class(env, activity);
    if (!cls) return;
    jmethodID mid = env->GetStaticMethodID(cls, "installEdgeExclusion", "(Landroid/app/Activity;)V");
    if (mid && !env->ExceptionCheck()) {
        env->CallStaticVoidMethod(cls, mid, activity);
    }
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

void toggle_quick_menu_ui(JNIEnv* env, jobject activity) {
    jclass cls = ensure_quick_menu_class(env, activity);
    if (!cls) return;
    jmethodID mid = env->GetStaticMethodID(cls, "toggle", "(Landroid/app/Activity;Ljava/lang/String;)V");
    jstring jroot = (mid && !env->ExceptionCheck()) ? env->NewStringUTF(nx::plat::data_root().c_str()) : nullptr;
    if (mid && jroot && !env->ExceptionCheck()) {
        env->CallStaticVoidMethod(cls, mid, activity, jroot);
    }
    if (jroot) env->DeleteLocalRef(jroot);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

void quick_menu_drag_ui(JNIEnv* env, jobject activity, float x_px) {
    jclass cls = ensure_quick_menu_class(env, activity);
    if (!cls) return;
    jmethodID mid = env->GetStaticMethodID(cls, "onEdgeDrag", "(Landroid/app/Activity;Ljava/lang/String;F)V");
    jstring jroot = (mid && !env->ExceptionCheck()) ? env->NewStringUTF(nx::plat::data_root().c_str()) : nullptr;
    if (mid && jroot && !env->ExceptionCheck()) {
        env->CallStaticVoidMethod(cls, mid, activity, jroot, jfloat(x_px));
    }
    if (jroot) env->DeleteLocalRef(jroot);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

void quick_menu_release_ui(JNIEnv* env, jobject activity, float x_px, float vx_px_s) {
    jclass cls = ensure_quick_menu_class(env, activity);
    if (!cls) return;
    jmethodID mid = env->GetStaticMethodID(cls, "onEdgeRelease", "(Landroid/app/Activity;FF)V");
    if (mid && !env->ExceptionCheck()) {
        env->CallStaticVoidMethod(cls, mid, activity, jfloat(x_px), jfloat(vx_px_s));
    }
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

bool is_spanish_ui() {
    const std::string cfg = nx::plat::setting("language");
    if (cfg.rfind("es", 0) == 0) return true;
    if (cfg.rfind("en", 0) == 0) return false;
    return nx::plat::system_language().rfind("es", 0) == 0;
}

void maybe_show_first_run_peek_ui(JNIEnv* env, jobject activity) {
    jclass cls = ensure_quick_menu_class(env, activity);
    if (!cls) return;
    jmethodID mid = env->GetStaticMethodID(cls, "maybeShowFirstRunPeek", "(Landroid/app/Activity;Ljava/lang/String;)V");
    jstring jroot = (mid && !env->ExceptionCheck()) ? env->NewStringUTF(nx::plat::data_root().c_str()) : nullptr;
    if (mid && jroot && !env->ExceptionCheck()) {
        env->CallStaticVoidMethod(cls, mid, activity, jroot);
    }
    if (jroot) env->DeleteLocalRef(jroot);
    env->DeleteLocalRef(cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

std::atomic<bool> g_ctrl_toast_shown{false};
std::atomic<bool> g_initial_ctrl_checked{false};

void check_initial_controller_ui(JNIEnv* env) {
    if (!env || g_initial_ctrl_checked.exchange(true, std::memory_order_relaxed)) return;
    jclass dev_cls = env->FindClass("android/view/InputDevice");
    if (!dev_cls || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jmethodID get_ids = env->GetStaticMethodID(dev_cls, "getDeviceIds", "()[I");
    jmethodID get_dev = env->GetStaticMethodID(dev_cls, "getDevice", "(I)Landroid/view/InputDevice;");
    jmethodID get_src = env->GetMethodID(dev_cls, "getSources", "()I");
    jmethodID is_virt = env->GetMethodID(dev_cls, "isVirtual", "()Z");
    bool found = false;
    if (get_ids && get_dev && get_src && is_virt && !env->ExceptionCheck()) {
        auto ids = static_cast<jintArray>(env->CallStaticObjectMethod(dev_cls, get_ids));
        if (ids && !env->ExceptionCheck()) {
            const jsize n = env->GetArrayLength(ids);
            if (n > 0) {
                std::vector<jint> buf(static_cast<size_t>(n));
                env->GetIntArrayRegion(ids, 0, n, buf.data());
                for (jint id : buf) {
                    jobject dev = env->CallStaticObjectMethod(dev_cls, get_dev, id);
                    if (!dev || env->ExceptionCheck()) {
                        if (env->ExceptionCheck()) env->ExceptionClear();
                        continue;
                    }
                    const jboolean virt = env->CallBooleanMethod(dev, is_virt);
                    const jint srcs = env->CallIntMethod(dev, get_src);
                    env->DeleteLocalRef(dev);
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                        continue;
                    }
                    if (!virt && ((srcs & 0x00000401) == 0x00000401 || (srcs & 0x01000010) == 0x01000010)) {
                        found = true;
                        break;
                    }
                }
            }
            env->DeleteLocalRef(ids);
        }
    }
    env->DeleteLocalRef(dev_cls);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (found) nx::plat::maybe_show_controller_toast();
    else if (g_activity) maybe_show_first_run_peek_ui(env, g_activity->clazz);
}

int on_ui_request(int fd, int, void*) {
    bool do_immersive = false;
    bool do_toast = false;
    bool do_quick_menu = false;
    bool do_check_ctrl = false;
    bool do_qm_drag = false;
    bool do_qm_release = false;
    int sfx_mask = 0;
    char buf[16];
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == 1) do_immersive = true;
            else if (buf[i] == 2) do_toast = true;
            else if (buf[i] >= 3 && buf[i] <= 5) sfx_mask |= (1 << (buf[i] - 3));
            else if (buf[i] == 6) do_quick_menu = true;
            else if (buf[i] == 7) do_check_ctrl = true;
            else if (buf[i] == 8) do_qm_drag = true;
            else if (buf[i] == 9) do_qm_release = true;
        }
    }
    if (g_activity && do_immersive) {
        hide_system_bars(g_activity->env, g_activity->clazz);
        install_edge_exclusion_ui(g_activity->env, g_activity->clazz);
    }
    if (g_activity && do_check_ctrl) check_initial_controller_ui(g_activity->env);
    if (g_activity && do_toast) {
        std::string msg;
        {
            std::lock_guard lk(g_toast_m);
            msg = g_toast_msg;
        }
        show_toast_ui(g_activity->env, g_activity->clazz, msg);
    }
    if (g_activity && sfx_mask) {
        for (int k = 0; k < 3; k++) {
            if (sfx_mask & (1 << k)) play_achievement_sfx_ui(g_activity->env, g_activity->clazz, k);
        }
    }
    if (g_activity && do_quick_menu) toggle_quick_menu_ui(g_activity->env, g_activity->clazz);
    if (g_activity && do_qm_drag && !do_qm_release) {
        quick_menu_drag_ui(g_activity->env, g_activity->clazz, g_qm_drag_x.load(std::memory_order_relaxed));
    }
    if (g_activity && do_qm_release) {
        quick_menu_release_ui(g_activity->env, g_activity->clazz,
                              g_qm_drag_x.load(std::memory_order_relaxed),
                              g_qm_release_vx.load(std::memory_order_relaxed));
    }
    return 1;
}

void maybe_check_initial_controller() {
    if (g_initial_ctrl_checked.load(std::memory_order_relaxed)) return;
    char c = 7;
    if (g_ui_pipe[1] >= 0) (void)write(g_ui_pipe[1], &c, 1);
}

void request_immersive() {
    char c = 1;
    if (g_ui_pipe[1] >= 0) (void)write(g_ui_pipe[1], &c, 1);
}

}  // namespace

namespace nx::plat {
void show_toast(const char* msg) {
    if (!msg || !msg[0] || g_ui_pipe[1] < 0) return;
    {
        std::lock_guard lk(g_toast_m);
        g_toast_msg = msg;
    }
    char c = 2;
    (void)write(g_ui_pipe[1], &c, 1);
}

void play_achievement_sfx(int kind) {
    if (g_ui_pipe[1] < 0) return;
    const int k = std::clamp(kind, 0, 2);
    char c = char(3 + k);
    (void)write(g_ui_pipe[1], &c, 1);
}

void request_quick_menu() {
    char c = 6;
    if (g_ui_pipe[1] >= 0) (void)write(g_ui_pipe[1], &c, 1);
}

void request_quick_menu_drag(float x_px) {
    g_qm_drag_x.store(x_px, std::memory_order_relaxed);
    char c = 8;
    if (g_ui_pipe[1] >= 0) (void)write(g_ui_pipe[1], &c, 1);
}

void request_quick_menu_release(float x_px, float vx_px_s) {
    g_qm_drag_x.store(x_px, std::memory_order_relaxed);
    g_qm_release_vx.store(vx_px_s, std::memory_order_relaxed);
    char c = 9;
    if (g_ui_pipe[1] >= 0) (void)write(g_ui_pipe[1], &c, 1);
}

void maybe_show_controller_toast() {
    if (g_ctrl_toast_shown.exchange(true, std::memory_order_relaxed)) return;
    show_toast(is_spanish_ui()
                   ? "Mando conectado - Pulsa - y + juntos para el Menu Rapido"
                   : "Controller connected - Press - and + together for Quick Menu");
}

bool render_achievement_toast(const char* badge, const char* title, const char* subtitle,
                              uint32_t accent_rgba, bool is_thieves_den, int emblem_kind,
                              const char* icon_path, uint32_t max_w, uint32_t max_h,
                              std::vector<uint32_t>& out_pixels, uint32_t& out_w, uint32_t& out_h) {
    if (!g_activity || !g_activity->vm || !g_activity->clazz || !max_w || !max_h) return false;
    JNIEnv* env = nullptr;
    bool attached = false;
    jint st = g_activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (st == JNI_EDETACHED) {
        if (g_activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return false;
        attached = true;
    } else if (st != JNI_OK || !env) {
        return false;
    }

    bool ok = false;
    jclass views_cls = load_app_class(env, g_activity->clazz, "io.github.p5rrecomp.P5Views");
    if (views_cls) {
        jmethodID mid = env->GetStaticMethodID(
                views_cls, "renderToastPixels",
                "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IZILjava/lang/String;II)[I");
        if (mid && !env->ExceptionCheck()) {
            jstring jbadge = env->NewStringUTF(badge ? badge : "");
            jstring jtitle = env->NewStringUTF(title ? title : "");
            jstring jsub = env->NewStringUTF(subtitle ? subtitle : "");
            jstring jicon = env->NewStringUTF(icon_path ? icon_path : "");
            const uint32_t ar = (accent_rgba >> 24) & 0xFFu;
            const uint32_t ag = (accent_rgba >> 16) & 0xFFu;
            const uint32_t ab = (accent_rgba >> 8) & 0xFFu;
            const jint argb = static_cast<jint>(0xFF000000u | (ar << 16) | (ag << 8) | ab);
            jintArray arr = static_cast<jintArray>(env->CallStaticObjectMethod(
                    views_cls, mid, g_activity->clazz, jbadge, jtitle, jsub, argb,
                    jboolean(is_thieves_den ? JNI_TRUE : JNI_FALSE), jint(emblem_kind), jicon,
                    jint(max_w), jint(max_h)));
            if (arr && !env->ExceptionCheck()) {
                const jsize len = env->GetArrayLength(arr);
                if (len >= 2) {
                    jint hdr[2] = {};
                    env->GetIntArrayRegion(arr, 0, 2, hdr);
                    const uint32_t w = uint32_t(std::max(0, hdr[0]));
                    const uint32_t h = uint32_t(std::max(0, hdr[1]));
                    if (w >= 64u && w <= max_w && h >= 32u && h <= max_h &&
                        uint64_t(2) + uint64_t(w) * uint64_t(h) <= uint64_t(len)) {
                        out_pixels.resize(size_t(w) * size_t(h));
                        env->GetIntArrayRegion(arr, 2, jsize(w * h), reinterpret_cast<jint*>(out_pixels.data()));
                        out_w = w;
                        out_h = h;
                        ok = true;
                    }
                }
            }
            if (arr) env->DeleteLocalRef(arr);
            if (jicon) env->DeleteLocalRef(jicon);
            if (jsub) env->DeleteLocalRef(jsub);
            if (jtitle) env->DeleteLocalRef(jtitle);
            if (jbadge) env->DeleteLocalRef(jbadge);
        }
        env->DeleteLocalRef(views_cls);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (attached) g_activity->vm->DetachCurrentThread();
    return ok;
}

bool save_screenshot_png(const uint8_t* rgba, uint32_t width, uint32_t height) {
    if (!rgba || !width || !height || !g_activity || !g_activity->vm || !g_activity->clazz) return false;
    JNIEnv* env = nullptr;
    bool attached = false;
    jint st = g_activity->vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (st == JNI_EDETACHED) {
        if (g_activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return false;
        attached = true;
    } else if (st != JNI_OK || !env) {
        return false;
    }
    bool ok = false;
    jclass cls = load_app_class(env, g_activity->clazz, "io.github.p5rrecomp.ScreenshotHelper");
    if (cls) {
        jmethodID mid = env->GetStaticMethodID(cls, "savePng", "(Landroid/content/Context;[BII)Z");
        const jsize len = jsize(uint64_t(width) * uint64_t(height) * 4ull);
        jbyteArray arr = (mid && !env->ExceptionCheck()) ? env->NewByteArray(len) : nullptr;
        if (arr && !env->ExceptionCheck()) {
            env->SetByteArrayRegion(arr, 0, len, reinterpret_cast<const jbyte*>(rgba));
            ok = env->CallStaticBooleanMethod(cls, mid, g_activity->clazz, arr, jint(width), jint(height)) == JNI_TRUE;
        }
        if (arr) env->DeleteLocalRef(arr);
        env->DeleteLocalRef(cls);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        ok = false;
    }
    if (attached) g_activity->vm->DetachCurrentThread();
    if (ok) {
        nx::log("screenshot: saved %ux%u PNG to Pictures/Persona 5 Royal", width, height);
        show_toast(is_spanish_ui() ? "Captura guardada en Pictures/Persona 5 Royal"
                                   : "Screenshot saved to Pictures/Persona 5 Royal");
    } else {
        nx::log("screenshot: failed to save %ux%u PNG", width, height);
        show_toast(is_spanish_ui() ? "Error al guardar captura" : "Failed to save screenshot");
    }
    return ok;
}
}  // namespace nx::plat

// Frames presented so far, for the launcher's FPS counter (GameActivity.nativeFrames, in the game's own process).
extern "C" JNIEXPORT jlong JNICALL Java_io_github_belmantegu_wonderrecomp_GameActivity_nativeFrames(JNIEnv*, jclass) {
    return jlong(nx::g_frame.load());
}

extern "C" JNIEXPORT void ANativeActivity_onCreate(ANativeActivity* activity, void* saved, size_t size) {
    g_activity = activity;
    if (activity->internalDataPath) nx::plat::g_internal_dir = activity->internalDataPath;
    if (g_ui_pipe[0] < 0 && pipe2(g_ui_pipe, O_NONBLOCK | O_CLOEXEC) == 0)
        ALooper_addFd(ALooper_forThread(), g_ui_pipe[0], ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, on_ui_request, nullptr);
    glue_ANativeActivity_onCreate(activity, saved, size);
}

// ---- vibration (plat::rumble) ---------------------------------------------------------------------------------
// The game sends its motors' strength as often as it likes; it holds until the game sends another, as on a Switch. A
// thread of our own turns it into Vibrator calls: a 200 ms one-shot at that strength, renewed every 100 ms while it
// holds or as soon as it changes, cancelled when it drops to 0 or the app goes to the background. The thread sleeps
// until the strength changes while the motor is off. The motor: the controller the player last pressed a button on
// when it is an external one with motors of its own (Android 12+, InputDevice.getVibratorManager), else the device's
// own (a handheld's, or the phone's). Android is told it is a game's vibration (media vibration), not touch feedback,
// which players often turn off. Strength in percent: NX_VIBRATION=<0..100> in config.txt (default 100; 0: off). The
// game's amplitudes (HD rumble, mostly 0.1..0.6) are taken as their square root, as a Switch controller's resonant
// motor feels stronger than a phone's at the same value.

namespace {

std::mutex g_rumble_m;
std::condition_variable g_rumble_cv;
float g_rumble = 0.0f;         // the strength the game sent last (under g_rumble_m)
bool g_rumble_changed = false;  // since the thread last looked (under g_rumble_m)
uint32_t g_touch_haptic_ms = 0;
int g_touch_haptic_amp = 0;
uint64_t g_touch_haptic_seq = 0;
std::atomic<int32_t> g_controller{-1};  // the input device of the last gamepad input
std::atomic<int> g_rumble_pct{-1};

int rumble_percent() {
    int v = g_rumble_pct.load(std::memory_order_relaxed);
    if (v >= 0) return v;
    const char* e = std::getenv("NX_VIBRATION");
    v = e ? std::clamp(std::atoi(e), 0, 100) : 0;
    g_rumble_pct.store(v, std::memory_order_relaxed);
    return v;
}

// The Java side of the motors. Classes and methods that the device's Android version lacks stay null.
struct Vibration {
    JNIEnv* env = nullptr;
    int sdk = 0;
    jobject system = nullptr;     // Vibrator, the device's own (global ref)
    bool system_amplitude = false;
    jobject attributes = nullptr;  // VibrationAttributes USAGE_MEDIA (Android 11+, global ref)
    jobject audio_attributes = nullptr;  // AudioAttributes USAGE_GAME (before Android 13, global ref)
    jclass effect_class = nullptr, combined_class = nullptr;
    jmethodID one_shot = nullptr, parallel = nullptr;
    jmethodID vibrate_attrs = nullptr, vibrate_audio = nullptr, cancel = nullptr;  // Vibrator
    jmethodID manager_vibrate = nullptr, manager_cancel = nullptr;                 // VibratorManager
    // The controller's motors: its VibratorManager (global ref), null when the device's own are used.
    jobject controller = nullptr;
    int32_t controller_id = -1;
    bool controller_amplitude = false;

    bool failed() {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionClear();
        return true;
    }
    jclass find(const char* name) {
        jclass c = env->FindClass(name);
        if (failed() || !c) return nullptr;
        jclass g = static_cast<jclass>(env->NewGlobalRef(c));
        env->DeleteLocalRef(c);
        return g;
    }
    jmethodID method(jclass c, const char* name, const char* sig) {
        jmethodID m = c ? env->GetMethodID(c, name, sig) : nullptr;
        return failed() ? nullptr : m;
    }
    jobject global(jobject o) {
        jobject g = o ? env->NewGlobalRef(o) : nullptr;
        if (o) env->DeleteLocalRef(o);
        return g;
    }

    bool init() {
        sdk = android_get_device_api_level();
        jobject act = g_activity->clazz;
        jclass act_class = env->GetObjectClass(act);
        jmethodID get_service = method(act_class, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
        env->DeleteLocalRef(act_class);
        jstring name = env->NewStringUTF("vibrator");
        jobject vib = get_service ? env->CallObjectMethod(act, get_service, name) : nullptr;
        env->DeleteLocalRef(name);
        if (failed()) vib = nullptr;
        system = global(vib);
        jclass vc = find("android/os/Vibrator");
        effect_class = find("android/os/VibrationEffect");
        one_shot = effect_class ? env->GetStaticMethodID(effect_class, "createOneShot", "(JI)Landroid/os/VibrationEffect;")
                                : nullptr;
        if (failed()) one_shot = nullptr;
        cancel = method(vc, "cancel", "()V");
        if (sdk >= 30) {  // VibrationAttributes.Builder().setUsage(USAGE_MEDIA).build()
            jclass bc = find("android/os/VibrationAttributes$Builder");
            jmethodID ctor = method(bc, "<init>", "()V");
            jmethodID set_usage = method(bc, "setUsage", "(I)Landroid/os/VibrationAttributes$Builder;");
            jmethodID build = method(bc, "build", "()Landroid/os/VibrationAttributes;");
            if (ctor && set_usage && build) {
                jobject b = env->NewObject(bc, ctor);
                jobject b2 = b && !failed() ? env->CallObjectMethod(b, set_usage, jint(19)) : nullptr;  // USAGE_MEDIA
                jobject a = b2 && !failed() ? env->CallObjectMethod(b2, build) : nullptr;
                if (failed()) a = nullptr;
                attributes = global(a);
                if (b2) env->DeleteLocalRef(b2);
                if (b) env->DeleteLocalRef(b);
            }
            if (bc) env->DeleteGlobalRef(bc);
        }
        if (sdk >= 33 && attributes)
            vibrate_attrs = method(vc, "vibrate", "(Landroid/os/VibrationEffect;Landroid/os/VibrationAttributes;)V");
        if (!vibrate_attrs) {  // AudioAttributes.Builder().setUsage(USAGE_GAME).build()
            jclass bc = find("android/media/AudioAttributes$Builder");
            jmethodID ctor = method(bc, "<init>", "()V");
            jmethodID set_usage = method(bc, "setUsage", "(I)Landroid/media/AudioAttributes$Builder;");
            jmethodID build = method(bc, "build", "()Landroid/media/AudioAttributes;");
            if (ctor && set_usage && build) {
                jobject b = env->NewObject(bc, ctor);
                jobject b2 = b && !failed() ? env->CallObjectMethod(b, set_usage, jint(14)) : nullptr;  // USAGE_GAME
                jobject a = b2 && !failed() ? env->CallObjectMethod(b2, build) : nullptr;
                if (failed()) a = nullptr;
                audio_attributes = global(a);
                if (b2) env->DeleteLocalRef(b2);
                if (b) env->DeleteLocalRef(b);
            }
            if (bc) env->DeleteGlobalRef(bc);
            vibrate_audio = method(vc, "vibrate", "(Landroid/os/VibrationEffect;Landroid/media/AudioAttributes;)V");
        }
        if (system && vc) {
            jmethodID has = method(vc, "hasVibrator", "()Z");
            if (!has || !env->CallBooleanMethod(system, has) || failed()) {
                env->DeleteGlobalRef(system);
                system = nullptr;
            }
        }
        if (system) system_amplitude = amplitude_control(system);
        if (sdk >= 31 && attributes) {
            combined_class = find("android/os/CombinedVibration");
            parallel = combined_class ? env->GetStaticMethodID(combined_class, "createParallel",
                                                               "(Landroid/os/VibrationEffect;)Landroid/os/CombinedVibration;")
                                      : nullptr;
            if (failed()) parallel = nullptr;
            jclass mc = find("android/os/VibratorManager");
            manager_vibrate = method(mc, "vibrate", "(Landroid/os/CombinedVibration;Landroid/os/VibrationAttributes;)V");
            manager_cancel = method(mc, "cancel", "()V");
            if (mc) env->DeleteGlobalRef(mc);
        }
        if (vc) env->DeleteGlobalRef(vc);
        const bool can_system = system && cancel && (vibrate_attrs || (vibrate_audio && audio_attributes));
        if (!can_system) {
            if (system) env->DeleteGlobalRef(system);
            system = nullptr;
        }
        nx::log("vibration: %s, strength %d%%%s",
                system ? (system_amplitude ? "the device's vibrator (amplitude control)" : "the device's vibrator (on/off only)")
                       : "no vibrator on this device",
                rumble_percent(), manager_vibrate && parallel ? "; external controllers' own motors when they have some" : "");
        return one_shot && (system || (manager_vibrate && parallel));
    }

    bool amplitude_control(jobject vibrator) {
        jclass c = env->GetObjectClass(vibrator);
        jmethodID m = method(c, "hasAmplitudeControl", "()Z");
        env->DeleteLocalRef(c);
        const bool on = m && env->CallBooleanMethod(vibrator, m);
        return !failed() && on;
    }

    // The controller `id`'s VibratorManager, when it is an external controller with motors (Android 12+).
    void pick_controller(int32_t id) {
        if (id == controller_id) return;
        stop();
        if (controller) env->DeleteGlobalRef(controller), controller = nullptr;
        controller_id = id;
        if (id < 0 || !manager_vibrate || !manager_cancel || !parallel) return;
        jclass ic = env->FindClass("android/view/InputDevice");
        if (failed() || !ic) return;
        jmethodID get_device = env->GetStaticMethodID(ic, "getDevice", "(I)Landroid/view/InputDevice;");
        jmethodID is_external = failed() ? nullptr : env->GetMethodID(ic, "isExternal", "()Z");
        jmethodID get_manager = failed() ? nullptr : env->GetMethodID(ic, "getVibratorManager", "()Landroid/os/VibratorManager;");
        jmethodID get_name = failed() ? nullptr : env->GetMethodID(ic, "getName", "()Ljava/lang/String;");
        if (failed() || !get_device || !is_external || !get_manager || !get_name) {
            env->DeleteLocalRef(ic);
            return;
        }
        jobject dev = env->CallStaticObjectMethod(ic, get_device, jint(id));
        if (failed()) dev = nullptr;
        jobject mgr = dev && env->CallBooleanMethod(dev, is_external) && !failed() ? env->CallObjectMethod(dev, get_manager)
                                                                                 : nullptr;
        if (failed()) mgr = nullptr;
        if (mgr) {
            jclass mc = env->GetObjectClass(mgr);
            jmethodID ids = method(mc, "getVibratorIds", "()[I");
            jmethodID def = method(mc, "getDefaultVibrator", "()Landroid/os/Vibrator;");
            env->DeleteLocalRef(mc);
            jintArray arr = ids ? static_cast<jintArray>(env->CallObjectMethod(mgr, ids)) : nullptr;
            if (failed()) arr = nullptr;
            const jsize motors = arr ? env->GetArrayLength(arr) : 0;
            if (arr) env->DeleteLocalRef(arr);
            if (motors > 0) {
                jobject v = def ? env->CallObjectMethod(mgr, def) : nullptr;
                if (failed()) v = nullptr;
                controller_amplitude = v && amplitude_control(v);
                if (v) env->DeleteLocalRef(v);
                controller = global(mgr), mgr = nullptr;
                jstring n = static_cast<jstring>(env->CallObjectMethod(dev, get_name));
                const char* name = n && !failed() ? env->GetStringUTFChars(n, nullptr) : nullptr;
                nx::log("vibration: controller \"%s\", %d motor%s, %s", name ? name : "?", int(motors), motors == 1 ? "" : "s",
                        controller_amplitude ? "amplitude control" : "on/off only");
                if (name) env->ReleaseStringUTFChars(n, name);
                if (n) env->DeleteLocalRef(n);
            }
            if (mgr) env->DeleteLocalRef(mgr);
        }
        if (dev) env->DeleteLocalRef(dev);
        env->DeleteLocalRef(ic);
    }

    bool amplitude() const { return controller ? controller_amplitude : system_amplitude; }

    void vibrate(int amp) {  // amp 1..255, or -1 (VibrationEffect.DEFAULT_AMPLITUDE)
        jobject effect = env->CallStaticObjectMethod(effect_class, one_shot, jlong(200), jint(amp));
        if (failed() || !effect) return;
        if (controller) {
            jobject combined = env->CallStaticObjectMethod(combined_class, parallel, effect);
            if (!failed() && combined) env->CallVoidMethod(controller, manager_vibrate, combined, attributes), failed();
            if (combined) env->DeleteLocalRef(combined);
        } else if (system) {
            if (vibrate_attrs)
                env->CallVoidMethod(system, vibrate_attrs, effect, attributes);
            else
                env->CallVoidMethod(system, vibrate_audio, effect, audio_attributes);
            failed();
        }
        env->DeleteLocalRef(effect);
    }

    void vibrate_system_oneshot(uint32_t ms, int amp) {
        if (!system || !effect_class || !one_shot) return;
        const int eff_amp = system_amplitude ? std::clamp(amp, 1, 255) : -1;
        jobject effect = env->CallStaticObjectMethod(effect_class, one_shot, jlong(ms), jint(eff_amp));
        if (failed() || !effect) return;
        if (vibrate_attrs)
            env->CallVoidMethod(system, vibrate_attrs, effect, attributes);
        else if (vibrate_audio && audio_attributes)
            env->CallVoidMethod(system, vibrate_audio, effect, audio_attributes);
        failed();
        env->DeleteLocalRef(effect);
    }

    void stop() {
        if (controller)
            env->CallVoidMethod(controller, manager_cancel), failed();
        else if (system)
            env->CallVoidMethod(system, cancel), failed();
    }
};

void rumble_thread(void*) {
    nx::plat::set_thread_name("rumble");
    Vibration v;
    if (!g_activity || g_activity->vm->AttachCurrentThread(&v.env, nullptr) != JNI_OK) return;
    if (!v.init()) {
        g_activity->vm->DetachCurrentThread();
        return;
    }
    int last = 0;
    uint64_t renew = 0;
    uint64_t last_touch_seq = 0;
    std::unique_lock lk(g_rumble_m);
    for (;;) {
        if (last == 0)
            g_rumble_cv.wait(lk, [&] { return g_rumble_changed || g_touch_haptic_seq != last_touch_seq; });
        else
            g_rumble_cv.wait_for(lk, std::chrono::milliseconds(100),
                                 [&] { return g_rumble_changed || g_touch_haptic_seq != last_touch_seq; });
        const bool rumble_dirty = g_rumble_changed;
        g_rumble_changed = false;
        float s = g_rumble;
        const bool do_touch = (g_touch_haptic_seq != last_touch_seq);
        const uint32_t t_ms = g_touch_haptic_ms;
        const int t_amp = g_touch_haptic_amp;
        last_touch_seq = g_touch_haptic_seq;
        lk.unlock();
        const uint64_t now = nx::plat::monotonic_ns();
        const bool minimized = nx::plat::window_minimized();
        if (rumble_percent() > 0 && (rumble_dirty || last != 0)) {
            if (minimized) s = 0.0f;
            const int32_t id = g_controller.load();
            if (id != v.controller_id) v.pick_controller(id), last = 0;  // pick_controller stopped the old motors
            int amp = 0;
            if (s >= 0.02f)
                amp = v.amplitude() ? std::clamp(int(std::lround(std::sqrt(s) * float(rumble_percent()) * 2.55f)), 1, 255)
                                    : -1;  // VibrationEffect.DEFAULT_AMPLITUDE
            if (amp == 0) {
                if (last) v.stop();
                last = 0;
            } else if ((amp != last && (std::abs(amp - last) >= 16 || last == 0)) || now >= renew) {
                v.vibrate(amp);
                last = amp, renew = now + 100'000'000ull;
            }
        }
        if (do_touch && last == 0 && !minimized && t_ms > 0) {
            v.vibrate_system_oneshot(t_ms, t_amp);
        }
        lk.lock();
    }
}

void ensure_rumble_thread() {
    static std::once_flag started;
    std::call_once(started, [] { nx::plat::start_thread(rumble_thread, nullptr, 256u << 10); });
}

}  // namespace

void nx::plat::note_controller(int32_t device_id) { g_controller.store(device_id, std::memory_order_relaxed); }

void nx::plat::rumble(float strength) {
    if (rumble_percent() == 0) return;
    {
        std::lock_guard lk(g_rumble_m);
        if (strength == g_rumble) return;
        g_rumble = strength;
        g_rumble_changed = true;
    }
    g_rumble_cv.notify_one();
    if (strength > 0.0f) ensure_rumble_thread();
}

void nx::plat::touch_haptic(uint32_t ms, int amp) {
    if (ms == 0 || amp <= 0) return;
    static std::atomic<uint64_t> s_last_ns{0};
    const uint64_t now = nx::plat::monotonic_ns();
    uint64_t prev = s_last_ns.load(std::memory_order_relaxed);
    if (now < prev + 30'000'000ull) return;
    if (!s_last_ns.compare_exchange_strong(prev, now, std::memory_order_relaxed)) return;
    {
        std::lock_guard lk(g_rumble_m);
        g_touch_haptic_ms = ms;
        g_touch_haptic_amp = amp;
        g_touch_haptic_seq++;
    }
    g_rumble_cv.notify_one();
    ensure_rumble_thread();
}

namespace {

struct MotionShared {
    std::mutex m;
    std::condition_variable cv;
    uint64_t last_req_ns = 0;
    bool active = false;
    bool has_gyro = false;
    float sum_gx = 0.0f, sum_gy = 0.0f, sum_gz = 0.0f;
    int gyro_samples = 0;
    float last_gx = 0.0f, last_gy = 0.0f, last_gz = 0.0f;
    float peak_ax = 0.0f, peak_ay = 0.0f, peak_az = -1.0f;
    float peak_acc_sq = 0.0f;
    float last_ax = 0.0f, last_ay = 0.0f, last_az = -1.0f;
};

MotionShared g_motion;

std::string query_package_name(JNIEnv* env, jobject act) {
    if (!env || !act) return nx::game::kInfo.android_package;
    std::string pkg = nx::game::kInfo.android_package;
    jclass actc = env->GetObjectClass(act);
    if (actc && !env->ExceptionCheck()) {
        jmethodID get_pkg = env->GetMethodID(actc, "getPackageName", "()Ljava/lang/String;");
        if (get_pkg && !env->ExceptionCheck()) {
            auto jpkg = static_cast<jstring>(env->CallObjectMethod(act, get_pkg));
            if (jpkg && !env->ExceptionCheck()) {
                const char* chars = env->GetStringUTFChars(jpkg, nullptr);
                if (chars && *chars) pkg = chars;
                if (chars) env->ReleaseStringUTFChars(jpkg, chars);
                env->DeleteLocalRef(jpkg);
            }
        }
        env->DeleteLocalRef(actc);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    return pkg;
}

int query_display_rotation(JNIEnv* env, jobject act) {
    if (!env || !act) return 1;  // default ROTATION_90 (standard landscape)
    int rot = 1;
    bool got = false;
    jclass actc = env->GetObjectClass(act);
    if (actc && !env->ExceptionCheck()) {
        jobject display = nullptr;
        if (android_get_device_api_level() >= 30) {
            jmethodID get_disp = env->GetMethodID(actc, "getDisplay", "()Landroid/view/Display;");
            if (get_disp && !env->ExceptionCheck()) {
                display = env->CallObjectMethod(act, get_disp);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    display = nullptr;
                }
            }
        }
        if (!display) {
            jmethodID get_wm = env->GetMethodID(actc, "getWindowManager", "()Landroid/view/WindowManager;");
            if (get_wm && !env->ExceptionCheck()) {
                jobject wm = env->CallObjectMethod(act, get_wm);
                if (wm && !env->ExceptionCheck()) {
                    jclass wmc = env->GetObjectClass(wm);
                    if (wmc && !env->ExceptionCheck()) {
                        jmethodID def_disp = env->GetMethodID(wmc, "getDefaultDisplay", "()Landroid/view/Display;");
                        if (def_disp && !env->ExceptionCheck()) {
                            display = env->CallObjectMethod(wm, def_disp);
                            if (env->ExceptionCheck()) {
                                env->ExceptionClear();
                                display = nullptr;
                            }
                        }
                        env->DeleteLocalRef(wmc);
                    }
                    env->DeleteLocalRef(wm);
                }
            }
        }
        if (display) {
            jclass dc = env->GetObjectClass(display);
            if (dc && !env->ExceptionCheck()) {
                jmethodID get_rot = env->GetMethodID(dc, "getRotation", "()I");
                if (get_rot && !env->ExceptionCheck()) {
                    jint r = env->CallIntMethod(display, get_rot);
                    if (!env->ExceptionCheck() && r >= 0 && r <= 3) {
                        rot = int(r);
                        got = true;
                    }
                }
                env->DeleteLocalRef(dc);
            }
            env->DeleteLocalRef(display);
        }
        env->DeleteLocalRef(actc);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    return got ? rot : 1;
}

void remap_to_screen(int rot, float dx, float dy, float dz, float& sx, float& sy, float& sz) {
    switch (rot) {
        case 0:  sx = dx;  sy = dy;  sz = dz; break;
        case 1:  sx = -dy; sy = dx;  sz = dz; break;  // ROTATION_90
        case 2:  sx = -dx; sy = -dy; sz = dz; break;  // ROTATION_180
        case 3:  sx = dy;  sy = -dx; sz = dz; break;  // ROTATION_270
        default: sx = -dy; sy = dx;  sz = dz; break;
    }
}

void motion_thread(void*) {
    nx::plat::set_thread_name("p5r-motion");
    JNIEnv* env = nullptr;
    bool attached = false;
    std::string pkg = nx::game::kInfo.android_package;
    if (g_activity && g_activity->vm) {
        if (g_activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env) {
            attached = true;
            pkg = query_package_name(env, g_activity->clazz);
        }
    }
    ASensorManager* sm = ASensorManager_getInstanceForPackage(pkg.c_str());
    if (!sm) sm = ASensorManager_getInstanceForPackage(nullptr);
    const ASensor* gyro = sm ? ASensorManager_getDefaultSensor(sm, ASENSOR_TYPE_GYROSCOPE) : nullptr;
    const ASensor* accel = sm ? ASensorManager_getDefaultSensor(sm, ASENSOR_TYPE_ACCELEROMETER) : nullptr;
    if (!sm || !gyro) {
        static std::once_flag once_no_gyro;
        std::call_once(once_no_gyro, [] {
            nx::log("motion: no hardware gyroscope available; using stick fallback");
        });
        if (attached) g_activity->vm->DetachCurrentThread();
        return;
    }
    ALooper* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
    ASensorEventQueue* q = looper ? ASensorManager_createEventQueue(sm, looper, 1, nullptr, nullptr) : nullptr;
    if (!q) {
        nx::log("motion: failed to create ASensorEventQueue; using stick fallback");
        if (attached) g_activity->vm->DetachCurrentThread();
        return;
    }

    constexpr float kGravity = 9.80665f;
    constexpr float kInvTwoPi = 1.0f / 6.283185307f;
    constexpr float kDeadzoneRad = 0.015f;
    constexpr uint64_t kIdleTimeoutNs = 500'000'000ull;

    bool sensors_enabled = false;
    uint64_t last_disable_ns = 0;
    uint64_t last_rot_ns = 0;
    int rot = 1;
    float up_x = 0.0f, up_y = 0.7071f, up_z = 0.7071f;
    bool logged_enable = false;

    auto is_idle = [] {
        const uint64_t req = g_motion.last_req_ns;
        const uint64_t now = nx::plat::monotonic_ns();
        return nx::plat::window_minimized() || req == 0 || (now >= req && now - req >= kIdleTimeoutNs);
    };

    auto enable_sensor = [&](const ASensor* s) {
        if (!s) return;
        ASensorEventQueue_enableSensor(q, s);
        const int min_delay = ASensor_getMinDelay(s);
        const int rate_us = min_delay > 0 ? std::max(10000, min_delay) : 10000;
        ASensorEventQueue_setEventRate(q, s, rate_us);
    };

    for (;;) {
        {
            std::unique_lock lk(g_motion.m);
            if (is_idle()) {
                if (sensors_enabled) {
                    ASensorEventQueue_disableSensor(q, gyro);
                    if (accel) ASensorEventQueue_disableSensor(q, accel);
                    sensors_enabled = false;
                    last_disable_ns = nx::plat::monotonic_ns();
                    g_motion.active = false;
                    g_motion.sum_gx = g_motion.sum_gy = g_motion.sum_gz = 0.0f;
                    g_motion.gyro_samples = 0;
                    g_motion.last_gx = g_motion.last_gy = g_motion.last_gz = 0.0f;
                    g_motion.peak_acc_sq = 0.0f;
                }
                g_motion.cv.wait(lk, [&] { return !is_idle(); });
            }
            g_motion.active = true;
        }

        const uint64_t now = nx::plat::monotonic_ns();
        if (!sensors_enabled) {
            if (last_disable_ns == 0 || now - last_disable_ns > 2'000'000'000ull) {
                up_x = 0.0f;
                up_y = 0.7071f;
                up_z = 0.7071f;
            }
            if (attached && g_activity && g_activity->clazz) {
                rot = query_display_rotation(env, g_activity->clazz);
                last_rot_ns = now;
            }
            enable_sensor(gyro);
            enable_sensor(accel);
            sensors_enabled = true;
            if (!logged_enable) {
                nx::log("motion: Android gyroscope enabled (rot=%d)", rot);
                logged_enable = true;
            }
        } else if (attached && g_activity && g_activity->clazz && now - last_rot_ns >= 250'000'000ull) {
            rot = query_display_rotation(env, g_activity->clazz);
            last_rot_ns = now;
        }

        ALooper_pollOnce(20, nullptr, nullptr, nullptr);
        ASensorEvent ev[16];
        ssize_t n = 0;
        while ((n = ASensorEventQueue_getEvents(q, ev, 16)) > 0) {
            std::lock_guard lk(g_motion.m);
            for (ssize_t i = 0; i < n; i++) {
                float sx = 0.0f, sy = 0.0f, sz = 0.0f;
                if (ev[i].type == ASENSOR_TYPE_ACCELEROMETER) {
                    remap_to_screen(rot, ev[i].acceleration.x, ev[i].acceleration.y, ev[i].acceleration.z,
                                    sx, sy, sz);
                    const float gx = sx / kGravity;
                    const float gy = sy / kGravity;
                    const float gz = sz / kGravity;
                    const float mag_sq = gx * gx + gy * gy + gz * gz;
                    const float mag = std::sqrt(mag_sq);
                    if (mag > 0.5f && mag < 1.5f) {
                        const float nx_ = up_x * 0.92f + (gx / mag) * 0.08f;
                        const float ny_ = up_y * 0.92f + (gy / mag) * 0.08f;
                        const float nz_ = up_z * 0.92f + (gz / mag) * 0.08f;
                        const float norm = std::sqrt(nx_ * nx_ + ny_ * ny_ + nz_ * nz_);
                        if (norm > 1e-4f) {
                            up_x = nx_ / norm;
                            up_y = ny_ / norm;
                            up_z = nz_ / norm;
                        }
                    }
                    const float sw_ax = gx;
                    const float sw_ay = -gy;
                    const float sw_az = -gz;
                    g_motion.last_ax = sw_ax;
                    g_motion.last_ay = sw_ay;
                    g_motion.last_az = sw_az;
                    if (mag_sq >= g_motion.peak_acc_sq) {
                        g_motion.peak_acc_sq = mag_sq;
                        g_motion.peak_ax = sw_ax;
                        g_motion.peak_ay = sw_ay;
                        g_motion.peak_az = sw_az;
                    }
                } else if (ev[i].type == ASENSOR_TYPE_GYROSCOPE) {
                    remap_to_screen(rot, ev[i].vector.x, ev[i].vector.y, ev[i].vector.z, sx, sy, sz);
                    float pitch_rad = sx;
                    float yaw_rad = sx * up_x + sy * up_y + sz * up_z;
                    float fwd_y = up_z;
                    float fwd_z = -up_y;
                    const float fwd_len = std::hypot(fwd_y, fwd_z);
                    if (fwd_len >= 0.05f) {
                        fwd_y /= fwd_len;
                        fwd_z /= fwd_len;
                    } else {
                        fwd_y = 0.7071f;
                        fwd_z = -0.7071f;
                    }
                    float roll_rad = sy * fwd_y + sz * fwd_z;
                    if (std::fabs(pitch_rad) < kDeadzoneRad) pitch_rad = 0.0f;
                    if (std::fabs(yaw_rad) < kDeadzoneRad) yaw_rad = 0.0f;
                    if (std::fabs(roll_rad) < kDeadzoneRad) roll_rad = 0.0f;

                    const float sw_gx = pitch_rad * kInvTwoPi;
                    const float sw_gy = roll_rad * kInvTwoPi;
                    const float sw_gz = yaw_rad * kInvTwoPi;
                    g_motion.sum_gx += sw_gx;
                    g_motion.sum_gy += sw_gy;
                    g_motion.sum_gz += sw_gz;
                    g_motion.gyro_samples++;
                    g_motion.last_gx = sw_gx;
                    g_motion.last_gy = sw_gy;
                    g_motion.last_gz = sw_gz;
                    g_motion.has_gyro = true;
                }
            }
        }
    }
}

void ensure_motion_thread() {
    static std::once_flag started;
    std::call_once(started, [] { nx::plat::start_thread(motion_thread, nullptr, 256u << 10); });
}

}  // namespace

void nx::plat::read_motion(MotionState& m) {
    bool wake = false;
    {
        std::lock_guard lk(g_motion.m);
        g_motion.last_req_ns = nx::plat::monotonic_ns();
        wake = !g_motion.active;
        if (g_motion.has_gyro) {
            m.valid = true;
            if (g_motion.gyro_samples > 0) {
                const float inv = 1.0f / float(g_motion.gyro_samples);
                m.gyro_x = g_motion.sum_gx * inv;
                m.gyro_y = g_motion.sum_gy * inv;
                m.gyro_z = g_motion.sum_gz * inv;
                g_motion.sum_gx = g_motion.sum_gy = g_motion.sum_gz = 0.0f;
                g_motion.gyro_samples = 0;
            } else {
                m.gyro_x = g_motion.last_gx;
                m.gyro_y = g_motion.last_gy;
                m.gyro_z = g_motion.last_gz;
            }
            if (g_motion.peak_acc_sq > 0.0f) {
                m.acc_x = g_motion.peak_ax;
                m.acc_y = g_motion.peak_ay;
                m.acc_z = g_motion.peak_az;
                g_motion.peak_acc_sq = 0.0f;
            } else {
                m.acc_x = g_motion.last_ax;
                m.acc_y = g_motion.last_ay;
                m.acc_z = g_motion.last_az;
            }
        } else {
            m = {};
        }
    }
    ensure_motion_thread();
    if (wake) g_motion.cv.notify_one();
}

namespace {

// Lock-free 64-bit packed snapshot written once per second by metrics_thread and read by the present pass:
//   [0..11]  temp_tenths  (0 = N/A, else 0.1 C)
//   [12..23] power_tenths (0 = N/A, else 0.1 W)
//   [24..31] battery_pct  (255 = N/A, else 0..100)
//   [32..47] ram_mb       (0 = N/A, else MiB)
//   [48]     charging
//   [49]     valid
std::atomic<uint64_t> g_metrics_packed{uint64_t(255) << 24};

uint32_t read_self_rss_mb() {
    FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) return 0;
    unsigned long long size_p = 0, rss_p = 0;
    const int n = std::fscanf(f, "%llu %llu", &size_p, &rss_p);
    std::fclose(f);
    if (n != 2 || rss_p == 0) return 0;
    static const long page_sz = sysconf(_SC_PAGESIZE);
    const uint64_t bytes = uint64_t(rss_p) * uint64_t(page_sz > 0 ? page_sz : 4096);
    const uint64_t mb = bytes >> 20;
    return uint32_t(std::min<uint64_t>(mb, 65535));
}

void metrics_thread(void*) {
    nx::plat::set_thread_name("metrics");
    nx::plat::pin_current_thread_to_little_cores("metrics");
    nx::plat::set_thread_priority(10);

    ANativeActivity* activity = g_activity ? g_activity : (nx::plat::g_app ? nx::plat::g_app->activity : nullptr);
    JNIEnv* env = nullptr;
    if (!activity || !activity->vm || activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
        for (;;) {
            const uint32_t ram = read_self_rss_mb();
            const uint64_t packed = (uint64_t(255) << 24) | (uint64_t(ram) << 32) | (1ull << 49);
            g_metrics_packed.store(packed, std::memory_order_relaxed);
            nx::plat::sleep_ns(1'000'000'000ull);
        }
    }

    auto clear_exc = [env]() -> bool {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionClear();
        return true;
    };
    auto to_global = [env](jobject o) -> jobject {
        jobject g = o ? env->NewGlobalRef(o) : nullptr;
        if (o) env->DeleteLocalRef(o);
        return g;
    };

    jobject act = activity->clazz;
    jclass act_cls = env->GetObjectClass(act);
    jmethodID get_service = act_cls ? env->GetMethodID(act_cls, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;") : nullptr;
    clear_exc();
    jmethodID reg_recv = act_cls ? env->GetMethodID(act_cls, "registerReceiver",
                                                    "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;")
                                 : nullptr;
    clear_exc();
    if (act_cls) env->DeleteLocalRef(act_cls);

    // BatteryManager service (for BATTERY_PROPERTY_CURRENT_NOW and BATTERY_PROPERTY_CAPACITY).
    jobject bm = nullptr;
    jmethodID bm_get_long = nullptr;
    if (get_service) {
        jstring s_bm = env->NewStringUTF("batterymanager");
        jobject o = env->CallObjectMethod(act, get_service, s_bm);
        env->DeleteLocalRef(s_bm);
        if (clear_exc()) o = nullptr;
        bm = to_global(o);
        if (bm) {
            jclass bm_cls = env->GetObjectClass(bm);
            bm_get_long = bm_cls ? env->GetMethodID(bm_cls, "getLongProperty", "(I)J") : nullptr;
            clear_exc();
            if (bm_cls) env->DeleteLocalRef(bm_cls);
        }
    }

    // IntentFilter("android.intent.action.BATTERY_CHANGED") for sticky battery broadcasts.
    jobject filter = nullptr;
    jmethodID get_int_extra = nullptr;
    if (reg_recv) {
        jclass if_cls = env->FindClass("android/content/IntentFilter");
        if (!clear_exc() && if_cls) {
            jmethodID ctor = env->GetMethodID(if_cls, "<init>", "(Ljava/lang/String;)V");
            if (!clear_exc() && ctor) {
                jstring action = env->NewStringUTF("android.intent.action.BATTERY_CHANGED");
                jobject fobj = env->NewObject(if_cls, ctor, action);
                env->DeleteLocalRef(action);
                if (clear_exc()) fobj = nullptr;
                filter = to_global(fobj);
            }
            env->DeleteLocalRef(if_cls);
        }
        jclass intent_cls = env->FindClass("android/content/Intent");
        if (!clear_exc() && intent_cls) {
            get_int_extra = env->GetMethodID(intent_cls, "getIntExtra", "(Ljava/lang/String;I)I");
            clear_exc();
            env->DeleteLocalRef(intent_cls);
        }
    }

    auto make_str = [&](const char* s) -> jstring {
        jstring ls = env->NewStringUTF(s);
        return static_cast<jstring>(to_global(ls));
    };
    jstring k_temp = make_str("temperature");
    jstring k_volt = make_str("voltage");
    jstring k_level = make_str("level");
    jstring k_scale = make_str("scale");
    jstring k_status = make_str("status");

    double smooth_w = -1.0;

    for (;;) {
        if (!nx::plat::window_minimized()) {
            uint32_t temp_tenths = 0;
            uint32_t power_tenths = 0;
            uint32_t bat_pct = 255;
            bool charging = false;
            double volts = 0.0;

            if (reg_recv && filter && get_int_extra) {
                jobject intent = env->CallObjectMethod(act, reg_recv, static_cast<jobject>(nullptr), filter);
                if (clear_exc()) intent = nullptr;
                if (intent) {
                    const jint t = env->CallIntMethod(intent, get_int_extra, k_temp, -1);
                    clear_exc();
                    if (t > 0 && t <= 1200) temp_tenths = uint32_t(t);

                    const jint v = env->CallIntMethod(intent, get_int_extra, k_volt, -1);
                    clear_exc();
                    if (v > 100000) volts = double(v) / 1e6;       // uV
                    else if (v >= 1000) volts = double(v) / 1e3;   // mV (standard)
                    else if (v > 0 && v < 20) volts = double(v);   // V

                    const jint lvl = env->CallIntMethod(intent, get_int_extra, k_level, -1);
                    clear_exc();
                    const jint scl = env->CallIntMethod(intent, get_int_extra, k_scale, -1);
                    clear_exc();
                    if (lvl >= 0 && scl > 0) {
                        const int pct = std::clamp((lvl * 100) / scl, 0, 100);
                        bat_pct = uint32_t(pct);
                    }

                    const jint st = env->CallIntMethod(intent, get_int_extra, k_status, -1);
                    clear_exc();
                    charging = (st == 2 || st == 5);  // CHARGING or FULL

                    env->DeleteLocalRef(intent);
                }
            }

            if (bm && bm_get_long) {
                if (bat_pct == 255) {
                    const jlong cap = env->CallLongMethod(bm, bm_get_long, jint(4));  // BATTERY_PROPERTY_CAPACITY
                    if (!clear_exc() && cap >= 0 && cap <= 100) bat_pct = uint32_t(cap);
                }
                const jlong cur = env->CallLongMethod(bm, bm_get_long, jint(2));  // BATTERY_PROPERTY_CURRENT_NOW
                if (!clear_exc() && cur != 0 && cur != INT64_MIN && volts > 0.5) {
                    const double abs_i = std::fabs(double(cur));
                    // Android spec is uA, some OEMs report mA; >20,000 cleanly separates uA from mA under load.
                    const double amps = (abs_i > 20000.0) ? (abs_i / 1e6) : (abs_i / 1e3);
                    const double watts = amps * volts;
                    if (watts >= 0.05 && watts <= 60.0) {
                        smooth_w = (smooth_w < 0.0) ? watts : (smooth_w * 0.65 + watts * 0.35);
                        power_tenths = uint32_t(std::clamp<long>(std::lround(smooth_w * 10.0), 1, 600));
                    }
                }
            }

            const uint32_t ram = read_self_rss_mb();
            const uint64_t packed = (uint64_t(temp_tenths & 0xFFFu)) |
                                    (uint64_t(power_tenths & 0xFFFu) << 12) |
                                    (uint64_t(bat_pct & 0xFFu) << 24) |
                                    (uint64_t(ram & 0xFFFFu) << 32) |
                                    (uint64_t(charging ? 1u : 0u) << 48) |
                                    (1ull << 49);
            g_metrics_packed.store(packed, std::memory_order_relaxed);
        }
        nx::plat::sleep_ns(1'000'000'000ull);
    }
}

}  // namespace

nx::plat::SystemMetrics nx::plat::read_system_metrics() {
    static std::once_flag started;
    std::call_once(started, [] { nx::plat::start_thread(metrics_thread, nullptr, 256u << 10); });
    const uint64_t p = g_metrics_packed.load(std::memory_order_relaxed);
    SystemMetrics m;
    const uint32_t t10 = uint32_t(p & 0xFFFu);
    const uint32_t w10 = uint32_t((p >> 12) & 0xFFFu);
    const uint32_t pct = uint32_t((p >> 24) & 0xFFu);
    m.temp_c = t10 ? (float(t10) * 0.1f) : -1.0f;
    m.power_w = w10 ? (float(w10) * 0.1f) : -1.0f;
    m.battery_pct = (pct <= 100) ? int32_t(pct) : -1;
    m.ram_mb = uint32_t((p >> 32) & 0xFFFFu);
    m.charging = ((p >> 48) & 1ull) != 0;
    m.valid = ((p >> 49) & 1ull) != 0;
    return m;
}

extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeApplySetting(
        JNIEnv* env, jclass, jstring jkey, jstring jval) {
    if (!env || !jkey || !jval) return;
    const char* kc = env->GetStringUTFChars(jkey, nullptr);
    const char* vc = env->GetStringUTFChars(jval, nullptr);
    if (kc && vc) {
        setenv(kc, vc, 1);
        nx::log("quickmenu: apply %s=%s", kc, vc);
        if (std::strcmp(kc, "NX_TOUCH_SHOW") == 0 ||
            std::strcmp(kc, "NX_TOUCH_HIDE") == 0 ||
            std::strcmp(kc, "NX_TOUCH_OPACITY") == 0) {
            nx::plat::touch_reload_live_settings();
            if ((std::strcmp(kc, "NX_TOUCH_SHOW") == 0 || std::strcmp(kc, "NX_TOUCH_HIDE") == 0) &&
                nx::plat::touch_enabled() && !nx::plat::touch_hidden()) {
                nx::plat::set_touch_active_from_menu();
            }
        } else if (std::strcmp(kc, "NX_TOUCH_HAPTICS") == 0 ||
                   std::strcmp(kc, "NX_GAMEPAD_LAYOUT") == 0 ||
                   std::strcmp(kc, "NX_GAMEPAD_MAP") == 0 ||
                   std::strcmp(kc, "NX_SHORTCUT_QM") == 0 ||
                   std::strcmp(kc, "NX_SHORTCUT_SHOT") == 0 ||
                   std::strcmp(kc, "NX_SCREENSHOT_BTN") == 0 ||
                   std::strcmp(kc, "NX_STICK_SMOOTH") == 0 ||
                   std::strcmp(kc, "NX_STICK_DEADZONE") == 0 ||
                   std::strcmp(kc, "NX_STICK_RECENTER") == 0) {
            nx::plat::input_reload_live_settings();
        } else if (std::strcmp(kc, "NX_VIBRATION") == 0) {
            g_rumble_pct.store(-1, std::memory_order_relaxed);
        } else if (std::strcmp(kc, "NX_FPS_MODE") == 0 ||
                   std::strcmp(kc, "NX_COLOR_PROFILE") == 0 ||
                   std::strcmp(kc, "NX_STRETCH") == 0 ||
                   std::strcmp(kc, "NX_ACHIEVEMENT_TOAST") == 0 ||
                   std::strcmp(kc, "NX_SCREENSHOT_FPS") == 0 ||
                   std::strcmp(kc, "NX_SCREENSHOT_NO_HUD") == 0 ||
                   std::strcmp(kc, "NX_SGSR") == 0 ||
                   std::strcmp(kc, "NX_SGSR_SHARP") == 0 ||
                   std::strcmp(kc, "NX_FSR") == 0 ||
                   std::strcmp(kc, "NX_FSR_SHARP") == 0 ||
                   std::strcmp(kc, "NX_CAS") == 0 ||
                   std::strcmp(kc, "NX_CAS_STRENGTH") == 0 ||
                   std::strcmp(kc, "NX_FXAA") == 0 ||
                   std::strcmp(kc, "NX_PREHUD_UPSCALE") == 0) {
            nx::nvn::draw_refresh_config();
            nx::nvn::present_reload_live_settings();
        }
    }
    if (kc) env->ReleaseStringUTFChars(jkey, kc);
    if (vc) env->ReleaseStringUTFChars(jval, vc);
}

extern "C" JNIEXPORT jstring JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeGetTelemetry(
        JNIEnv* env, jclass) {
    if (!env) return nullptr;
    const auto m = nx::plat::read_system_metrics();
    char buf[128] = "";
    if (!m.valid) {
        return env->NewStringUTF("");
    }
    std::string s;
    if (m.ram_mb > 0) {
        std::snprintf(buf, sizeof buf, "%u MB", m.ram_mb);
        s += buf;
    }
    if (m.battery_pct >= 0) {
        std::snprintf(buf, sizeof buf, "%s%d%%", s.empty() ? "" : " | ", m.battery_pct);
        s += buf;
    }
    if (m.temp_c > 0.0f) {
        std::snprintf(buf, sizeof buf, "%s%.1f C", s.empty() ? "" : " | ", m.temp_c);
        s += buf;
    }
    return env->NewStringUTF(s.c_str());
}

extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeSaveAndExit(
        JNIEnv*, jclass) {
    nx::plat::clear_held_inputs();
    nx::plat::audio_pause(true);
    nx::nvn::pipeline_cache_save();
}

extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeOnClosed(
        JNIEnv*, jclass) {
    request_immersive();
}

extern "C" JNIEXPORT void JNICALL Java_io_github_p5rrecomp_QuickMenuOverlay_nativeTakeScreenshot(
        JNIEnv*, jclass) {
    nx::nvn::request_screenshot(4);
}

// All-files access (Android 11+): needed to read Internal storage/<game title>. Asks for it by opening the system page.
static bool has_all_files_access(android_app* app) {
    if (!app || !app->activity || !app->activity->vm) return true;
    JNIEnv* env = nullptr;
    if (app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return true;
    jclass envc = env->FindClass("android/os/Environment");
    if (!envc) { if (env->ExceptionCheck()) env->ExceptionClear(); return true; }
    jmethodID m = env->GetStaticMethodID(envc, "isExternalStorageManager", "()Z");
    bool ok = m && env->CallStaticBooleanMethod(envc, m);
    if (env->ExceptionCheck()) env->ExceptionClear();
    return ok;
}

static void request_all_files_access(android_app* app) {
    if (!app || !app->activity || !app->activity->vm) return;
    JNIEnv* env = nullptr;
    if (app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return;
    // The installed package (a test build may be renamed: android/build_apk.ps1 -TestPackage).
    jclass actc = env->GetObjectClass(app->activity->clazz);
    if (!actc) { if (env->ExceptionCheck()) env->ExceptionClear(); return; }
    jmethodID get_pkg = env->GetMethodID(actc, "getPackageName", "()Ljava/lang/String;");
    auto pkg = get_pkg ? static_cast<jstring>(env->CallObjectMethod(app->activity->clazz, get_pkg)) : nullptr;
    const char* pkg_chars = pkg ? env->GetStringUTFChars(pkg, nullptr) : nullptr;
    const std::string name = pkg_chars ? pkg_chars : nx::game::kInfo.android_package;
    if (pkg_chars) env->ReleaseStringUTFChars(pkg, pkg_chars);
    jclass uric = env->FindClass("android/net/Uri");
    if (!uric) { if (env->ExceptionCheck()) env->ExceptionClear(); return; }
    jobject uri = env->CallStaticObjectMethod(uric, env->GetStaticMethodID(uric, "parse", "(Ljava/lang/String;)Landroid/net/Uri;"),
                                              env->NewStringUTF(("package:" + name).c_str()));
    jclass intentc = env->FindClass("android/content/Intent");
    if (!intentc) { if (env->ExceptionCheck()) env->ExceptionClear(); return; }
    jobject intent = env->NewObject(intentc, env->GetMethodID(intentc, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V"),
                                    env->NewStringUTF("android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION"), uri);
    env->CallVoidMethod(app->activity->clazz, env->GetMethodID(actc, "startActivity", "(Landroid/content/Intent;)V"), intent);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

#if NX_NCE
static const char* const kDataProbe = "/exefs/main";  // native execution: the player's own exefs
#else
static const char* const kDataProbe = "/analysis/main.bin";
#endif
static bool has_data(const std::string& root) { return access((root + kDataProbe).c_str(), R_OK) == 0; }

extern "C" void android_main(android_app* app) {
    using namespace nx::plat;
    g_app = app;
    if (app && app->activity && app->activity->internalDataPath && g_internal_dir.empty()) {
        g_internal_dir = app->activity->internalDataPath;
    }
    // Game data: Internal storage/<game title> (put there by the player, needs all-files access) or the app's own
    // external files folder (adb push).
    // The folder picked on the home screen (games/<game>/java Home.java writes <files>/data_root.txt) comes first.
    std::string chosen;
    if (app && app->activity && app->activity->internalDataPath) {
        std::ifstream f(std::string(app->activity->internalDataPath) + "/data_root.txt");
        std::getline(f, chosen);
        while (!chosen.empty() && (chosen.back() == '\r' || chosen.back() == '\n' || chosen.back() == ' ')) chosen.pop_back();
    }
    const std::string shared = !chosen.empty() ? chosen : std::string("/storage/emulated/0/") + nx::game::kInfo.title;
    const std::string own = (app && app->activity && app->activity->externalDataPath) ? app->activity->externalDataPath : shared;
    const bool has_image = (std::getenv("NX_GAME_FD") && *std::getenv("NX_GAME_FD")) ||
                           (std::getenv("NX_GAME_NSP") && *std::getenv("NX_GAME_NSP"));
    if (!has_image && !has_data(own) && !has_all_files_access(app)) {
        request_all_files_access(app);
        while (!has_all_files_access(app)) {  // keep the app responsive until the switch is turned on
            int events;
            android_poll_source* src;
            while (ALooper_pollOnce(100, nullptr, &events, reinterpret_cast<void**>(&src)) >= 0) {
                if (src) src->process(app, src);
                if (app->destroyRequested) _exit(0);
            }
        }
    }
    // The picked folder wins over the app's own one; else the own one (adb push), else Internal storage/<title>.
    g_root = !chosen.empty() && has_data(chosen) ? chosen : has_data(own) ? own : shared;
    // config.txt's NX_* lines become environment variables (the NVN layer reads its switches with getenv), without
    // overriding a variable already set. Android defaults: handheld (720p, the lighter GPU load).
    {
        unsetenv("NX_STRETCH");
        unsetenv("NX_ULTRAWIDE");
        unsetenv("NX_UW_STRETCH_UI");
        unsetenv("NX_MAX_ANISO");
        unsetenv("NX_LOD_BIAS");
        unsetenv("NX_CAS");
        unsetenv("NX_CAS_STRENGTH");
        unsetenv("NX_FSR_SHARP");
        unsetenv("NX_SGSR");
        unsetenv("NX_SGSR_SHARP");
        unsetenv("NX_PREHUD_UPSCALE");
        unsetenv("NX_FXAA");
        unsetenv("NX_COLOR_PROFILE");
        unsetenv("NX_ASYNC_PIPELINES");
        unsetenv("NX_DEBUG_TRACE_BTN");
        unsetenv("NX_DEBUG_TRACE_HUD");
        unsetenv("NX_SHOW_FPS");
        unsetenv("NX_FPS_MODE");
        unsetenv("NX_FPS_POS");
        unsetenv("NX_FPS_SIZE");
        unsetenv("NX_FPS_BG");
        unsetenv("NX_TOUCH_HIDDEN");
        unsetenv("NX_TOUCH_LAYOUT");
        unsetenv("NX_TOUCH_LAYOUT_SIZE");
        unsetenv("NX_MALI_TRILINEAR");
        unsetenv("NX_PUSH_DESCRIPTORS");
        unsetenv("NX_STICK_SMOOTH");
        unsetenv("NX_TOUCH_HAPTICS");
        unsetenv("NX_CAMERA_SENSITIVITY");
        unsetenv("NX_DISABLE_BLOOM");
        unsetenv("NX_DRS");
        unsetenv("NX_ENABLE_LOG");
        unsetenv("NX_FPS_CAP");
        unsetenv("NX_FSR");
        unsetenv("NX_GAMEPAD_LAYOUT");
        unsetenv("NX_HUD_1080");
        unsetenv("NX_MALI_LOW_SHADOWS");
        unsetenv("NX_NO_CROWD");
        unsetenv("NX_RENDER_RES");
        unsetenv("NX_REPLAY_THREAD");
        unsetenv("NX_RES");
        unsetenv("NX_SHADOWS");
        unsetenv("NX_STICK_SENSITIVITY");
        unsetenv("NX_TOUCH_HIDE");
        unsetenv("NX_TOUCH_OPACITY");
        unsetenv("NX_TOUCH_SHOW");
        unsetenv("NX_TOUCH_SIZE");
        unsetenv("NX_VIBRATION");
        unsetenv("NX_GYRO");
        unsetenv("NX_GYRO_SENS");
        unsetenv("NX_STICK_DEADZONE");
        unsetenv("NX_STICK_RECENTER");
        unsetenv("NX_ACHIEVEMENTS");
        unsetenv("NX_ACHIEVEMENT_TOAST");
        std::ifstream f(g_root + "/config.txt");
        std::string line;
        while (std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            auto eq = line.find('=');
            if (line.rfind("NX_", 0) == 0 && eq != std::string::npos) {
                const std::string key = line.substr(0, eq);
                const std::string value = line.substr(eq + 1);
                // Launcher and NativeActivity share a process: update NX_* keys from config.txt across launches.
                setenv(key.c_str(), value.c_str(), 1);
            }
        }
        g_rumble_pct.store(-1, std::memory_order_relaxed);
        touch_reload_live_settings();
        input_reload_live_settings();
        nx::nvn::present_reload_live_settings();
        g_ctrl_toast_shown.store(false, std::memory_order_relaxed);
        g_initial_ctrl_checked.store(false, std::memory_order_relaxed);
        // NX_HANDHELD=0 in config.txt (the launcher's TV mode): docked, 1080p. svc_am.cpp tests only whether the variable
        // exists, so "0" must remove it.
        if (const char* h = getenv("NX_HANDHELD"); h && h[0] == '0')
            unsetenv("NX_HANDHELD");
        else
            setenv("NX_HANDHELD", "1", 0);
    }
    // The heap (scudo) zero-fills every allocation and gives freed pages back at once by default: in the replay, a
    // memset under each allocation and madvise churn (docs/nvn/android-perf/PLAN.md, phase 2). NX_MALLOC_TUNE=0: as
    // the system set it.
    if (const char* e = getenv("NX_MALLOC_TUNE"); !(e && e[0] == '0')) {
        int zero = mallopt(M_BIONIC_ZERO_INIT, 1), decay = mallopt(M_DECAY_TIME, 1);
#ifndef M_CACHE_COUNT_MAX
#define M_CACHE_COUNT_MAX (-200)
#endif
#ifndef M_CACHE_SIZE_MAX
#define M_CACHE_SIZE_MAX (-201)
#endif
        int cache_cnt = mallopt(M_CACHE_COUNT_MAX, 256);
        int cache_sz = mallopt(M_CACHE_SIZE_MAX, 16 << 20);
        nx::log("heap: zero-fill off (%d), page release delayed (%d), scudo cache (%d, %d)",
                zero, decay, cache_cnt, cache_sz);
    }
    start_memory_guard();
    gpu_turbo();
    app->onAppCmd = on_cmd;
    app->onInputEvent = on_input;
    // NX_SHOW_WHEN_LOCKED=1 (unattended test runs, tools/wonder_phone_course.sh): shown over the lock screen and turning
    // the screen on, as an alarm app; the phone itself stays locked.
    uint32_t flags = AWINDOW_FLAG_KEEP_SCREEN_ON | AWINDOW_FLAG_FULLSCREEN;
    if (const char* e = getenv("NX_SHOW_WHEN_LOCKED"); e && e[0] == '1')
        flags |= AWINDOW_FLAG_SHOW_WHEN_LOCKED | AWINDOW_FLAG_TURN_SCREEN_ON;
    if (app && app->activity)
        ANativeActivity_setWindowFlags(app->activity, flags, 0);

    struct sigaction sa{};
    sa.sa_sigaction = crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP}) sigaction(s, &sa, &g_previous[s]);

    nx::log("%s (Switch recomp) on Android, data at %s (own folder %s: %s)", nx::game::kInfo.title, g_root.c_str(),
            own.c_str(), has_data(own) ? "has the data" : kDataProbe);
    static bool started = false;
    for (;;) {
        int events;
        android_poll_source* src;
        while (ALooper_pollOnce(started ? 16 : 50, nullptr, &events, reinterpret_cast<void**>(&src)) >= 0) {
            if (src) src->process(app, src);
            if (app->destroyRequested) _exit(0);
        }
        if (!started && g_window) {
            started = true;
            start_thread(game_thread, nullptr, 256ull << 20);  // the guest main thread; deep host recursion
            nx::plat::pin_current_thread_to_little_cores("android_main");
        }
    }
}
