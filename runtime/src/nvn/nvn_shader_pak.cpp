#include "nvn_shader_pak.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "nxcrypto.h"
#include "nvn_shaders.h"
#include "nvn_spirv_opt.h"

namespace nx::nvn {

namespace {

constexpr uint32_t kSpirvMagic = 0x07230203u;

struct BlobKey {
    std::array<uint8_t, 32> sha256{};
    uint32_t size = 0;
    bool operator==(const BlobKey& o) const { return size == o.size && sha256 == o.sha256; }
};

struct BlobKeyHash {
    size_t operator()(const BlobKey& k) const noexcept {
        uint64_t h = 0;
        std::memcpy(&h, k.sha256.data(), 8);
        return size_t(h ^ (uint64_t(k.size) * 0x9E3779B97F4A7C15ull));
    }
};

struct FileJob {
    uint64_t hash_key;
    std::string hash;
};

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size <= 0 || st.st_size > (16ll << 20)) {
        close(fd);
        return false;
    }
    out.resize(size_t(st.st_size));
    size_t got = 0;
    while (got < out.size()) {
        ssize_t r = read(fd, out.data() + got, out.size() - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) {
            close(fd);
            return false;
        }
        got += size_t(r);
    }
    close(fd);
    return true;
}

bool pwrite_all(int fd, uint64_t pos, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    while (n) {
        ssize_t r = pwrite(fd, p, n, off_t(pos));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        p += r;
        pos += uint64_t(r);
        n -= size_t(r);
    }
    return true;
}

bool pread_all(int fd, uint64_t pos, void* data, size_t n) {
    auto* p = static_cast<uint8_t*>(data);
    while (n) {
        ssize_t r = pread(fd, p, n, off_t(pos));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        p += r;
        pos += uint64_t(r);
        n -= size_t(r);
    }
    return true;
}

// Exact check: returns true iff apply_harness() alters any binding's NvnMeaning compared to raw reflection.
bool harness_modifies_reflection(const ShaderReflection& refl, const std::string& res_text) {
    if (res_text.empty()) return false;
    std::vector<HarnessResource> hlist;
    if (!parse_harness_resources(res_text, hlist)) return false;
    ShaderReflection after = refl;
    if (!apply_harness(after, hlist) || after.bindings.size() != refl.bindings.size()) return false;
    for (size_t i = 0; i < refl.bindings.size(); i++) {
        const NvnMeaning& a = refl.bindings[i].nvn;
        const NvnMeaning& b = after.bindings[i].nvn;
        if (a.source != b.source || a.index != b.index || a.bank != b.bank || a.word != b.word ||
            a.sb_slot != b.sb_slot || a.c0_offset != b.c0_offset || a.default_bank != b.default_bank) {
            return true;
        }
    }
    return false;
}

bool read_and_verify_pak(const std::string& path, FullPakHeader& hdr_out,
                         std::vector<FullPakEntry>& entries_out, std::string& error) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        error = "verify: cannot open " + path;
        return false;
    }
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < int64_t(sizeof(FullPakHeader))) {
        close(fd);
        error = "verify: truncated header";
        return false;
    }
    const uint64_t fsz = uint64_t(st.st_size);
    FullPakHeader hdr{};
    if (!pread_all(fd, 0, &hdr, sizeof hdr) || hdr.magic != kFullPakMagic || hdr.version != kFullPakVersion ||
        hdr.shader_count == 0 || hdr.total_size != fsz ||
        hdr.blobs_off != sizeof(FullPakHeader) || hdr.res_off < hdr.blobs_off ||
        hdr.index_off < hdr.res_off + hdr.res_size || (hdr.index_off & 7u) != 0 ||
        hdr.index_off + uint64_t(hdr.shader_count) * sizeof(FullPakEntry) != fsz) {
        close(fd);
        error = "verify: invalid pak header or size";
        return false;
    }
    std::vector<FullPakEntry> entries(hdr.shader_count);
    if (!pread_all(fd, hdr.index_off, entries.data(), entries.size() * sizeof(FullPakEntry))) {
        close(fd);
        error = "verify: cannot read index";
        return false;
    }
    for (size_t i = 0; i < entries.size(); i++) {
        const FullPakEntry& e = entries[i];
        if (i > 0 && entries[i - 1].hash_key >= e.hash_key) {
            close(fd);
            error = "verify: unsorted or duplicate hash key";
            return false;
        }
        if (e.blob_off < hdr.blobs_off || e.blob_size < 20 || (e.blob_size & 3u) != 0 ||
            e.blob_off + e.blob_size > hdr.res_off || uint64_t(e.res_off) + e.res_len > hdr.res_size) {
            close(fd);
            error = "verify: entry out of bounds";
            return false;
        }
    }
    const size_t probes[3] = {0, entries.size() / 2, entries.size() - 1};
    for (size_t idx : probes) {
        uint32_t m = 0;
        if (!pread_all(fd, entries[idx].blob_off, &m, 4) || m != kSpirvMagic) {
            close(fd);
            error = "verify: corrupt SPIR-V magic in pak";
            return false;
        }
    }
    close(fd);
    hdr_out = hdr;
    entries_out = std::move(entries);
    return true;
}

void cleanup_loose_files(const std::string& dir, const std::vector<FileJob>& files, int nthreads,
                         const std::function<void(int, int)>& clean_progress) {
    const int total = int(files.size());
    if (clean_progress) clean_progress(0, total);
    unlink((dir + "/shaders_cache.pak").c_str());

    if (!files.empty()) {
        std::atomic<size_t> next_idx{0};
        std::atomic<int> done_cnt{0};
        const int workers_n = std::clamp(nthreads, 1, 4);
        std::vector<std::thread> workers;
        workers.reserve(size_t(workers_n));
        for (int t = 0; t < workers_n; t++) {
            workers.emplace_back([&] {
                for (;;) {
                    const size_t begin = next_idx.fetch_add(64, std::memory_order_relaxed);
                    if (begin >= files.size()) break;
                    const size_t end = std::min(begin + 64, files.size());
                    for (size_t i = begin; i < end; i++) {
                        unlink((dir + "/" + files[i].hash + ".spv").c_str());
                    }
                    const int d = done_cnt.fetch_add(int(end - begin), std::memory_order_relaxed) + int(end - begin);
                    if (clean_progress) clean_progress(std::min(d, total), total);
                }
            });
        }
        for (std::thread& w : workers) w.join();
    }
    // Remove results.tsv LAST so (shaders.pak && !results.tsv) accurately indicates a completed pack+clean.
    unlink((dir + "/results.tsv").c_str());
}

}  // namespace

bool pack_shaders_dir(const std::string& spirv_dir, int jobs, bool clean_loose,
                      const std::function<void(int, int)>& pack_progress,
                      const std::function<void(int, int)>& clean_progress,
                      PackShadersResult* out, std::string& error) {
    std::string dir = spirv_dir;
    while (!dir.empty() && dir.back() == '/') dir.pop_back();
    if (dir.empty()) {
        error = "empty spirv directory";
        return false;
    }

    const std::string tmp_path = dir + "/shaders.pak.tmp";
    const std::string dst_path = dir + "/shaders.pak";
    const int nthreads = std::clamp(jobs > 0 ? jobs : 4, 1, 6);

    std::vector<FileJob> files;
    {
        DIR* d = opendir(dir.c_str());
        if (!d) {
            error = "cannot open " + dir + " (" + std::strerror(errno) + ")";
            return false;
        }
        while (dirent* e = readdir(d)) {
            const char* name = e->d_name;
            const size_t len = std::strlen(name);
            if (len != 20 || std::memcmp(name + 16, ".spv", 4) != 0) continue;
            uint64_t key = 0;
            if (!parse_shader_hash64(name, 16, key)) continue;
            files.push_back({key, std::string(name, 16)});
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end(), [](const FileJob& a, const FileJob& b) {
        return a.hash_key < b.hash_key;
    });
    files.erase(std::unique(files.begin(), files.end(),
                            [](const FileJob& a, const FileJob& b) { return a.hash_key == b.hash_key; }),
                files.end());

    // Crash-safe recovery: if a valid shaders.pak already exists on disk, check whether it already contains
    // every remaining loose .spv (e.g. an earlier cleanup was interrupted). Never overwrite a larger valid pak
    // with a partial subset of loose files!
    {
        FullPakHeader existing_hdr{};
        std::vector<FullPakEntry> existing_entries;
        std::string ignore_err;
        if (read_and_verify_pak(dst_path, existing_hdr, existing_entries, ignore_err)) {
            bool all_covered = true;
            for (const FileJob& fj : files) {
                auto it = std::lower_bound(existing_entries.begin(), existing_entries.end(), fj.hash_key,
                                           [](const FullPakEntry& e, uint64_t k) { return e.hash_key < k; });
                if (it == existing_entries.end() || it->hash_key != fj.hash_key) {
                    all_covered = false;
                    break;
                }
            }
            if (all_covered) {
                unlink(tmp_path.c_str());
                if (clean_loose) cleanup_loose_files(dir, files, nthreads, clean_progress);
                if (out) {
                    out->shader_count = existing_hdr.shader_count;
                    out->unique_blobs = existing_hdr.unique_blobs;
                    out->pak_bytes = existing_hdr.total_size;
                    out->resumed_cleanup = true;
                }
                return true;
            }
            if (existing_hdr.shader_count > files.size()) {
                error = "existing shaders.pak has more shaders than loose .spv files; refusing to overwrite";
                return false;
            }
        }
    }

    if (files.empty()) {
        error = "no loose .spv files found to pack";
        return false;
    }

    std::unordered_map<std::string, std::string> res_map;
    {
        std::vector<uint8_t> tsv_bytes;
        if (read_file_bytes(dir + "/results.tsv", tsv_bytes)) {
            parse_results_tsv(std::string_view(reinterpret_cast<const char*>(tsv_bytes.data()), tsv_bytes.size()),
                              res_map);
        }
    }

    unlink(tmp_path.c_str());
    int out_fd = open(tmp_path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0660);
    if (out_fd < 0) {
        error = "cannot create " + tmp_path + " (" + std::strerror(errno) + ")";
        return false;
    }
    FullPakHeader zero_hdr{};
    if (!pwrite_all(out_fd, 0, &zero_hdr, sizeof zero_hdr)) {
        close(out_fd);
        unlink(tmp_path.c_str());
        error = "cannot write header to " + tmp_path;
        return false;
    }

    const int total = int(files.size());
    if (pack_progress) pack_progress(0, total);

    std::atomic<size_t> next_idx{0};
    std::atomic<int> done_cnt{0};
    std::atomic<bool> io_failed{false};

    std::mutex writer_lock;
    std::string writer_err;
    uint64_t file_pos = sizeof(FullPakHeader);
    std::vector<uint8_t> write_buf;
    write_buf.reserve(2u << 20);
    std::unordered_map<BlobKey, uint64_t, BlobKeyHash> blob_dedup;
    blob_dedup.reserve(files.size());
    std::vector<FullPakEntry> entries;
    entries.reserve(files.size());
    std::string res_pool;
    uint32_t optimized_count = 0;
    uint32_t res_count = 0;
    uint64_t bytes_in = 0;

    auto flush_write_buf = [&]() -> bool {
        if (write_buf.empty()) return true;
        if (!pwrite_all(out_fd, file_pos, write_buf.data(), write_buf.size())) {
            writer_err = "write failed on " + tmp_path + " (" + std::strerror(errno) + ")";
            return false;
        }
        file_pos += write_buf.size();
        write_buf.clear();
        return true;
    };

    std::vector<std::thread> workers;
    workers.reserve(size_t(nthreads));

    for (int t = 0; t < nthreads; t++) {
        workers.emplace_back([&] {
            std::vector<uint8_t> raw;
            std::vector<uint32_t> words, opt;
            for (;;) {
                if (io_failed.load(std::memory_order_relaxed)) break;
                const size_t begin = next_idx.fetch_add(32, std::memory_order_relaxed);
                if (begin >= files.size()) break;
                const size_t end = std::min(begin + 32, files.size());

                struct BatchItem {
                    uint64_t hash_key;
                    std::vector<uint32_t> words;
                    BlobKey bkey;
                    std::string res;
                    uint64_t orig_bytes;
                    bool optimized;
                };
                std::vector<BatchItem> batch;
                batch.reserve(end - begin);

                for (size_t i = begin; i < end; i++) {
                    const FileJob& fj = files[i];
                    if (!read_file_bytes(dir + "/" + fj.hash + ".spv", raw)) continue;
                    if (raw.size() < 20 || (raw.size() & 3u) != 0) continue;
                    words.resize(raw.size() / 4);
                    std::memcpy(words.data(), raw.data(), raw.size());
                    if (words[0] != kSpirvMagic) continue;

                    ShaderReflection refl;
                    if (!reflect_spirv(words.data(), words.size(), refl, nullptr)) continue;

                    bool did_opt = false;
                    opt = words;
                    if (optimize_spirv_dce(opt)) {
                        ShaderReflection opt_refl;
                        if (reflect_spirv(opt.data(), opt.size(), opt_refl, nullptr) &&
                            opt_refl.stage == refl.stage &&
                            opt_refl.uses_discard == refl.uses_discard &&
                            opt_refl.writes_depth == refl.writes_depth &&
                            opt_refl.output_mask == refl.output_mask &&
                            opt_refl.bindings.size() == refl.bindings.size() &&
                            opt_refl.inputs.size() == refl.inputs.size() &&
                            opt_refl.outputs.size() == refl.outputs.size()) {
                            words.swap(opt);
                            refl = std::move(opt_refl);
                            did_opt = true;
                        }
                    }

                    std::string kept_res;
                    if (auto rit = res_map.find(fj.hash); rit != res_map.end() && !rit->second.empty()) {
                        if (harness_modifies_reflection(refl, rit->second)) kept_res = rit->second;
                    }

                    BlobKey bk{};
                    bk.size = uint32_t(words.size() * 4);
                    nxi::sha256(words.data(), bk.size, bk.sha256.data());
                    batch.push_back({fj.hash_key, std::move(words), bk, std::move(kept_res), raw.size(), did_opt});
                }

                {
                    std::lock_guard lk(writer_lock);
                    if (!io_failed.load(std::memory_order_relaxed)) {
                        for (const BatchItem& bi : batch) {
                            bytes_in += bi.orig_bytes;
                            if (bi.optimized) optimized_count++;

                            uint64_t blob_off = 0;
                            auto dit = blob_dedup.find(bi.bkey);
                            if (dit != blob_dedup.end()) {
                                blob_off = dit->second;
                            } else {
                                if (write_buf.size() + bi.bkey.size > (2u << 20)) {
                                    if (!flush_write_buf()) {
                                        io_failed.store(true, std::memory_order_relaxed);
                                        break;
                                    }
                                }
                                blob_off = file_pos + write_buf.size();
                                const size_t at = write_buf.size();
                                write_buf.resize(at + bi.bkey.size);
                                std::memcpy(write_buf.data() + at, bi.words.data(), bi.bkey.size);
                                blob_dedup.emplace(bi.bkey, blob_off);
                            }

                            uint32_t roff = 0, rlen = 0;
                            uint32_t eflags = bi.optimized ? kFullPakEntryOptimized : 0u;
                            if (!bi.res.empty()) {
                                roff = uint32_t(res_pool.size());
                                rlen = uint32_t(bi.res.size());
                                res_pool.append(bi.res);
                                eflags |= kFullPakEntryHasRes;
                                res_count++;
                            }
                            entries.push_back({bi.hash_key, blob_off, bi.bkey.size, roff, rlen, eflags});
                        }
                    }
                }
                const int d = done_cnt.fetch_add(int(end - begin), std::memory_order_relaxed) + int(end - begin);
                if (pack_progress) pack_progress(std::min(d, total), total);
            }
        });
    }
    for (std::thread& w : workers) w.join();

    if (io_failed.load(std::memory_order_relaxed) || !flush_write_buf()) {
        close(out_fd);
        unlink(tmp_path.c_str());
        error = writer_err.empty() ? "failed writing shaders.pak" : writer_err;
        return false;
    }
    if (entries.empty()) {
        close(out_fd);
        unlink(tmp_path.c_str());
        error = "no valid SPIR-V shaders found to pack";
        return false;
    }

    std::sort(entries.begin(), entries.end(), [](const FullPakEntry& a, const FullPakEntry& b) {
        return a.hash_key < b.hash_key;
    });

    const uint64_t res_off = file_pos;
    const uint64_t res_size = res_pool.size();
    if (res_size > 0 && !pwrite_all(out_fd, res_off, res_pool.data(), size_t(res_size))) {
        close(out_fd);
        unlink(tmp_path.c_str());
        error = "failed writing resource pool";
        return false;
    }
    file_pos = res_off + res_size;
    const uint64_t pad = (8u - (file_pos & 7u)) & 7u;
    if (pad > 0) {
        const uint8_t zeros[8] = {};
        if (!pwrite_all(out_fd, file_pos, zeros, size_t(pad))) {
            close(out_fd);
            unlink(tmp_path.c_str());
            error = "failed writing alignment pad";
            return false;
        }
        file_pos += pad;
    }
    const uint64_t index_off = file_pos;
    const size_t index_bytes = entries.size() * sizeof(FullPakEntry);
    if (!pwrite_all(out_fd, index_off, entries.data(), index_bytes)) {
        close(out_fd);
        unlink(tmp_path.c_str());
        error = "failed writing shader index";
        return false;
    }
    const uint64_t total_size = index_off + index_bytes;

    FullPakHeader hdr{};
    hdr.magic = kFullPakMagic;
    hdr.version = kFullPakVersion;
    hdr.shader_count = uint32_t(entries.size());
    hdr.unique_blobs = uint32_t(blob_dedup.size());
    hdr.index_off = index_off;
    hdr.res_off = res_off;
    hdr.res_size = res_size;
    hdr.blobs_off = sizeof(FullPakHeader);
    hdr.total_size = total_size;
    hdr.flags = kFullPakFlagOptimized;
    hdr.reserved = 0;

    if (!pwrite_all(out_fd, 0, &hdr, sizeof hdr)) {
        close(out_fd);
        unlink(tmp_path.c_str());
        error = "failed writing final pak header";
        return false;
    }
    fsync(out_fd);
#if defined(__linux__)
    posix_fadvise(out_fd, 0, 0, POSIX_FADV_DONTNEED);
#endif
    close(out_fd);

    FullPakHeader ver_hdr{};
    std::vector<FullPakEntry> ver_entries;
    if (!read_and_verify_pak(tmp_path, ver_hdr, ver_entries, error) || ver_hdr.shader_count != hdr.shader_count) {
        if (error.empty()) error = "verify: shader count mismatch";
        unlink(tmp_path.c_str());
        return false;
    }
    if (rename(tmp_path.c_str(), dst_path.c_str()) != 0) {
        error = "cannot rename " + tmp_path + " -> " + dst_path + " (" + std::strerror(errno) + ")";
        unlink(tmp_path.c_str());
        return false;
    }

    if (clean_loose) {
        cleanup_loose_files(dir, files, nthreads, clean_progress);
    }

    if (out) {
        out->shader_count = hdr.shader_count;
        out->unique_blobs = hdr.unique_blobs;
        out->optimized_count = optimized_count;
        out->res_count = res_count;
        out->bytes_in = bytes_in;
        out->pak_bytes = total_size;
        out->resumed_cleanup = false;
    }
    return true;
}

}  // namespace nx::nvn
