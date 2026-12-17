#include "nvn_spirv_opt.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace nx::nvn {

namespace {

template <typename Fn>
bool visit_fn_id_operands(uint32_t op, uint32_t* w, uint32_t wc, Fn&& fn) {
    switch (op) {
        case 0:  // OpNop
        case 8:  // OpLine (literals only for file/line/col; never modify)
        case 317:  // OpNoLine
        case 55: case 246: case 247: case 248: case 249: case 252: case 253: case 255:
            return true;
        case 12:  // OpExtInst: res_type, res_id, set, inst_lit, id_args...
            for (uint32_t p = 5; p < wc; p++) fn(w[p], p);
            return true;
        case 59:  // OpVariable: res_type, res_id, storage_lit [, init_id]
            if (wc >= 5) fn(w[4], 4);
            return true;
        case 61:  // OpLoad: res_type, res_id, ptr (bail out if MemoryOperands present: wc > 4)
            if (wc != 4) return false;
            fn(w[3], 3);
            return true;
        case 62:  // OpStore: ptr, obj (bail out if MemoryOperands present: wc > 3)
            if (wc != 3) return false;
            fn(w[1], 1);
            fn(w[2], 2);
            return true;
        case 79:  // OpVectorShuffle: res_type, res_id, v1, v2, lit_comps...
            if (wc < 5) return false;
            fn(w[3], 3);
            fn(w[4], 4);
            return true;
        case 81:  // OpCompositeExtract: res_type, res_id, composite, lit_indices...
            if (wc < 4) return false;
            fn(w[3], 3);
            return true;
        case 82:  // OpCompositeInsert: res_type, res_id, object, composite, lit_indices...
            if (wc < 5) return false;
            fn(w[3], 3);
            fn(w[4], 4);
            return true;
        case 83:  // OpCopyObject: res_type, res_id, operand
            if (wc != 4) return false;
            fn(w[3], 3);
            return true;
        case 87: case 88: case 91: case 92: case 95: case 98:
            // OpImageSample{Implicit,Explicit}Lod, Proj{Implicit,Explicit}Lod, OpImageFetch, OpImageRead
            if (wc < 5) return false;
            fn(w[3], 3);
            fn(w[4], 4);
            for (uint32_t p = 6; p < wc; p++) fn(w[p], p);  // w[5] is ImageOperands bitmask
            return true;
        case 89: case 90: case 93: case 94: case 96: case 97:
            // OpImageSampleDref*, ProjDref*, OpImageGather, OpImageDrefGather
            if (wc < 6) return false;
            fn(w[3], 3);
            fn(w[4], 4);
            fn(w[5], 5);
            for (uint32_t p = 7; p < wc; p++) fn(w[p], p);  // w[6] is ImageOperands bitmask
            return true;
        case 99:  // OpImageWrite: img, coord, texel [, image_operands, id_args...]
            if (wc < 4) return false;
            fn(w[1], 1);
            fn(w[2], 2);
            fn(w[3], 3);
            for (uint32_t p = 5; p < wc; p++) fn(w[p], p);
            return true;
        case 250:  // OpBranchConditional: cond, true_bb, false_bb [, weights...]
            if (wc < 4) return false;
            fn(w[1], 1);
            return true;
        case 251:  // OpSwitch: selector, default_bb, (lit, target_bb)...
            if (wc < 3) return false;
            fn(w[1], 1);
            return true;
        case 254:  // OpReturnValue: val
            if (wc != 2) return false;
            fn(w[1], 1);
            return true;
        case 245:  // OpPhi: res_type, res_id, val0, bb0, val1, bb1, ...
            for (uint32_t p = 3; p + 1 < wc; p += 2) fn(w[p], p);
            return true;
        case 65: case 66: case 80: case 100: case 103: case 104: case 105: case 106: case 107:
        case 109: case 110: case 111: case 112: case 113: case 114: case 115: case 116: case 117: case 118:
        case 124:
        case 126: case 127: case 128: case 129: case 130: case 131: case 132: case 133: case 134: case 135: case 136:
        case 137: case 138: case 139: case 140: case 141: case 142: case 143: case 144: case 145: case 146: case 147:
        case 148:
        case 154: case 155: case 156: case 157:
        case 164: case 165: case 166: case 167: case 168: case 169: case 170: case 171: case 172: case 173: case 174:
        case 175: case 176: case 177: case 178: case 179: case 180: case 181: case 182: case 183: case 184: case 185:
        case 186: case 187: case 188: case 189: case 190: case 191:
        case 194: case 195: case 196: case 197: case 198: case 199: case 200: case 201: case 202: case 203: case 204:
        case 205:
        case 207: case 208: case 209:
            for (uint32_t p = 3; p < wc; p++) fn(w[p], p);
            return true;
        default:
            return false;
    }
}

bool dce_has_res_type_and_id(uint32_t op) {
    switch (op) {
        case 0: case 8: case 62: case 99: case 246: case 247: case 248: case 249: case 250: case 251: case 252:
        case 253: case 254: case 255: case 317:
            return false;
        default:
            return true;
    }
}

bool is_pure_dce_op(uint32_t op) {
    if (op == 65 || op == 66 || op == 79 || op == 80 || op == 81 || op == 82 || op == 83 || op == 124)
        return true;
    if (op >= 109 && op <= 118) return true;
    if (op >= 126 && op <= 148) return true;
    if (op >= 154 && op <= 157) return true;
    if (op >= 164 && op <= 191) return true;
    if (op >= 194 && op <= 205) return true;
    return false;
}

bool is_commutative_binary_op(uint32_t op) {
    switch (op) {
        case 128: case 129: case 132: case 133:  // OpIAdd, OpFAdd, OpIMul, OpFMul
        case 164: case 165: case 166: case 167:  // OpLogicalEqual, NotEqual, Or, And
        case 170: case 171:                      // OpIEqual, OpINotEqual
        case 180: case 181: case 182: case 183:  // OpFOrdEqual, FUnordEqual, FOrdNotEqual, FUnordNotEqual
        case 197: case 198: case 199:            // OpBitwiseOr, OpBitwiseXor, OpBitwiseAnd
            return true;
        default:
            return false;
    }
}

bool is_pure_glsl_ext(uint32_t ext) {
    // Excludes Modf (35), Frexp (51), and InterpolateAt* (76..78).
    return (ext >= 1 && ext <= 34) || ext == 36 || (ext >= 37 && ext <= 50) ||
           (ext >= 52 && ext <= 75) || (ext >= 79 && ext <= 81);
}

struct GvnKey {
    uint32_t op;
    uint32_t res_type;
    uint32_t n;
    uint32_t args[8];
    bool operator==(const GvnKey& o) const {
        if (op != o.op || res_type != o.res_type || n != o.n) return false;
        for (uint32_t i = 0; i < n; i++)
            if (args[i] != o.args[i]) return false;
        return true;
    }
};

struct GvnKeyHash {
    size_t operator()(const GvnKey& k) const noexcept {
        uint64_t h = (uint64_t(k.op) << 32) ^ k.res_type ^ (uint64_t(k.n) << 17);
        for (uint32_t i = 0; i < k.n; i++) {
            h ^= uint64_t(k.args[i]) + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        }
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdull;
        h ^= h >> 33;
        return size_t(h);
    }
};

}  // namespace

bool optimize_spirv_dce(std::vector<uint32_t>& words) {
    if (words.size() < 5 || words[0] != 0x07230203u) return false;
    const uint32_t bound = words[3];
    if (bound == 0 || bound > (1u << 22)) return false;

    struct RawInst {
        size_t off;
        uint32_t op;
        uint32_t wc;
    };
    std::vector<RawInst> insts;
    insts.reserve(words.size() / 4);

    uint32_t fn_cnt = 0;
    bool in_fn = false;
    uint32_t dummy_sink = 0;
    for (size_t i = 5; i < words.size();) {
        const uint32_t wc = words[i] >> 16;
        const uint32_t op = words[i] & 0xFFFFu;
        if (wc == 0 || i + wc > words.size()) return false;
        if (op == 54) {
            if (in_fn) return false;
            fn_cnt++;
            in_fn = true;
        } else if (op == 56) {
            if (!in_fn) return false;
            in_fn = false;
        } else if (in_fn) {
            if (!visit_fn_id_operands(op, &words[i], wc, [&](uint32_t& id, uint32_t) { dummy_sink ^= id; }))
                return false;
        }
        insts.push_back({i, op, wc});
        i += wc;
    }
    (void)dummy_sink;
    if (fn_cnt != 1 || in_fn) return false;

    struct Block {
        uint32_t label = 0;
        size_t start = 0;
        size_t end = 0;
    };
    std::vector<Block> bbs;
    std::vector<int32_t> label_to_bb(bound, -1);
    std::vector<int32_t> bb_of(insts.size(), -1);
    std::vector<uint8_t> decorated(bound, 0);
    std::vector<uint8_t> block_type(bound, 0);
    std::vector<uint8_t> buffer_block_type(bound, 0);
    std::vector<uint32_t> ptr_elem(bound, 0);
    std::vector<uint32_t> vec_len(bound, 0);
    std::vector<uint32_t> res_type(bound, 0);
    std::vector<uint8_t> const_bool(bound, 0);  // 1 = OpConstantFalse, 2 = OpConstantTrue
    std::vector<int32_t> var_index(bound, -1);
    std::vector<uint8_t> imm_ptr(bound, 0);

    struct FuncVar {
        uint32_t id;
        size_t inst_idx;
        uint32_t elem_type;
    };
    std::vector<FuncVar> func_vars;

    uint32_t glsl_id = 0;
    int32_t cur_bb = -1;
    in_fn = false;
    for (size_t idx = 0; idx < insts.size(); idx++) {
        const auto& ins = insts[idx];
        const uint32_t* w = &words[ins.off];
        if (ins.op == 54) {
            in_fn = true;
            cur_bb = -1;
            continue;
        }
        if (ins.op == 56) {
            if (cur_bb >= 0) bbs[size_t(cur_bb)].end = idx;
            in_fn = false;
            cur_bb = -1;
            continue;
        }
        if (!in_fn) {
            if (ins.op == 11 && ins.wc >= 3) {
                if (std::strcmp(reinterpret_cast<const char*>(w + 2), "GLSL.std.450") == 0) glsl_id = w[1];
            } else if ((ins.op == 71 || ins.op == 72 || ins.op == 332 || ins.op == 5632) && ins.wc >= 2 &&
                       w[1] < bound) {
                decorated[w[1]] = 1;
                if (ins.op == 71 && ins.wc >= 3) {
                    if (w[2] == 2) block_type[w[1]] = 1;
                    else if (w[2] == 3) buffer_block_type[w[1]] = 1;
                }
            } else if (ins.op == 23 && ins.wc == 4 && w[1] < bound) {
                vec_len[w[1]] = w[3];
            } else if (ins.op == 32 && ins.wc >= 4 && w[1] < bound) {
                ptr_elem[w[1]] = w[3];
            } else if ((ins.op == 1 || ins.op == 41 || ins.op == 42 || ins.op == 43 || ins.op == 44 ||
                        ins.op == 46 || ins.op == 48 || ins.op == 49 || ins.op == 50 || ins.op == 51 ||
                        ins.op == 52 || ins.op == 55 || ins.op == 59) &&
                       ins.wc >= 3 && w[2] < bound) {
                res_type[w[2]] = w[1];
                if (ins.op == 41) const_bool[w[2]] = 2;       // OpConstantTrue
                else if (ins.op == 42) const_bool[w[2]] = 1;  // OpConstantFalse
                if (ins.op == 59 && ins.wc >= 4) {
                    if (w[3] == 1) {
                        imm_ptr[w[2]] = 1;  // StorageClass Input
                    } else if (w[3] == 2 && w[1] < bound) {
                        const uint32_t et = ptr_elem[w[1]];
                        if (et < bound && block_type[et] && !buffer_block_type[et]) imm_ptr[w[2]] = 1;
                    }
                }
            }
        } else {
            if (ins.op == 248 && ins.wc >= 2 && w[1] < bound) {
                if (cur_bb >= 0) bbs[size_t(cur_bb)].end = idx;
                cur_bb = int32_t(bbs.size());
                label_to_bb[w[1]] = cur_bb;
                bbs.push_back({w[1], idx, idx});
            }
            if (cur_bb >= 0) bb_of[idx] = cur_bb;
            if (dce_has_res_type_and_id(ins.op) && ins.wc >= 3 && w[2] < bound) {
                res_type[w[2]] = w[1];
            }
            if (ins.op == 59 && ins.wc == 4 && w[3] == 7 && w[1] < bound && w[2] < bound) {
                var_index[w[2]] = int32_t(func_vars.size());
                func_vars.push_back({w[2], idx, ptr_elem[w[1]]});
            }
        }
    }
    if (bbs.empty()) return false;

    const size_t nbb = bbs.size();
    std::vector<std::vector<int32_t>> succs(nbb), preds(nbb);
    for (size_t b = 0; b < nbb; b++) {
        if (bbs[b].end <= bbs[b].start) continue;
        const auto& term = insts[bbs[b].end - 1];
        const uint32_t* tw = &words[term.off];
        auto add_edge = [&](uint32_t lbl) {
            if (lbl < bound && label_to_bb[lbl] >= 0) {
                const int32_t tb = label_to_bb[lbl];
                succs[b].push_back(tb);
                preds[size_t(tb)].push_back(int32_t(b));
            }
        };
        if (term.op == 249 && term.wc >= 2) {
            add_edge(tw[1]);
        } else if (term.op == 250 && term.wc >= 4) {
            add_edge(tw[2]);
            if (tw[3] != tw[2]) add_edge(tw[3]);
        } else if (term.op == 251 && term.wc >= 3) {
            add_edge(tw[2]);
            for (uint32_t k = 4; k < term.wc; k += 2) add_edge(tw[k]);
        }
    }

    std::vector<uint8_t> vis(nbb, 0);
    std::vector<int32_t> post;
    post.reserve(nbb);
    {
        std::vector<std::pair<int32_t, size_t>> st;
        st.push_back({0, 0});
        vis[0] = 1;
        while (!st.empty()) {
            int32_t u = st.back().first;
            size_t& si = st.back().second;
            if (si < succs[size_t(u)].size()) {
                int32_t v = succs[size_t(u)][si++];
                if (!vis[size_t(v)]) {
                    vis[size_t(v)] = 1;
                    st.push_back({v, 0});
                }
            } else {
                st.pop_back();
                post.push_back(u);
            }
        }
    }
    std::vector<int32_t> rpo(post.rbegin(), post.rend());
    std::vector<int32_t> rpo_num(nbb, -1);
    for (size_t i = 0; i < rpo.size(); i++) rpo_num[size_t(rpo[i])] = int32_t(i);

    std::vector<int32_t> idom(nbb, -1);
    idom[0] = 0;
    auto intersect = [&](int32_t b1, int32_t b2) {
        while (b1 != b2) {
            while (rpo_num[size_t(b1)] > rpo_num[size_t(b2)]) b1 = idom[size_t(b1)];
            while (rpo_num[size_t(b2)] > rpo_num[size_t(b1)]) b2 = idom[size_t(b2)];
        }
        return b1;
    };
    bool dom_changed = true;
    while (dom_changed) {
        dom_changed = false;
        for (size_t i = 1; i < rpo.size(); i++) {
            const int32_t b = rpo[i];
            int32_t new_idom = -1;
            for (int32_t p : preds[size_t(b)]) {
                if (rpo_num[size_t(p)] >= 0 && idom[size_t(p)] >= 0) {
                    new_idom = (new_idom < 0) ? p : intersect(p, new_idom);
                }
            }
            if (new_idom >= 0 && idom[size_t(b)] != new_idom) {
                idom[size_t(b)] = new_idom;
                dom_changed = true;
            }
        }
    }
    auto dominates = [&](int32_t a, int32_t b) -> bool {
        if (a < 0 || b < 0 || rpo_num[size_t(a)] < 0 || rpo_num[size_t(b)] < 0) return false;
        if (a == b) return true;
        int32_t cur = b;
        size_t guard = 0;
        while (cur != 0 && cur >= 0 && guard++ <= nbb) {
            cur = idom[size_t(cur)];
            if (cur == a) return true;
        }
        return false;
    };

    std::vector<uint32_t> work = words;
    std::vector<uint8_t> dead_inst(insts.size(), 0);
    std::vector<uint32_t> remap(bound, 0);

    auto apply_remap = [&]() -> bool {
        for (uint32_t id = 0; id < bound; id++) {
            if (!remap[id]) continue;
            uint32_t cur = remap[id];
            uint32_t steps = 0;
            while (cur < bound && remap[cur] != 0) {
                cur = remap[cur];
                if (++steps >= 64) return false;
            }
            remap[id] = cur;
        }
        for (size_t idx = 0; idx < insts.size(); idx++) {
            if (bb_of[idx] < 0 || dead_inst[idx]) continue;
            const auto& ins = insts[idx];
            visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t) {
                if (id < bound && remap[id] != 0) id = remap[id];
            });
        }
        std::fill(remap.begin(), remap.end(), 0u);
        return true;
    };

    // Pass A: Clean Function-var local store-to-load forward + dead-store + dominator single-store mem2reg (2 rounds).
    if (!func_vars.empty()) {
        std::vector<uint8_t> clean_fv(func_vars.size(), 0);
        for (int round = 0; round < 2; round++) {
            struct VarUse {
                size_t inst_idx;
                int32_t bb;
                uint32_t op;
                uint32_t pos;
                uint32_t wc;
            };
            std::vector<std::vector<VarUse>> fv_uses(func_vars.size());
            for (size_t idx = 0; idx < insts.size(); idx++) {
                if (bb_of[idx] < 0 || dead_inst[idx]) continue;
                const auto& ins = insts[idx];
                if (ins.op == 59) continue;
                visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t pos) {
                    if (id < bound && var_index[id] >= 0) {
                        const size_t vi = size_t(var_index[id]);
                        if (!dead_inst[func_vars[vi].inst_idx])
                            fv_uses[vi].push_back({idx, bb_of[idx], ins.op, pos, ins.wc});
                    }
                });
            }
            std::fill(clean_fv.begin(), clean_fv.end(), 0);
            for (size_t vi = 0; vi < func_vars.size(); vi++) {
                const FuncVar& fv = func_vars[vi];
                if (dead_inst[fv.inst_idx] || decorated[fv.id] || fv.elem_type == 0) continue;
                bool clean = true;
                for (const VarUse& u : fv_uses[vi]) {
                    if (!((u.op == 62 && u.pos == 1 && u.wc == 3) || (u.op == 61 && u.pos == 3 && u.wc == 4))) {
                        clean = false;
                        break;
                    }
                }
                clean_fv[vi] = clean ? 1 : 0;
            }

            bool any_local = false;
            std::vector<uint32_t> cur_val(func_vars.size(), 0);
            std::vector<size_t> last_store(func_vars.size(), SIZE_MAX);
            std::vector<size_t> touched;
            for (int32_t b : rpo) {
                touched.clear();
                for (size_t idx = bbs[size_t(b)].start; idx < bbs[size_t(b)].end; idx++) {
                    if (dead_inst[idx]) continue;
                    const auto& ins = insts[idx];
                    uint32_t* w = &work[ins.off];
                    if (ins.op == 62 && ins.wc == 3 && w[1] < bound && var_index[w[1]] >= 0) {
                        const size_t vi = size_t(var_index[w[1]]);
                        if (!clean_fv[vi]) continue;
                        if (last_store[vi] != SIZE_MAX) dead_inst[last_store[vi]] = 1;
                        uint32_t v = w[2];
                        uint32_t steps = 0;
                        while (v < bound && remap[v] && ++steps < 64) v = remap[v];
                        if (cur_val[vi] == 0) touched.push_back(vi);
                        cur_val[vi] = v;
                        last_store[vi] = idx;
                    } else if (ins.op == 61 && ins.wc == 4 && w[3] < bound && var_index[w[3]] >= 0) {
                        const size_t vi = size_t(var_index[w[3]]);
                        if (!clean_fv[vi]) continue;
                        if (cur_val[vi] != 0 && w[2] < bound && !decorated[w[2]] && w[1] == func_vars[vi].elem_type &&
                            cur_val[vi] < bound && res_type[cur_val[vi]] == func_vars[vi].elem_type) {
                            remap[w[2]] = cur_val[vi];
                            dead_inst[idx] = 1;
                            any_local = true;
                        } else {
                            last_store[vi] = SIZE_MAX;
                        }
                    }
                }
                for (size_t vi : touched) {
                    cur_val[vi] = 0;
                    last_store[vi] = SIZE_MAX;
                }
            }
            if (any_local && !apply_remap()) return false;

            for (auto& v : fv_uses) v.clear();
            for (size_t idx = 0; idx < insts.size(); idx++) {
                if (bb_of[idx] < 0 || dead_inst[idx]) continue;
                const auto& ins = insts[idx];
                if (ins.op == 59) continue;
                visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t pos) {
                    if (id < bound && var_index[id] >= 0) {
                        const size_t vi = size_t(var_index[id]);
                        if (clean_fv[vi] && !dead_inst[func_vars[vi].inst_idx])
                            fv_uses[vi].push_back({idx, bb_of[idx], ins.op, pos, ins.wc});
                    }
                });
            }
            bool any_prom = false;
            for (size_t vi = 0; vi < func_vars.size(); vi++) {
                if (!clean_fv[vi] || dead_inst[func_vars[vi].inst_idx]) continue;
                const FuncVar& fv = func_vars[vi];
                size_t store_cnt = 0, store_idx = 0;
                int32_t store_bb = -1;
                size_t load_cnt = 0;
                for (const VarUse& u : fv_uses[vi]) {
                    if (u.op == 62) {
                        store_cnt++;
                        store_idx = u.inst_idx;
                        store_bb = u.bb;
                    } else if (u.op == 61) {
                        load_cnt++;
                    }
                }
                if (load_cnt == 0) {
                    dead_inst[fv.inst_idx] = 1;
                    for (const VarUse& u : fv_uses[vi])
                        if (u.op == 62) dead_inst[u.inst_idx] = 1;
                    any_prom = true;
                } else if (store_cnt == 1) {
                    const uint32_t s_val = work[insts[store_idx].off + 2];
                    if (s_val >= bound || res_type[s_val] != fv.elem_type) continue;
                    bool ok_loads = true;
                    for (const VarUse& u : fv_uses[vi]) {
                        if (u.op != 61) continue;
                        const uint32_t l_type = work[insts[u.inst_idx].off + 1];
                        const uint32_t l_id = work[insts[u.inst_idx].off + 2];
                        if (l_id >= bound || decorated[l_id] || l_type != fv.elem_type) {
                            ok_loads = false;
                            break;
                        }
                        if (u.bb == store_bb) {
                            if (u.inst_idx <= store_idx) {
                                ok_loads = false;
                                break;
                            }
                        } else if (!dominates(store_bb, u.bb)) {
                            ok_loads = false;
                            break;
                        }
                    }
                    if (!ok_loads) continue;
                    dead_inst[fv.inst_idx] = 1;
                    dead_inst[store_idx] = 1;
                    for (const VarUse& u : fv_uses[vi]) {
                        if (u.op != 61) continue;
                        const uint32_t l_id = work[insts[u.inst_idx].off + 2];
                        remap[l_id] = s_val;
                        dead_inst[u.inst_idx] = 1;
                        any_prom = true;
                    }
                }
            }
            if (any_prom && !apply_remap()) return false;
            if (!any_local && !any_prom) break;
        }
    }

    // Pass B: Iterative dominator-tree GVN/CSE + exact IEEE-754/NaN-safe local algebraic folds.
    std::vector<std::vector<int32_t>> dom_children(nbb);
    for (size_t i = 1; i < rpo.size(); i++) {
        const int32_t b = rpo[i];
        if (idom[size_t(b)] >= 0) dom_children[size_t(idom[size_t(b)])].push_back(b);
    }

    std::vector<size_t> def_inst(bound, SIZE_MAX);
    for (size_t idx = 0; idx < insts.size(); idx++) {
        if (bb_of[idx] < 0 || dead_inst[idx]) continue;
        const auto& ins = insts[idx];
        const uint32_t* w = &work[ins.off];
        if (dce_has_res_type_and_id(ins.op) && ins.wc >= 3 && w[2] < bound) def_inst[w[2]] = idx;
        if ((ins.op == 65 || ins.op == 66) && ins.wc >= 4 && w[2] < bound && w[3] < bound && imm_ptr[w[3]])
            imm_ptr[w[2]] = 1;
    }

    auto resolve_id = [&](uint32_t id) -> uint32_t {
        uint32_t steps = 0;
        while (id < bound && remap[id] != 0 && ++steps < 64) id = remap[id];
        return id;
    };
    auto value_available = [&](uint32_t val, size_t use_idx, int32_t use_bb, uint32_t expected_type) -> bool {
        if (val == 0 || val >= bound || res_type[val] != expected_type) return false;
        const size_t di = def_inst[val];
        if (di == SIZE_MAX) return true;  // global constant / parameter / global var
        if (dead_inst[di] || di >= use_idx) return false;
        return dominates(bb_of[di], use_bb);
    };

    std::unordered_map<GvnKey, uint32_t, GvnKeyHash> gvn_table;
    gvn_table.reserve(insts.size() / 2 + 16);
    std::vector<GvnKey> undo_keys;
    undo_keys.reserve(insts.size() / 2 + 16);

    struct DomFrame {
        int32_t bb;
        size_t child_idx;
        size_t undo_mark;
        bool entered;
    };
    std::vector<DomFrame> dom_stack;
    dom_stack.push_back({0, 0, 0, false});
    bool any_gvn = false;

    while (!dom_stack.empty()) {
        DomFrame& fr = dom_stack.back();
        if (!fr.entered) {
            fr.entered = true;
            fr.undo_mark = undo_keys.size();
            const Block& blk = bbs[size_t(fr.bb)];
            for (size_t idx = blk.start; idx < blk.end; idx++) {
                if (dead_inst[idx]) continue;
                const auto& ins = insts[idx];
                uint32_t* w = &work[ins.off];
                visit_fn_id_operands(ins.op, w, ins.wc, [&](uint32_t& id, uint32_t) {
                    id = resolve_id(id);
                });
                if ((ins.op == 65 || ins.op == 66) && ins.wc >= 4 && w[2] < bound && w[3] < bound && imm_ptr[w[3]])
                    imm_ptr[w[2]] = 1;
                if (!dce_has_res_type_and_id(ins.op) || ins.wc < 4 || w[2] >= bound || decorated[w[2]]) continue;

                uint32_t folded = 0;
                if (ins.op == 83 && ins.wc == 4) {
                    // OpCopyObject(x) -> x
                    if (value_available(w[3], idx, fr.bb, w[1])) folded = w[3];
                } else if (ins.op == 81 && ins.wc == 5 && w[3] < bound && def_inst[w[3]] != SIZE_MAX) {
                    // OpCompositeExtract(OpCompositeConstruct(..., x_k, ...), k) -> x_k
                    const size_t cidx = def_inst[w[3]];
                    const auto& cins = insts[cidx];
                    const uint32_t elem_k = w[4];
                    const uint32_t ct = work[cins.off + 1];
                    if (cins.op == 80 && cidx < idx && !dead_inst[cidx] && 3u + elem_k < cins.wc &&
                        ct < bound && (vec_len[ct] == 0 || cins.wc == 3u + vec_len[ct]) &&
                        dominates(bb_of[cidx], fr.bb)) {
                        const uint32_t elem_id = resolve_id(work[cins.off + 3u + elem_k]);
                        if (value_available(elem_id, idx, fr.bb, w[1])) folded = elem_id;
                    }
                } else if ((ins.op == 127 || ins.op == 168 || ins.op == 200) && ins.wc == 4 &&
                           w[3] < bound && def_inst[w[3]] != SIZE_MAX) {
                    // OpFNegate(OpFNegate(x)), OpLogicalNot(OpLogicalNot(x)), OpNot(OpNot(x)) -> x
                    const size_t pidx = def_inst[w[3]];
                    const auto& pins = insts[pidx];
                    if (pins.op == ins.op && pins.wc == 4 && pidx < idx && !dead_inst[pidx]) {
                        const uint32_t orig = resolve_id(work[pins.off + 3]);
                        if (value_available(orig, idx, fr.bb, w[1])) folded = orig;
                    }
                } else if (ins.op == 124 && ins.wc == 4 && w[3] < bound && def_inst[w[3]] != SIZE_MAX) {
                    // OpBitcast(T, OpBitcast(U, x)) -> x when type(x) == T
                    const size_t pidx = def_inst[w[3]];
                    const auto& pins = insts[pidx];
                    if (pins.op == 124 && pins.wc == 4 && pidx < idx && !dead_inst[pidx]) {
                        const uint32_t orig = resolve_id(work[pins.off + 3]);
                        if (value_available(orig, idx, fr.bb, w[1])) folded = orig;
                    }
                } else if (ins.op == 169 && ins.wc == 6) {
                    // OpSelect(c, x, x) -> x; OpSelect(true, a, b) -> a; OpSelect(false, a, b) -> b
                    if (w[4] == w[5] && value_available(w[4], idx, fr.bb, w[1])) {
                        folded = w[4];
                    } else if (w[3] < bound && const_bool[w[3]] == 2 && value_available(w[4], idx, fr.bb, w[1])) {
                        folded = w[4];
                    } else if (w[3] < bound && const_bool[w[3]] == 1 && value_available(w[5], idx, fr.bb, w[1])) {
                        folded = w[5];
                    }
                } else if (ins.op == 80 && w[1] < bound && vec_len[w[1]] >= 2 && ins.wc == 3u + vec_len[w[1]]) {
                    // Identity OpCompositeConstruct(Extract(v, 0), ..., Extract(v, N-1)) -> v
                    uint32_t base_vec = 0;
                    bool ok_id = true;
                    for (uint32_t k = 0; k < vec_len[w[1]]; k++) {
                        const uint32_t comp = w[3 + k];
                        if (comp >= bound || def_inst[comp] == SIZE_MAX) { ok_id = false; break; }
                        const size_t eidx = def_inst[comp];
                        const auto& eins = insts[eidx];
                        if (eins.op != 81 || eins.wc != 5 || dead_inst[eidx] || work[eins.off + 4] != k) {
                            ok_id = false;
                            break;
                        }
                        const uint32_t src = resolve_id(work[eins.off + 3]);
                        if (k == 0) base_vec = src;
                        else if (src != base_vec) { ok_id = false; break; }
                    }
                    if (ok_id && value_available(base_vec, idx, fr.bb, w[1])) folded = base_vec;
                } else if (ins.op == 79 && w[1] < bound && vec_len[w[1]] >= 2 && ins.wc == 5u + vec_len[w[1]]) {
                    // Identity OpVectorShuffle(v1, v2, 0..N-1) -> v1 or (N1..N1+N-1) -> v2
                    const uint32_t n = vec_len[w[1]];
                    const uint32_t n1 = (w[3] < bound && res_type[w[3]] < bound) ? vec_len[res_type[w[3]]] : 0u;
                    bool id_v1 = (w[3] < bound && res_type[w[3]] == w[1]);
                    bool id_v2 = (n1 > 0 && w[4] < bound && res_type[w[4]] == w[1]);
                    for (uint32_t k = 0; k < n && (id_v1 || id_v2); k++) {
                        if (w[5 + k] != k) id_v1 = false;
                        if (w[5 + k] != n1 + k) id_v2 = false;
                    }
                    if (id_v1 && value_available(w[3], idx, fr.bb, w[1])) folded = w[3];
                    else if (id_v2 && value_available(w[4], idx, fr.bb, w[1])) folded = w[4];
                }

                if (folded) {
                    remap[w[2]] = folded;
                    dead_inst[idx] = 1;
                    any_gvn = true;
                    continue;
                }

                GvnKey key{};
                bool eligible = false;
                if ((ins.op == 65 || ins.op == 66) && ins.wc - 3 <= 8) {
                    key.op = 65;
                    key.res_type = w[1];
                    key.n = ins.wc - 3;
                    for (uint32_t k = 0; k < key.n; k++) key.args[k] = w[3 + k];
                    eligible = true;
                } else if (ins.op == 61 && ins.wc == 4 && w[3] < bound && imm_ptr[w[3]]) {
                    key.op = 61;
                    key.res_type = w[1];
                    key.n = 1;
                    key.args[0] = w[3];
                    eligible = true;
                } else if (is_pure_dce_op(ins.op) && ins.op != 65 && ins.op != 66 && ins.wc - 3 <= 8) {
                    key.op = ins.op;
                    key.res_type = w[1];
                    key.n = ins.wc - 3;
                    for (uint32_t k = 0; k < key.n; k++) key.args[k] = w[3 + k];
                    if (key.n == 2 && is_commutative_binary_op(ins.op) && key.args[0] > key.args[1]) {
                        std::swap(key.args[0], key.args[1]);
                    }
                    eligible = true;
                } else if (ins.op == 12 && ins.wc >= 6 && ins.wc - 4 <= 8 && glsl_id && w[3] == glsl_id &&
                           is_pure_glsl_ext(w[4])) {
                    key.op = 12;
                    key.res_type = w[1];
                    key.n = ins.wc - 4;
                    for (uint32_t k = 0; k < key.n; k++) key.args[k] = w[4 + k];
                    eligible = true;
                }
                if (!eligible) continue;

                auto it = gvn_table.find(key);
                if (it != gvn_table.end()) {
                    const uint32_t rep = it->second;
                    if (value_available(rep, idx, fr.bb, w[1])) {
                        remap[w[2]] = rep;
                        dead_inst[idx] = 1;
                        any_gvn = true;
                    }
                } else {
                    gvn_table.emplace(key, w[2]);
                    undo_keys.push_back(key);
                }
            }
        }
        if (fr.child_idx < dom_children[size_t(fr.bb)].size()) {
            const int32_t ch = dom_children[size_t(fr.bb)][fr.child_idx++];
            dom_stack.push_back({ch, 0, 0, false});
        } else {
            while (undo_keys.size() > fr.undo_mark) {
                gvn_table.erase(undo_keys.back());
                undo_keys.pop_back();
            }
            dom_stack.pop_back();
        }
    }
    if (any_gvn && !apply_remap()) return false;

    // Pass C: Iterative pure-SSA DCE (up to 8 passes).
    std::vector<uint32_t> use_cnt(bound, 0);
    for (int pass = 0; pass < 8; pass++) {
        std::fill(use_cnt.begin(), use_cnt.end(), 0u);
        for (size_t idx = 0; idx < insts.size(); idx++) {
            if (bb_of[idx] < 0 || dead_inst[idx]) continue;
            const auto& ins = insts[idx];
            visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t) {
                if (id < bound) use_cnt[id]++;
            });
        }
        bool removed_any = false;
        for (size_t idx = 0; idx < insts.size(); idx++) {
            if (bb_of[idx] < 0 || dead_inst[idx]) continue;
            const auto& ins = insts[idx];
            const uint32_t* w = &work[ins.off];
            const bool pure =
                is_pure_dce_op(ins.op) ||
                (ins.op == 61 && ins.wc == 4 && w[3] < bound && imm_ptr[w[3]]) ||
                (ins.op == 12 && ins.wc >= 6 && glsl_id && w[3] == glsl_id && is_pure_glsl_ext(w[4]));
            if (pure && ins.wc >= 3) {
                const uint32_t rid = w[2];
                if (rid < bound && use_cnt[rid] == 0 && !decorated[rid]) {
                    dead_inst[idx] = 1;
                    removed_any = true;
                }
            }
        }
        if (!removed_any) break;
    }

    // Strict post-pass self-verification: zero dead-ID references, SSA textual order, and dominance (incl. OpPhi).
    std::vector<uint8_t> dead_id(bound, 0);
    std::vector<size_t> live_def_idx(bound, SIZE_MAX);
    std::vector<int32_t> live_def_bb(bound, -1);
    for (size_t idx = 0; idx < insts.size(); idx++) {
        const auto& ins = insts[idx];
        if (dead_inst[idx]) {
            if (dce_has_res_type_and_id(ins.op) && ins.wc >= 3) {
                const uint32_t rid = work[ins.off + 2];
                if (rid < bound) dead_id[rid] = 1;
            }
        } else if (bb_of[idx] >= 0 && dce_has_res_type_and_id(ins.op) && ins.wc >= 3) {
            const uint32_t rid = work[ins.off + 2];
            if (rid < bound) {
                live_def_idx[rid] = idx;
                live_def_bb[rid] = bb_of[idx];
            }
        }
    }
    bool valid = true;
    for (size_t idx = 0; idx < insts.size() && valid; idx++) {
        if (bb_of[idx] < 0 || dead_inst[idx]) continue;
        const auto& ins = insts[idx];
        const int32_t use_bb = bb_of[idx];
        visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t pos) {
            if (id >= bound || dead_id[id]) {
                valid = false;
                return;
            }
            if (live_def_idx[id] == SIZE_MAX) return;
            if (ins.op == 245) {
                if (pos + 1 >= ins.wc) {
                    valid = false;
                    return;
                }
                const uint32_t pred_lbl = work[ins.off + pos + 1];
                const int32_t pred_bb = (pred_lbl < bound) ? label_to_bb[pred_lbl] : -1;
                if (pred_bb >= 0 && rpo_num[size_t(pred_bb)] >= 0 && !dominates(live_def_bb[id], pred_bb)) {
                    valid = false;
                }
            } else {
                if (live_def_idx[id] >= idx) {
                    valid = false;
                } else if (rpo_num[size_t(use_bb)] >= 0 && !dominates(live_def_bb[id], use_bb)) {
                    valid = false;
                }
            }
        });
    }
    if (!valid) return false;

    std::vector<uint32_t> out;
    out.reserve(work.size());
    out.insert(out.end(), work.begin(), work.begin() + 5);
    for (size_t idx = 0; idx < insts.size(); idx++) {
        if (dead_inst[idx]) continue;
        const auto& ins = insts[idx];
        const uint32_t* w = &work[ins.off];
        // Strip dead debug/nop opcodes ONLY (never strip OpUndef = 1!).
        if (ins.op == 0 || ins.op == 2 || ins.op == 3 || ins.op == 4 || ins.op == 8 || ins.op == 317) continue;
        if ((ins.op == 5 || ins.op == 6) && ins.wc >= 2 && w[1] < bound && dead_id[w[1]]) continue;
        out.insert(out.end(), w, w + ins.wc);
    }
    if (out.size() >= words.size() || out.size() < 5) return false;
    words.swap(out);
    return true;
}

}  // namespace nx::nvn
