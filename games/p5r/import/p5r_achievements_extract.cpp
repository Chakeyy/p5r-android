#include "p5r_achievements_extract.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <direct.h>
#endif

namespace p5r {

namespace {

constexpr int kAwardCount = 53;
constexpr int kUnusedAwardId = 33;
constexpr uint32_t kIconOutDim = 96;

uint16_t be16(const uint8_t* p) { return uint16_t((uint16_t(p[0]) << 8) | p[1]); }
uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
uint64_t be64(const uint8_t* p) { return (uint64_t(be32(p)) << 32) | be32(p + 4); }
uint16_t le16(const uint8_t* p) { return uint16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8)); }
uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | (uint64_t(le32(p + 4)) << 32); }

void make_dir(const std::string& p) {
#if defined(_WIN32)
    _mkdir(p.c_str());
#else
    mkdir(p.c_str(), 0755);
#endif
}

std::string to_upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool write_atomic(const std::string& path, const void* data, size_t size, std::string& err) {
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) {
        err = "cannot write " + tmp + " (" + std::strerror(errno) + ")";
        return false;
    }
    const bool ok = (size == 0) || (std::fwrite(data, 1, size, f) == size);
    const int cr = std::fclose(f);
    if (!ok || cr != 0) {
        std::remove(tmp.c_str());
        err = "short write to " + tmp;
        return false;
    }
    std::remove(path.c_str());
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        err = "cannot rename " + tmp + " -> " + path;
        return false;
    }
    return true;
}

// ---- CRI @UTF / CPK / CRILAYLA --------------------------------------------------------------------------------

struct UtfVal {
    uint64_t u = 0;
    std::string s;
};
using UtfRow = std::map<std::string, UtfVal>;

bool read_utf(std::vector<uint8_t> d, std::vector<UtfRow>& out, std::string& err) {
    if (d.size() < 0x20) {
        err = "CPK @UTF table too short";
        return false;
    }
    if (std::memcmp(d.data(), "@UTF", 4) != 0) {
        uint32_t m = 0x655F;
        for (uint8_t& b : d) {
            b ^= uint8_t(m);
            m = m * 0x4115;
        }
        if (std::memcmp(d.data(), "@UTF", 4) != 0) {
            err = "invalid CPK @UTF table";
            return false;
        }
    }
    const uint8_t* p = d.data();
    const size_t base = 8;
    const size_t rows_off = base + be16(p + 10);
    const size_t str_off = base + be32(p + 12);
    const uint16_t ncols = be16(p + 24);
    const uint16_t row_len = be16(p + 26);
    const uint32_t nrows = be32(p + 28);

    auto cstr = [&](uint32_t o) -> std::string {
        const size_t s = str_off + o;
        if (s >= d.size()) return {};
        size_t e = s;
        while (e < d.size() && p[e]) e++;
        return std::string(reinterpret_cast<const char*>(p + s), e - s);
    };
    auto readv = [&](int t, size_t pos, UtfVal& v) -> size_t {
        switch (t) {
            case 0: case 1:
                if (pos + 1 > d.size()) return 0;
                v.u = p[pos]; return 1;
            case 2: case 3:
                if (pos + 2 > d.size()) return 0;
                v.u = be16(p + pos); return 2;
            case 4: case 5: case 8:
                if (pos + 4 > d.size()) return 0;
                v.u = be32(p + pos); return 4;
            case 6: case 7: case 9:
                if (pos + 8 > d.size()) return 0;
                v.u = be64(p + pos); return 8;
            case 0xA:
                if (pos + 4 > d.size()) return 0;
                v.s = cstr(be32(p + pos)); return 4;
            case 0xB:
                if (pos + 8 > d.size()) return 0;
                v.u = be32(p + pos + 4); return 8;
            default:
                return 0;
        }
    };

    struct Col {
        std::string name;
        int st = 0;
        int ty = 0;
        UtfVal c;
    };
    std::vector<Col> cols(ncols);
    size_t pos = 0x20;
    for (uint16_t i = 0; i < ncols; i++) {
        if (pos + 5 > d.size()) {
            err = "CPK @UTF column header out of range";
            return false;
        }
        const uint8_t fl = p[pos];
        cols[i].name = cstr(be32(p + pos + 1));
        cols[i].st = fl & 0xF0;
        cols[i].ty = fl & 0x0F;
        pos += 5;
        if (cols[i].st == 0x30) {
            const size_t n = readv(cols[i].ty, pos, cols[i].c);
            if (!n) {
                err = "CPK @UTF constant value out of range";
                return false;
            }
            pos += n;
        }
    }
    out.assign(nrows, UtfRow{});
    for (uint32_t r = 0; r < nrows; r++) {
        size_t rp = rows_off + size_t(r) * row_len;
        if (rp + row_len > d.size()) {
            err = "CPK @UTF row out of range";
            return false;
        }
        for (const auto& c : cols) {
            if (c.st == 0x50) {
                UtfVal v;
                const size_t n = readv(c.ty, rp, v);
                if (!n) {
                    err = "CPK @UTF field out of range";
                    return false;
                }
                out[r][c.name] = std::move(v);
                rp += n;
            } else if (c.st == 0x30) {
                out[r][c.name] = c.c;
            }
        }
    }
    return true;
}

std::vector<uint8_t> crilayla(const std::vector<uint8_t>& src) {
    if (src.size() < 0x110 || std::memcmp(src.data(), "CRILAYLA", 8) != 0) return src;
    const uint32_t usize = le32(src.data() + 8);
    const uint32_t hoff = le32(src.data() + 12);
    if (0x10ull + hoff + 0x100 > src.size() || usize > 32u * 1024u * 1024u) return src;
    std::vector<uint8_t> out(size_t(usize) + 0x100);
    std::memcpy(out.data(), src.data() + 0x10 + hoff, 0x100);
    int64_t pos = int64_t(src.size()) - 0x100 - 1;
    uint32_t bits = 0;
    int nbits = 0;
    auto get = [&](int n) -> uint32_t {
        uint32_t v = 0;
        while (n-- > 0) {
            if (nbits == 0) {
                bits = (pos >= 0) ? src[size_t(pos--)] : 0u;
                nbits = 8;
            }
            v = (v << 1) | ((bits >> --nbits) & 1u);
        }
        return v;
    };
    size_t outp = out.size();
    static constexpr int kLens[] = {2, 3, 5, 8};
    while (outp > 0x100) {
        if (!get(1)) {
            out[--outp] = uint8_t(get(8));
            continue;
        }
        const uint32_t back = get(13) + 3;
        uint32_t n = 3;
        bool more = true;
        for (int b : kLens) {
            const uint32_t k = get(b);
            n += k;
            if (k != (1u << b) - 1u) {
                more = false;
                break;
            }
        }
        while (more) {
            const uint32_t k = get(8);
            n += k;
            if (k != 255) break;
        }
        for (uint32_t i = 0; i < n && outp > 0x100; i++) {
            const size_t src_idx = outp - 1 + back;
            out[outp - 1] = (src_idx < out.size()) ? out[src_idx] : 0u;
            outp--;
        }
    }
    return out;
}

struct CpkEntry {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t extract = 0;
};

bool load_cpk_index(const nxi::GameImage& game, const nxi::GameImage::Entry& cpk,
                    std::map<std::string, CpkEntry>& index, std::string& err) {
    uint8_t hdr[16] = {};
    if (game.read(cpk, 0, hdr, 16) != 16 || std::memcmp(hdr, "CPK ", 4) != 0) {
        err = "invalid CPK header";
        return false;
    }
    const uint64_t cpk_sz = le64(hdr + 8);
    if (cpk_sz < 0x20 || cpk_sz > 16u * 1024u * 1024u) {
        err = "bad CPK table size";
        return false;
    }
    std::vector<uint8_t> cpk_tbl(static_cast<size_t>(cpk_sz));
    if (game.read(cpk, 16, cpk_tbl.data(), cpk_tbl.size()) != cpk_tbl.size()) {
        err = "cannot read CPK header table";
        return false;
    }
    std::vector<UtfRow> hrows;
    if (!read_utf(std::move(cpk_tbl), hrows, err) || hrows.empty()) return false;
    auto toc_it = hrows[0].find("TocOffset");
    auto cnt_it = hrows[0].find("ContentOffset");
    if (toc_it == hrows[0].end()) {
        err = "CPK missing TocOffset";
        return false;
    }
    const uint64_t toc_off = toc_it->second.u;
    const uint64_t content_off = (cnt_it != hrows[0].end()) ? cnt_it->second.u : toc_off;
    const uint64_t base_off = std::min(toc_off, content_off);

    if (game.read(cpk, toc_off, hdr, 16) != 16 || std::memcmp(hdr, "TOC ", 4) != 0) {
        err = "CPK missing TOC block";
        return false;
    }
    const uint64_t toc_sz = le64(hdr + 8);
    if (toc_sz < 0x20 || toc_sz > 64u * 1024u * 1024u) {
        err = "bad CPK TOC size";
        return false;
    }
    std::vector<uint8_t> toc(static_cast<size_t>(toc_sz));
    if (game.read(cpk, toc_off + 16, toc.data(), toc.size()) != toc.size()) {
        err = "cannot read CPK TOC";
        return false;
    }
    std::vector<UtfRow> rows;
    if (!read_utf(std::move(toc), rows, err)) return false;

    for (const auto& r : rows) {
        auto fn_it = r.find("FileName");
        auto dn_it = r.find("DirName");
        auto fo_it = r.find("FileOffset");
        auto fs_it = r.find("FileSize");
        auto es_it = r.find("ExtractSize");
        if (fn_it == r.end() || fo_it == r.end() || fs_it == r.end()) continue;
        const std::string& dn = (dn_it != r.end()) ? dn_it->second.s : std::string();
        std::string full = dn.empty() ? fn_it->second.s : (dn + "/" + fn_it->second.s);
        full = to_upper(std::move(full));
        // Only retain the tiny subset of CPK paths needed for achievements to keep RAM minimal.
        if (full.find("MYPTABLE.BIN") != std::string::npos ||
            full.find("MYPAWARDMSG.BMD") != std::string::npos ||
            full.find("MYPALACE_INFO_AWARD_M022_") != std::string::npos) {
            CpkEntry e;
            e.offset = base_off + fo_it->second.u;
            e.size = fs_it->second.u;
            e.extract = (es_it != r.end()) ? es_it->second.u : e.size;
            index[full] = e;
        }
    }
    return true;
}

bool read_cpk_file(const nxi::GameImage& game, const nxi::GameImage::Entry& cpk, const CpkEntry& e,
                   std::vector<uint8_t>& out) {
    if (e.size == 0 || e.size > 16u * 1024u * 1024u) return false;
    std::vector<uint8_t> raw(static_cast<size_t>(e.size));
    if (game.read(cpk, e.offset, raw.data(), raw.size()) != raw.size()) return false;
    out = (e.extract != e.size) ? crilayla(raw) : std::move(raw);
    return true;
}

// ---- UTF-8 & P5 Glyph Decoding --------------------------------------------------------------------------------

void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(char(cp));
    } else if (cp < 0x800) {
        out.push_back(char(0xC0 | (cp >> 6)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(char(0xE0 | (cp >> 12)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    }
}

void decode_p5_glyph_pair(uint8_t lead, uint8_t trail, std::string& out) {
    if (lead == 0x80) {
        // Fullwidth / shifted ASCII glyph page (e.g. 0x80 0xA1 = 'A', 0x80 0xC4 = 'd' -> "Arcade Addict").
        if (trail >= 0x80 && trail <= 0xDE) out.push_back(char(trail - 0x60));
        return;
    }
    if (lead == 0x82) {
        if (trail == 0xC0) out.push_back(' ');
        else if (trail >= 0x80 && trail <= 0xDE) out.push_back(char(trail - 0x60));
        return;
    }
    if (lead == 0x83) {
        switch (trail) {
            case 0xE4: append_utf8(out, 0x00AB); return;  // opening guillemet
            case 0xF1: append_utf8(out, 0x00BB); return;  // closing guillemet
            case 0xF5: out.push_back('?'); return;
            case 0xB8: out.push_back('-'); return;
            default: return;
        }
    }
    if (lead == 0x84) {
        // Persona 5 Royal EU/US Latin-1 accented page (verified directly against EN/ES MYPAWARDMSG.BMD).
        // Offset table: trail = 0x95..0xB1 maps sequentially over lowercase accented vowels/consonants,
        // and 0x75..0x91 maps to uppercase equivalents.
        static const uint16_t kPage84[] = {
            // 0x80..0x8F
            0x00C0, 0x00C1, 0x00C2, 0x00C3, 0x00C4, 0x00C5, 0x00C6, 0x00C7,
            0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
            // 0x90..0x9F: D, N, O..O, x, O, U..U, Y, th, ss, a..e
            0x00D0, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00E0, 0x00E1, 0x00E2,
            0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7, 0x00E8, 0x00E9, 0x00EA,
            // 0xA0..0xAF: e, i..i, n, o..o, u..u
            0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF, 0x00F0, 0x00F1, 0x00F2,
            0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F7, 0x00F9, 0x00FA, 0x00FB,
            // 0xB0..0xB7
            0x00FC, 0x00FD, 0x00FE, 0x00FF, 0x00DF, 0x00A1, 0x00BF, 0x0153,
        };
        if (trail >= 0x80 && trail <= 0xB7) {
            append_utf8(out, kPage84[trail - 0x80]);
            return;
        }
    }
}

std::string collapse_and_trim(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    bool prev_space = true;
    for (char c : in) {
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
        } else {
            out.push_back(c);
            prev_space = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string decode_name_str(const uint8_t* raw, size_t max_len) {
    std::string out;
    for (size_t i = 0; i < max_len && raw[i] != 0; i++) {
        const uint8_t b = raw[i];
        if (b >= 0x20 && b < 0x7F) {
            out.push_back(char(b));
        } else if (b >= 0x80 && i + 1 < max_len && raw[i + 1] != 0) {
            const uint8_t trail = raw[++i];
            decode_p5_glyph_pair(b, trail, out);
        }
    }
    return collapse_and_trim(out);
}

std::string decode_bmd_text(const uint8_t* raw, size_t len, uint32_t goal) {
    std::string out;
    size_t i = 0;
    while (i < len) {
        const uint8_t b = raw[i];
        if (b == 0) break;
        if (b >= 0xF0) {
            // Goal parameter placeholder: 0xF2 0x44 0x02 0x01
            if (b == 0xF2 && i + 3 < len && raw[i + 1] == 0x44 && raw[i + 2] == 0x02 && raw[i + 3] == 0x01) {
                out += std::to_string(goal);
                i += 4;
                continue;
            }
            size_t n = size_t(b & 0x0F) * 2;
            if (n == 0) n = 2;
            i += n;
            continue;
        }
        if (b == '\n' || b == '\r') {
            out.push_back(' ');
            i++;
            continue;
        }
        if (b >= 0x20 && b < 0x7F) {
            out.push_back(char(b));
            i++;
            continue;
        }
        if (b >= 0x80 && i + 1 < len) {
            decode_p5_glyph_pair(b, raw[i + 1], out);
            i += 2;
            continue;
        }
        i++;
    }
    return collapse_and_trim(out);
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c >= 0x20) out.push_back(char(c));
    }
    return out;
}

// ---- DXT5 (BC3) Decoder & 4x Box Downsampler ------------------------------------------------------------------

void decode_rgb565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
    const uint8_t r5 = (c >> 11) & 0x1Fu;
    const uint8_t g6 = (c >> 5) & 0x3Fu;
    const uint8_t b5 = c & 0x1Fu;
    r = uint8_t((r5 << 3) | (r5 >> 2));
    g = uint8_t((g6 << 2) | (g6 >> 4));
    b = uint8_t((b5 << 3) | (b5 >> 2));
}

bool decode_dds_dxt5_to_96(const std::vector<uint8_t>& dds, std::vector<uint32_t>& out_argb) {
    if (dds.size() < 128 || std::memcmp(dds.data(), "DDS ", 4) != 0) return false;
    const uint32_t h = le32(dds.data() + 12);
    const uint32_t w = le32(dds.data() + 16);
    if (w == 0 || h == 0 || w > 1024 || h > 1024) return false;
    if (std::memcmp(dds.data() + 84, "DXT5", 4) != 0) return false;
    const uint32_t bx = (w + 3u) / 4u;
    const uint32_t by = (h + 3u) / 4u;
    const size_t need = 128ull + size_t(bx) * by * 16u;
    if (dds.size() < need) return false;

    std::vector<uint8_t> rgba(size_t(w) * h * 4u, 0);
    const uint8_t* ptr = dds.data() + 128;
    for (uint32_t ty = 0; ty < by; ty++) {
        for (uint32_t tx = 0; tx < bx; tx++, ptr += 16) {
            // Alpha block (8 bytes)
            uint8_t a[8];
            a[0] = ptr[0];
            a[1] = ptr[1];
            if (a[0] > a[1]) {
                for (int i = 1; i <= 6; i++) a[i + 1] = uint8_t(((7 - i) * a[0] + i * a[1]) / 7);
            } else {
                for (int i = 1; i <= 4; i++) a[i + 1] = uint8_t(((5 - i) * a[0] + i * a[1]) / 5);
                a[6] = 0;
                a[7] = 255;
            }
            uint64_t a_bits = 0;
            for (int i = 0; i < 6; i++) a_bits |= uint64_t(ptr[2 + i]) << (8 * i);

            // Color block (8 bytes)
            const uint16_t c0 = le16(ptr + 8);
            const uint16_t c1 = le16(ptr + 10);
            uint8_t r[4], g[4], b[4];
            decode_rgb565(c0, r[0], g[0], b[0]);
            decode_rgb565(c1, r[1], g[1], b[1]);
            r[2] = uint8_t((2 * r[0] + r[1] + 1) / 3);
            g[2] = uint8_t((2 * g[0] + g[1] + 1) / 3);
            b[2] = uint8_t((2 * b[0] + b[1] + 1) / 3);
            r[3] = uint8_t((r[0] + 2 * r[1] + 1) / 3);
            g[3] = uint8_t((g[0] + 2 * g[1] + 1) / 3);
            b[3] = uint8_t((b[0] + 2 * b[1] + 1) / 3);
            const uint32_t c_bits = le32(ptr + 12);

            for (uint32_t py = 0; py < 4; py++) {
                const uint32_t y = ty * 4 + py;
                if (y >= h) continue;
                for (uint32_t px = 0; px < 4; px++) {
                    const uint32_t x = tx * 4 + px;
                    if (x >= w) continue;
                    const uint32_t pi = py * 4 + px;
                    const uint32_t ai = uint32_t((a_bits >> (3 * pi)) & 7u);
                    const uint32_t ci = (c_bits >> (2 * pi)) & 3u;
                    uint8_t* dst = rgba.data() + (size_t(y) * w + x) * 4u;
                    dst[0] = r[ci];
                    dst[1] = g[ci];
                    dst[2] = b[ci];
                    dst[3] = a[ai];
                }
            }
        }
    }

    // Area-averaged box downsample to kIconOutDim x kIconOutDim ARGB (0xAARRGGBB for Android Bitmap)
    out_argb.assign(size_t(kIconOutDim) * kIconOutDim, 0u);
    for (uint32_t dy = 0; dy < kIconOutDim; dy++) {
        const uint32_t sy0 = (dy * h) / kIconOutDim;
        const uint32_t sy1 = std::max(sy0 + 1u, ((dy + 1u) * h) / kIconOutDim);
        for (uint32_t dx = 0; dx < kIconOutDim; dx++) {
            const uint32_t sx0 = (dx * w) / kIconOutDim;
            const uint32_t sx1 = std::max(sx0 + 1u, ((dx + 1u) * w) / kIconOutDim);
            uint64_t sr = 0, sg = 0, sb = 0, sa = 0, wt = 0, cnt = 0;
            for (uint32_t sy = sy0; sy < sy1 && sy < h; sy++) {
                for (uint32_t sx = sx0; sx < sx1 && sx < w; sx++) {
                    const uint8_t* s = rgba.data() + (size_t(sy) * w + sx) * 4u;
                    const uint32_t a = s[3];
                    sr += uint64_t(s[0]) * a;
                    sg += uint64_t(s[1]) * a;
                    sb += uint64_t(s[2]) * a;
                    sa += a;
                    wt += a;
                    cnt++;
                }
            }
            const uint8_t oa = cnt ? uint8_t(sa / cnt) : 0;
            const uint8_t or_ = wt ? uint8_t(sr / wt) : 0;
            const uint8_t og = wt ? uint8_t(sg / wt) : 0;
            const uint8_t ob = wt ? uint8_t(sb / wt) : 0;
            out_argb[size_t(dy) * kIconOutDim + dx] =
                (uint32_t(oa) << 24) | (uint32_t(or_) << 16) | (uint32_t(og) << 8) | uint32_t(ob);
        }
    }
    return true;
}

}  // namespace

bool extract_achievements(const nxi::GameImage& game, const std::string& out_dir, const std::string& lang_code,
                          std::string& error) {
    make_dir(out_dir);

    const nxi::GameImage::Entry* cpk = game.find("CPK/ALL_USEU.CPK");
    if (!cpk) cpk = game.find("CPK/ALL_JP.CPK");
    if (!cpk) cpk = game.find("CPK/ALL_ASIA.CPK");
    if (!cpk) cpk = game.find("CPK/ALL.CPK");
    if (!cpk) {
        error = "game file has no main CPK archive";
        return false;
    }

    std::map<std::string, CpkEntry> index;
    if (!load_cpk_index(game, *cpk, index, error)) return false;

    std::string lang = to_upper(lang_code);
    if (lang != "ES" && lang != "FR" && lang != "DE" && lang != "IT" && lang != "EN") lang = "EN";
    if (!index.count(lang + "/INIT/MYPTABLE.BIN")) {
        if (index.count("EN/INIT/MYPTABLE.BIN")) lang = "EN";
        else if (index.count("BASE/INIT/MYPTABLE.BIN")) lang = "BASE";
        else {
            error = "MYPTABLE.BIN not found in CPK";
            return false;
        }
    }

    // 1. Parse <LANG>/INIT/MYPTABLE.BIN (PAK v3: BE count, 32-byte name + BE size + payload)
    std::vector<uint8_t> pak;
    if (!read_cpk_file(game, *cpk, index[lang + "/INIT/MYPTABLE.BIN"], pak) || pak.size() < 4) {
        error = "failed to read " + lang + "/INIT/MYPTABLE.BIN";
        return false;
    }
    const uint32_t pak_cnt = be32(pak.data());
    std::map<std::string, std::pair<size_t, size_t>> entries;
    size_t pos = 4;
    for (uint32_t i = 0; i < pak_cnt && pos + 36 <= pak.size(); i++) {
        size_t nlen = 0;
        while (nlen < 32 && pak[pos + nlen] != 0) nlen++;
        std::string nm(reinterpret_cast<const char*>(pak.data() + pos), nlen);
        const uint32_t sz = be32(pak.data() + pos + 32);
        const size_t data_off = pos + 36;
        if (data_off + sz > pak.size()) break;
        entries[nm] = {data_off, sz};
        pos = data_off + sz;
    }

    auto dt_it = entries.find("mypAwardDataTable.mtd");
    auto nt_it = entries.find("mypAwardNameTable.mtd");
    if (dt_it == entries.end() || nt_it == entries.end()) {
        error = "MYPTABLE.BIN missing mypAwardDataTable.mtd or mypAwardNameTable.mtd";
        return false;
    }
    const uint8_t* dt = pak.data() + dt_it->second.first;
    const size_t dt_sz = dt_it->second.second;
    const uint8_t* nt = pak.data() + nt_it->second.first;
    const size_t nt_sz = nt_it->second.second;
    if (dt_sz < 24 || nt_sz < 24) {
        error = "award MTD tables too short";
        return false;
    }
    const uint32_t dt_off = be32(dt + 16);
    const uint32_t nt_off = be32(nt + 16);
    if (size_t(dt_off) + 16 > dt_sz || size_t(nt_off) + 16 > nt_sz) {
        error = "award MTD table offsets invalid";
        return false;
    }
    const uint32_t dt_cnt = be32(dt + dt_off + 8);
    const uint32_t nt_cnt = be32(nt + nt_off + 8);
    const uint32_t count = std::min<uint32_t>({uint32_t(kAwardCount), dt_cnt, nt_cnt});

    struct AwardRec {
        int id = 0;
        int cat = 0;
        int typ = 0;
        uint32_t pmed = 0;
        uint32_t goal = 0;
        std::string name;
        std::string desc;
    };
    std::vector<AwardRec> recs(count);
    for (uint32_t i = 0; i < count; i++) {
        const size_t doff = size_t(dt_off) + 16 + size_t(i) * 12;
        const size_t noff = size_t(nt_off) + 16 + size_t(i) * 64;
        if (doff + 12 > dt_sz || noff + 64 > nt_sz) break;
        recs[i].id = int(i);
        recs[i].cat = int8_t(dt[doff]);
        recs[i].typ = dt[doff + 1];
        recs[i].pmed = be32(dt + doff + 4);
        recs[i].goal = be32(dt + doff + 8);
        recs[i].name = decode_name_str(nt + noff, 64);
    }

    // 2. Parse <LANG>/MYPALACE/AWARD/MYPAWARDMSG.BMD (1GSM big-endian)
    std::string bmd_key = lang + "/MYPALACE/AWARD/MYPAWARDMSG.BMD";
    if (!index.count(bmd_key)) bmd_key = "EN/MYPALACE/AWARD/MYPAWARDMSG.BMD";
    std::vector<uint8_t> bmd;
    if (index.count(bmd_key) && read_cpk_file(game, *cpk, index[bmd_key], bmd) && bmd.size() >= 0x20 &&
        std::memcmp(bmd.data() + 8, "1GSM", 4) == 0) {
        const uint32_t entry_cnt = be32(bmd.data() + 0x18);
        for (uint32_t i = 0; i < entry_cnt && 0x20ull + (size_t(i) + 1) * 8 <= bmd.size(); i++) {
            const uint32_t eoff = be32(bmd.data() + 0x20 + size_t(i) * 8 + 4);
            const size_t base = 0x20 + size_t(eoff);
            if (base + 32 > bmd.size()) continue;
            char mname[25] = {};
            std::memcpy(mname, bmd.data() + base, 24);
            int msg_id = -1;
            if (std::sscanf(mname, "MSG_%d", &msg_id) != 1 || msg_id < 0 || uint32_t(msg_id) >= count) continue;
            const uint16_t pages = be16(bmd.data() + base + 24);
            const size_t tsz_off = base + 28 + size_t(pages) * 4;
            if (tsz_off + 4 > bmd.size()) continue;
            const uint32_t tsz = be32(bmd.data() + tsz_off);
            const size_t txt_off = tsz_off + 4;
            if (txt_off + tsz > bmd.size()) continue;
            recs[size_t(msg_id)].desc = decode_bmd_text(bmd.data() + txt_off, tsz, recs[size_t(msg_id)].goal);
        }
    }

    // 3. Write awards_meta.json atomically (52 active awards, skipping unused cat == -1 / #33)
    std::string json = "{\n  \"version\": 1,\n  \"lang\": \"" + lang + "\",\n  \"awards\": [\n";
    bool first = true;
    for (const auto& r : recs) {
        if (r.id == kUnusedAwardId || r.cat < 0) continue;
        if (!first) json += ",\n";
        first = false;
        json += "    {\"id\": " + std::to_string(r.id) +
                ", \"cat\": " + std::to_string(r.cat) +
                ", \"typ\": " + std::to_string(r.typ) +
                ", \"pmed\": " + std::to_string(r.pmed) +
                ", \"goal\": " + std::to_string(r.goal) +
                ", \"name\": \"" + json_escape(r.name) +
                "\", \"desc\": \"" + json_escape(r.desc) + "\"}";
    }
    json += "\n  ]\n}\n";
    if (!write_atomic(out_dir + "/awards_meta.json", json.data(), json.size(), error)) return false;

    // 4. Decode all 53 award/trophy DDS icons (DXT5 384x384 -> 96x96 ARGB) into icons_96.bin
    std::vector<uint8_t> bin;
    bin.reserve(12 + kAwardCount * (2 + kIconOutDim * kIconOutDim * 4));
    auto push_u32 = [&](uint32_t v) {
        bin.push_back(uint8_t(v & 0xFFu));
        bin.push_back(uint8_t((v >> 8) & 0xFFu));
        bin.push_back(uint8_t((v >> 16) & 0xFFu));
        bin.push_back(uint8_t((v >> 24) & 0xFFu));
    };
    bin.push_back('P'); bin.push_back('5'); bin.push_back('I'); bin.push_back('C');
    push_u32(uint32_t(kAwardCount));
    push_u32(kIconOutDim);

    std::vector<uint8_t> dds_buf;
    std::vector<uint32_t> argb;
    for (int id = 0; id < kAwardCount; id++) {
        char fname[64];
        std::snprintf(fname, sizeof fname, "MYPALACE/INFO/DDS/MYPALACE_INFO_AWARD_M022_%03d.DDS", 100 + id);
        std::string key = lang + "/" + fname;
        if (!index.count(key)) key = std::string("EN/") + fname;
        if (!index.count(key)) key = std::string("BASE/") + fname;

        bool ok = false;
        if (index.count(key) && read_cpk_file(game, *cpk, index[key], dds_buf)) {
            ok = decode_dds_dxt5_to_96(dds_buf, argb);
        }
        bin.push_back(uint8_t(id));
        bin.push_back(ok ? 1u : 0u);
        if (ok) {
            for (uint32_t px : argb) push_u32(px);
        }
    }
    if (!write_atomic(out_dir + "/icons_96.bin", bin.data(), bin.size(), error)) return false;

    return true;
}

}  // namespace p5r
