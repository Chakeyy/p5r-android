// Vertex inputs with integer formats (docs/nvn/DEBUG.md #20). The offline translator declares every vertex input as a
// float vec4 (TRANSLATOR.md, "What only the runtime knows"): on Maxwell an attribute of an integer format arrives in
// the shader as the integer's bits, and the code reinterprets them (skinning: `floatBitsToInt(blend_index) * 48`).
// With a float input, Vulkan/Metal convert the integer to a float value (3 -> 3.0 = 0x40400000), so every bone index
// was garbage and skinned models (every character) were drawn with matrices read from past the palette.
//
// patch_int_inputs() rewrites a module so the chosen locations are declared as ivec4/uvec4 and every load is bitcast
// back to the float the rest of the code expects: the Maxwell semantics exactly.
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include "nvn_pipeline.h"
#include "nvn_vk.h"

namespace nx::nvn {

namespace {

enum : uint32_t {
    OpTypeInt = 21, OpTypeFloat = 22, OpTypeVector = 23, OpTypePointer = 32, OpFunction = 54, OpVariable = 59,
    OpLoad = 61, OpAccessChain = 65, OpInBoundsAccessChain = 66, OpDecorate = 71, OpBitcast = 124,
    DecorationLocation = 30, StorageInput = 1,
};

struct Inst {
    size_t at;  // word index
    uint32_t op, len;
};

// True if the instruction at `w` passes pointer `id` to something other than a load or an access chain: OpStore,
// OpCopyMemory, OpFunctionCall, OpCopyObject, OpPtrAccessChain, OpExtInst (InterpolateAt*); with `load`, OpLoad too.
// Only operand positions that hold ids are compared (a literal, such as an OpExtInst number, can equal the id).
bool other_pointer_use(const uint32_t* w, uint32_t op, uint32_t len, uint32_t id, bool load) {
    auto any = [&](uint32_t from, uint32_t to) {
        for (uint32_t k = from; k < std::min(to, len); k++)
            if (w[k] == id) return true;
        return false;
    };
    switch (op) {
        case 61: return load && any(3, 4);                    // OpLoad: the pointer
        case 62: case 63: return any(1, 3);                   // OpStore, OpCopyMemory: the two operands
        case 57: case 12: return any(op == 57 ? 4 : 5, len);  // OpFunctionCall, OpExtInst: the arguments
        case 83: case 67: return any(3, len);                 // OpCopyObject, OpPtrAccessChain
        default: return false;
    }
}

}  // namespace

// 0 float (as is), 1 unsigned integer bits, 2 signed integer bits.
uint32_t vertex_int_kind(uint32_t nvn_format) {
    switch (vk_vertex_format(nvn_format)) {
        case VK_FORMAT_R8_UINT: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8B8_UINT: case VK_FORMAT_R8G8B8A8_UINT:
        case VK_FORMAT_R16_UINT: case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16B16_UINT:
        case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_A2B10G10R10_UINT_PACK32:
            return 1;
        case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R8G8B8_SINT: case VK_FORMAT_R8G8B8A8_SINT:
        case VK_FORMAT_R16_SINT: case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16B16_SINT:
        case VK_FORMAT_R16G16B16A16_SINT: case VK_FORMAT_A2B10G10R10_SINT_PACK32:
            return 2;
        case VK_FORMAT_R32_UINT: case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32B32_UINT:
        case VK_FORMAT_R32G32B32A32_UINT:
            return nvn_format >= 0x55 && nvn_format <= 0x68 ? 0 : 1;  // 32-bit "scaled" wants the value: keep float
        case VK_FORMAT_R32_SINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32B32_SINT:
        case VK_FORMAT_R32G32B32A32_SINT:
            return nvn_format >= 0x55 && nvn_format <= 0x68 ? 0 : 2;
        default: return 0;
    }
}

bool patch_int_inputs(const std::vector<uint32_t>& in, const uint8_t kinds[16], std::vector<uint32_t>& out) {
    if (in.size() < 5) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    uint32_t bound = in[3];
    std::map<uint32_t, uint32_t> location;               // id -> Location
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> ints;  // (width, signed) -> id
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> vecs;  // (component, count) -> id
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> ptrs;  // (storage, pointee) -> id
    std::map<uint32_t, size_t> defined_at;               // type id -> word index
    uint32_t f32 = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypeInt && n.len == 4) ints[{w[2], w[3]}] = w[1];
        else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) f32 = w[1];
        else if (n.op == OpTypeVector && n.len == 4) vecs[{w[2], w[3]}] = w[1];
        else if (n.op == OpTypePointer && n.len == 4) ptrs[{w[2], w[3]}] = w[1];
        if (n.op >= OpTypeInt && n.op <= OpTypePointer) defined_at[w[1]] = n.at;
    }
    if (!f32) return false;
    uint32_t v4f = vecs.count({f32, 4}) ? vecs[{f32, 4}] : 0;
    uint32_t ptr_v4f = v4f && ptrs.count({StorageInput, v4f}) ? ptrs[{StorageInput, v4f}] : 0;
    if (!ptr_v4f) return false;

    // The input variables to change, and the types they need (added before the first function when missing).
    std::map<uint32_t, uint32_t> patched;  // variable or access chain id -> signedness (0 unsigned, 1 signed)
    size_t insert_at = in.size();          // the new types go right before the first patched variable
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len < 4 || w[3] != StorageInput || w[1] != ptr_v4f) continue;
        auto l = location.find(w[2]);
        if (l == location.end() || l->second >= 16 || !kinds[l->second]) continue;
        patched[w[2]] = kinds[l->second] == 2 ? 1 : 0;
        insert_at = std::min(insert_at, n.at);
    }
    if (patched.empty()) return false;
    std::vector<uint32_t> types;
    struct Types { uint32_t scalar, vec4, ptr_scalar, ptr_vec4; } t[2] = {};
    bool ok = true;  // false if an existing type we reuse is declared after the insertion point
    for (uint32_t s = 0; s < 2; s++) {
        bool used = false;
        for (auto& p : patched) used |= p.second == s;
        if (!used) continue;
        auto get = [&](auto& table, std::pair<uint32_t, uint32_t> key, uint32_t op, uint32_t a, uint32_t b) {
            auto it = table.find(key);
            if (it != table.end()) {
                if (defined_at.count(it->second) && defined_at[it->second] > insert_at) ok = false;
                return it->second;
            }
            uint32_t id = bound++;
            types.insert(types.end(), {(4u << 16) | op, id, a, b});
            table[key] = id;
            return id;
        };
        t[s].scalar = get(ints, {32, s}, OpTypeInt, 32, s);
        t[s].vec4 = get(vecs, {t[s].scalar, 4}, OpTypeVector, t[s].scalar, 4);
        t[s].ptr_scalar = get(ptrs, {StorageInput, t[s].scalar}, OpTypePointer, StorageInput, t[s].scalar);
        t[s].ptr_vec4 = get(ptrs, {StorageInput, t[s].vec4}, OpTypePointer, StorageInput, t[s].vec4);
    }

    if (!ok) return false;
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == insert_at) out.insert(out.end(), types.begin(), types.end());
        std::vector<uint32_t> w(in.begin() + n.at, in.begin() + n.at + n.len);
        if (n.op == OpVariable && patched.count(w[2])) {
            w[1] = t[patched[w[2]]].ptr_vec4;
        } else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4 && patched.count(w[3])) {
            uint32_t s = patched[w[3]];
            if (n.len == 4) return false;  // a chain with no index: not produced by the translator
            w[1] = t[s].ptr_scalar;  // one index into a vec4: a scalar
            patched[w[2]] = s;
        } else if (n.op == OpLoad && n.len >= 4 && patched.count(w[3])) {
            uint32_t s = patched[w[3]], type = w[1], result = w[2], loaded = bound++;
            w[1] = type == v4f ? t[s].vec4 : t[s].scalar;
            w[2] = loaded;
            out.insert(out.end(), w.begin(), w.end());
            out.insert(out.end(), {(4u << 16) | OpBitcast, type, result, loaded});
            continue;
        } else if (n.op == 62 || n.op == 63 || n.op == 57 || n.op == 83 || n.op == 67) {
            // OpStore, OpCopyMemory, OpFunctionCall, OpCopyObject, OpPtrAccessChain on a patched pointer would keep
            // the float type (the translator emits none of them for inputs): leave this module as it is.
            for (uint32_t k = 1; k < n.len; k++)
                if (patched.count(w[k])) return false;
        }
        out.insert(out.end(), w.begin(), w.end());
    }
    out[3] = bound;
    return true;
}

// ---- constant buffer reads past the bound size ------------------------------------------------------------------
// On Maxwell a constant buffer read past the bound size returns 0. The translator declares every bank as vec4[4096] and
// Metal checks nothing, so a computed index past the data reads whatever follows in the upload buffer. Wonder's lit
// materials (uber/agl fragment shaders) loop over a screen tile's light list in c[8]: the tile comes from gl_FragCoord
// scaled for a 384x216 grid (c[6][62].zw = 1/384, 1/216), so a 1920x1080 pass computes tiles up to ~800 while the bound
// list (0xb000 bytes) holds 144. The game relies on those reads returning 0 (no lights); here they returned garbage
// light counts, the loop ran for billions of iterations and Metal killed the command buffer (GPU hang ->
// VK_ERROR_DEVICE_LOST): the picture froze at the first talking-flower balloon of the prologue course while the game
// (and its sound) ran on (docs/nvn/DEBUG.md #21). Fix: the array index of such reads is clamped to 4095 (UMin: negative
// indices clamp too) and those bindings are bound zero-padded to 64 KB, so every read past the data returns 0.
bool clamp_uniform_indices(const std::vector<uint32_t>& in, std::vector<uint32_t>& out, uint64_t* bindings) {
    enum : uint32_t {
        OpExtInstImport = 11, OpExtInst = 12, OpConstant = 43, OpStore = 62, OpDecorate = 71, OpLabel = 248,
        DecorationBinding = 33, DecorationDescriptorSet = 34, StorageUniform = 2, GlslUMin = 38,
    };
    if (bindings) *bindings = 0;
    if (in.size() < 5) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    uint32_t glsl = 0, bound = in[3];
    std::map<uint32_t, uint32_t> binding, set, type_of;  // id -> Binding, DescriptorSet, value type
    std::map<uint32_t, uint32_t> ints;                    // int type id -> its 4095 constant (0: none yet)
    std::map<uint32_t, bool> uniform_var, constant;
    size_t first_function = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpExtInstImport && n.len >= 3 &&
            std::strcmp(reinterpret_cast<const char*>(w + 2), "GLSL.std.450") == 0)
            glsl = w[1];
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationBinding) binding[w[1]] = w[3];
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationDescriptorSet) set[w[1]] = w[3];
        else if (n.op == OpTypeInt && n.len == 4 && w[2] == 32) ints.emplace(w[1], 0);
        else if (n.op == OpVariable && n.len >= 4 && w[3] == StorageUniform) uniform_var[w[2]] = true;
        else if (n.op == OpConstant && n.len >= 4) {
            constant[w[2]] = true;
            if (ints.count(w[1]) && w[3] == 4095) ints[w[1]] = w[2];
        } else if (n.op == OpFunction) first_function = std::min(first_function, n.at);
        // Values inside functions: <op> <type> <id> (the few instructions without a result are skipped).
        if (n.at > first_function && n.len >= 3 && n.op != OpStore && n.op != OpDecorate && n.op != OpLabel &&
            n.op != OpFunction && (n.op < 246 || n.op > 256))
            type_of.emplace(w[2], w[1]);
    }
    if (!glsl) return false;
    // The chains to clamp: base a set 0 uniform variable, then member 0, then a computed array index.
    std::map<size_t, uint32_t> clamp;  // word index of the chain -> index type
    uint64_t mask = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if ((n.op != OpAccessChain && n.op != OpInBoundsAccessChain) || n.len < 6 || !uniform_var.count(w[3])) continue;
        if (constant.count(w[5]) || set[w[3]] != 0 || !binding.count(w[3]) || binding[w[3]] >= 64) continue;
        auto t = type_of.find(w[5]);
        if (t == type_of.end() || !ints.count(t->second)) continue;
        clamp[n.at] = t->second;
        mask |= 1ull << binding[w[3]];
    }
    if (bindings) *bindings = mask;
    if (clamp.empty()) return false;
    std::vector<uint32_t> constants;
    for (auto& [type, id] : ints)
        if (!id) {
            id = bound++;
            constants.insert(constants.end(), {(4u << 16) | OpConstant, type, id, 4095});
        }
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == first_function) out.insert(out.end(), constants.begin(), constants.end());
        std::vector<uint32_t> w(in.begin() + n.at, in.begin() + n.at + n.len);
        if (auto c = clamp.find(n.at); c != clamp.end()) {
            uint32_t clamped = bound++;
            out.insert(out.end(), {(7u << 16) | OpExtInst, c->second, clamped, glsl, GlslUMin, w[5], ints[c->second]});
            w[5] = clamped;
        }
        out.insert(out.end(), w.begin(), w.end());
    }
    out[3] = bound;
    return true;
}

// ---- shared memory sized by the translator's default -------------------------------------------------------------
// The translator sizes a compute shader's shared memory with IGpuAccessor.QueryComputeSharedMemorySize(), which the
// harness does not answer: Ryujinx's default is 0xc000, so all 21 of Wonder's compute shaders that use shared memory
// declare uint[12288] (48 KB), past the M1's 32 KB of threadgroup memory, and Metal refuses the pipeline. The size
// the NVN compiler gave the program is in the control section (+0x754: 384..2312 bytes in Wonder; 0 exactly for the
// shaders without shared memory), the size Maxwell allocates per work group (docs/nvn/DEBUG.md #23).
// resize_shared_memory() redeclares the Workgroup array with ceil(bytes / 4) elements. Only shrinks.
bool resize_shared_memory(const std::vector<uint32_t>& in, uint32_t bytes, std::vector<uint32_t>& out) {
    enum : uint32_t { OpTypeArray = 28, OpConstant = 43, StorageWorkgroup = 4 };
    if (in.size() < 5 || !bytes) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> constant, array, ptr;  // id -> (type, value) / (elem, length id)
    std::map<uint32_t, uint32_t> int_width;                                  //   / (storage, pointee)
    uint32_t var = 0, count = 0;
    size_t var_at = 0;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpTypeInt && n.len == 4) int_width[w[1]] = w[2];
        else if (n.op == OpConstant && n.len == 4) constant[w[2]] = {w[1], w[3]};
        else if (n.op == OpTypeArray && n.len == 4) array[w[1]] = {w[2], w[3]};
        else if (n.op == OpTypePointer && n.len == 4) ptr[w[1]] = {w[2], w[3]};
        else if (n.op == OpVariable && n.len >= 4 && w[3] == StorageWorkgroup) var = w[2], var_at = n.at, count++;
    }
    if (count != 1) return false;  // none, or several (the translator declares one): leave the module as it is
    auto p = ptr.find(in[var_at + 1]);
    if (p == ptr.end()) return false;
    auto a = array.find(p->second.second);
    if (a == array.end() || int_width[a->second.first] != 32) return false;  // uint[N]
    auto c = constant.find(a->second.second);
    uint32_t elems = (bytes + 3) / 4;
    if (c == constant.end() || elems >= c->second.second) return false;
    // Uses other than access chains (a load or copy of the whole array) would need the old type.
    // (OpLoad, OpStore, OpCopyMemory, OpFunctionCall, OpCopyObject, OpPtrAccessChain; the translator emits none.)
    for (const Inst& n : insts)
        if (other_pointer_use(&in[n.at], n.op, n.len, var, true)) return false;
    uint32_t bound = in[3], length = bound++, type = bound++, pointer = bound++;
    out.assign(in.begin(), in.begin() + var_at);
    out.insert(out.end(), {(4u << 16) | OpConstant, c->second.first, length, elems,         //
                           (4u << 16) | OpTypeArray, type, a->second.first, length,          //
                           (4u << 16) | OpTypePointer, pointer, StorageWorkgroup, type});
    out.insert(out.end(), in.begin() + var_at, in.end());
    out[var_at + 12 + 1] = pointer;  // the variable's result type
    out[3] = bound;
    return true;
}

// ---- fragment inputs the vertex stage does not write -----------------------------------------------------------
// Metal links the stages by name: a fragment input with no vertex output of the same location fails the pipeline
// ("Fragment input(s) `user(locn6)` mismatching vertex shader output type(s) or not written by vertex shader"). On
// Maxwell such an attribute reads as (0, 0, 0, 1): Ryujinx initializes every output the next stage reads to that
// (Translator.cs, InitializeOutputComponent). default_unwritten_inputs() turns the chosen input locations of a
// fragment module into Private variables with that initializer (docs/nvn/DEBUG.md #24).
bool default_unwritten_inputs(const std::vector<uint32_t>& in, uint32_t locations, std::vector<uint32_t>& out) {
    enum : uint32_t { OpEntryPoint = 15, OpConstant = 43, OpConstantComposite = 44, StoragePrivate = 6, ModelFragment = 4 };
    if (in.size() < 5 || !locations) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    std::map<uint32_t, uint32_t> location, scalar_width;         // id -> Location / int or float width
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> vec, ptr;  // id -> (component, count) / (storage, pointee)
    bool fragment = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpEntryPoint && n.len >= 3) fragment |= w[1] == ModelFragment;
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypeInt && n.len == 4) scalar_width[w[1]] = w[2];
        else if (n.op == OpTypeFloat && n.len == 3) scalar_width[w[1]] = w[2];
        else if (n.op == OpTypeVector && n.len == 4) vec[w[1]] = {w[2], w[3]};
        else if (n.op == OpTypePointer && n.len == 4) ptr[w[1]] = {w[2], w[3]};
    }
    if (!fragment) return false;

    // The variables: 32-bit scalars or vectors (the translator declares user attributes as vec4).
    uint32_t bound = in[3];
    std::map<uint32_t, uint32_t> patched;  // variable or access chain id -> Private pointer type of its result
    std::map<uint32_t, uint32_t> private_ptr;  // pointee -> new Private pointer type
    std::map<uint32_t, uint32_t> init;         // variable -> initializer
    std::vector<uint32_t> globals;
    size_t insert_at = in.size();
    auto pointer_to = [&](uint32_t pointee) {
        auto& id = private_ptr[pointee];
        if (!id) {
            id = bound++;
            globals.insert(globals.end(), {(4u << 16) | OpTypePointer, id, StoragePrivate, pointee});
        }
        return id;
    };
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len != 4 || w[3] != StorageInput) continue;
        auto l = location.find(w[2]);
        if (l == location.end() || l->second >= 32 || !(locations >> l->second & 1)) continue;
        auto p = ptr.find(w[1]);
        if (p == ptr.end()) return false;
        uint32_t pointee = p->second.second, comp = pointee, count = 1;
        if (auto v = vec.find(pointee); v != vec.end()) comp = v->second.first, count = v->second.second;
        if (scalar_width[comp] != 32) return false;  // arrays, blocks, 16/64-bit: not produced for attributes
        insert_at = std::min(insert_at, n.at);
        uint32_t zero = bound++, one = bound++, value = bound++;
        globals.insert(globals.end(), {(4u << 16) | OpConstant, comp, zero, 0u,  //
                                       (4u << 16) | OpConstant, comp, one, 0x3f800000u});  // 1.0f (bits for ints)
        if (count == 1) {
            value = zero;
        } else {
            globals.insert(globals.end(), {((3u + count) << 16) | OpConstantComposite, pointee, value});
            for (uint32_t k = 0; k < count; k++) globals.push_back(k == 3 ? one : zero);
        }
        pointer_to(comp);  // for the access chains
        patched[w[2]] = pointer_to(pointee);
        init[w[2]] = value;
    }
    if (patched.empty()) return false;

    const bool interface_private = in[1] >= 0x10400;  // SPIR-V 1.4+: every global is in the interface list
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == insert_at) out.insert(out.end(), globals.begin(), globals.end());
        std::vector<uint32_t> w(in.begin() + n.at, in.begin() + n.at + n.len);
        if (n.op == OpEntryPoint && !interface_private) {
            size_t k = 3;
            while (k < w.size() && (w[k] >> 24) != 0) k++;  // the name: a nul-terminated string
            std::vector<uint32_t> e(w.begin(), w.begin() + std::min(k + 1, w.size()));
            for (size_t j = k + 1; j < w.size(); j++)
                if (!patched.count(w[j])) e.push_back(w[j]);
            e[0] = uint32_t(e.size()) << 16 | OpEntryPoint;
            w = std::move(e);
        } else if (n.op == OpDecorate && n.len >= 3 && patched.count(w[1])) {
            continue;  // Location, interpolation: Input/Output only
        } else if (n.op == OpVariable && patched.count(w[2]) && init.count(w[2])) {
            w = {(5u << 16) | OpVariable, patched[w[2]], w[2], StoragePrivate, init[w[2]]};
        } else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4 && patched.count(w[3])) {
            auto p = ptr.find(w[1]);
            if (p == ptr.end() || !private_ptr.count(p->second.second)) return false;
            w[1] = patched[w[2]] = private_ptr[p->second.second];
        } else {
            for (auto& [id, type] : patched)
                if (other_pointer_use(w.data(), n.op, n.len, id, false)) return false;
        }
        out.insert(out.end(), w.begin(), w.end());
    }
    out[3] = bound;
    return true;
}

// ---- vertex outputs start at zero ----------------------------------------------------------------------------------
// A vertex shader may write an output only on some paths, or only some of its components: the rest is undefined in
// SPIR-V. On Maxwell it reads back as whatever the register held (zero in practice); Mesa ANV leaves the garbage of
// the previous vertex's registers there, NaN included, and the fragment shader that normalizes the tangent frame turns
// it into NaN lighting (the black characters and terrain on the Intel UHD, docs/nvn/studies/intel-60fps-1710.md).
// zero_vertex_outputs() gives every Location output variable of a vertex module a zero initializer. Defined results
// are unchanged: only a component that was never stored reads 0 instead of an undefined value.
bool zero_vertex_outputs(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    enum : uint32_t { OpEntryPointOp = 15, OpConstantNull = 46, StorageOutput = 3, ModelVertex = 0 };
    if (in.size() < 5) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    std::map<uint32_t, uint32_t> location, pointee;  // variable -> Location; pointer type -> pointee type
    bool vertex = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpEntryPointOp && n.len >= 3) vertex |= w[1] == ModelVertex;
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypePointer && n.len == 4 && w[2] == StorageOutput) pointee[w[1]] = w[3];
    }
    if (!vertex) return false;
    uint32_t bound = in[3];
    bool any = false;
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpVariable && n.len == 4 && w[3] == StorageOutput && location.count(w[2]) && pointee.count(w[1])) {
            uint32_t zero = bound++;
            out.insert(out.end(), {(3u << 16) | OpConstantNull, pointee[w[1]], zero});
            out.insert(out.end(), {(5u << 16) | OpVariable, w[1], w[2], StorageOutput, zero});
            any = true;
            continue;
        }
        out.insert(out.end(), w, w + n.len);
    }
    out[3] = bound;
    return any;
}

// ---- position invariance ----------------------------------------------------------------------------------------
// The colour pass after a depth pre-pass tests EQUAL against depth another vertex shader wrote (DEBUG-2 #60). Two
// shaders computing the same position can round differently when the driver contracts or reassociates them
// differently; Vulkan guarantees equal results only for outputs decorated Invariant. NVIDIA's compiler happens to
// agree, Mesa ANV (Intel) does not: the characters and the terrain stayed the pre-pass's black (0,0,0,1) on an Intel
// UHD. Decorating every vertex shader's Position Invariant makes the two passes agree (experimental, NX_INVARIANT=1 turns it on).
bool make_position_invariant(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    constexpr uint32_t OpMemberDecorate = 72, DecorationBuiltIn = 11, DecorationInvariant = 18, BuiltInPosition = 0;
    if (in.size() < 5) return false;
    out.assign(in.begin(), in.begin() + 5);
    bool changed = false;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;
        out.insert(out.end(), in.begin() + i, in.begin() + i + len);
        const uint32_t* w = &in[i];
        if (op == OpDecorate && len == 4 && w[2] == DecorationBuiltIn && w[3] == BuiltInPosition) {
            out.insert(out.end(), {(3u << 16) | OpDecorate, w[1], DecorationInvariant});
            changed = true;
        } else if (op == OpMemberDecorate && len == 5 && w[3] == DecorationBuiltIn && w[4] == BuiltInPosition) {
            out.insert(out.end(), {(4u << 16) | OpMemberDecorate, w[1], w[2], DecorationInvariant});
            changed = true;
        }
        i += len;
    }
    return changed;
}

// ---- float controls ---------------------------------------------------------------------------------------------
// Maxwell shaders keep infinities and NaNs (a min against 1/0, a compare of a NaN), and the translated code relies on it.
// Vulkan lets a compiler assume finite values unless the shader asks for SignedZeroInfNanPreserve (SPV_KHR_float_controls).
// NVIDIA's compiler preserves them anyway; Mesa ANV may fold them away (NX_FLOAT_CONTROLS=1 turns this on, 0 off).
bool preserve_inf_nan(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    constexpr uint32_t OpCapabilityOp = 17, OpExtensionOp = 10, OpEntryPointOp = 15, OpExecutionModeOp = 16;
    constexpr uint32_t CapSignedZeroInfNanPreserve = 4466, ModeSignedZeroInfNanPreserve = 4461;
    if (in.size() < 5) return false;
    size_t after_cap = 0, after_ext = 0, after_mode = 0;
    uint32_t entry = 0;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;
        if (op == OpCapabilityOp) after_cap = i + len;
        else if (op == OpExtensionOp) after_ext = i + len;
        else if (op == OpEntryPointOp) { if (!entry) entry = in[i + 2]; after_mode = std::max(after_mode, i + len); }
        else if (op == OpExecutionModeOp) after_mode = std::max(after_mode, i + len);
        i += len;
    }
    if (!entry || !after_cap || !after_mode) return false;
    if (!after_ext) after_ext = after_cap;  // extensions follow the capabilities
    // "SPV_KHR_float_controls" as a literal string: 22 characters and a nul, 6 words.
    const char name[] = "SPV_KHR_float_controls";
    std::vector<uint32_t> ext((sizeof name + 3) / 4, 0);
    std::memcpy(ext.data(), name, sizeof name);
    ext.insert(ext.begin(), (uint32_t(ext.size() + 1) << 16) | OpExtensionOp);
    const std::vector<uint32_t> cap = {(2u << 16) | OpCapabilityOp, CapSignedZeroInfNanPreserve};
    const std::vector<uint32_t> mode = {(4u << 16) | OpExecutionModeOp, entry, ModeSignedZeroInfNanPreserve, 32};
    // The three insertion points in file order: capabilities, extensions, execution modes.
    size_t p[3] = {after_cap, std::max(after_ext, after_cap), after_mode};
    out.assign(in.begin(), in.begin() + long(p[0]));
    out.insert(out.end(), cap.begin(), cap.end());
    out.insert(out.end(), in.begin() + long(p[0]), in.begin() + long(p[1]));
    out.insert(out.end(), ext.begin(), ext.end());
    out.insert(out.end(), in.begin() + long(p[1]), in.begin() + long(p[2]));
    out.insert(out.end(), mode.begin(), mode.end());
    out.insert(out.end(), in.begin() + long(p[2]), in.end());
    return true;
}

// The translator declares fragment shader interlock (its host caps say the host has it: StaticGpuAccessor.cs) in
// every graphics stage of P5R, but no block uses it (no OpBegin/EndInvocationInterlockEXT, no interlock execution
// mode). Mobile GPUs lack VK_EXT_fragment_shader_interlock and the device never enables it: the OpCapability lines
// (pixel, sample, shading-rate interlock) and their OpExtension go.
bool strip_interlock(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    constexpr uint32_t OpExtension = 10, OpCapabilityOp = 17, OpFunction = 54;
    if (in.size() < 5) return false;
    out.assign(in.begin(), in.begin() + 5);
    bool changed = false;
    size_t i = 5;
    for (; i < in.size(); ) {
        uint32_t op = in[i] & 0xFFFF, len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        if (op == OpFunction) break;  // past the declarations: the rest is copied as it is
        bool drop = false;
        if (op == OpCapabilityOp && len == 2) drop = in[i + 1] == 5363 || in[i + 1] == 5372 || in[i + 1] == 5378;
        if (op == OpExtension && len >= 2)
            drop = std::strcmp(reinterpret_cast<const char*>(&in[i + 1]), "SPV_EXT_fragment_shader_interlock") == 0;
        if (drop)
            changed = true;
        else
            out.insert(out.end(), in.begin() + long(i), in.begin() + long(i + len));
        i += len;
    }
    out.insert(out.end(), in.begin() + long(i), in.end());
    return changed;
}

// NX_OPAQUE_FS=<fs hash>:<threshold>[,...] (P5R: its HUD pass 21835d19dd86fcec at 0.9, games/p5r/game.cpp). In those
// fragment shaders every `x >= 1.0` (OpFOrdGreaterThanEqual against the float constant 1) compares with the threshold
// instead, through a constant of its own (the 1.0 is shared, by 1/a for one). P5R's HUD pass darkens every HUD pixel
// whose alpha is not exactly 1 to a quarter; its BC3 art has alphas of 246..254 inside the shapes (the blocks' own
// endpoints), which came out as dark specks over the battle portraits and the HP/SP digits (PROGRESO 70).
bool opaque_threshold(const std::vector<uint32_t>& in, float threshold, std::vector<uint32_t>& out) {
    constexpr uint32_t OpExtInstImport = 11, OpExtInst = 12, OpTypeFloatOp = 22, OpConstantOp = 43,
                       OpFDiv = 136, OpSelect = 169, OpFOrdGreaterThanEqual = 190, GlslFMax = 40;
    if (in.size() < 5) return false;
    uint32_t float_type = 0, one = 0, glsl_ext = 0, dim_const = 0;
    size_t one_end = 0, fdiv_at = 0;
    std::vector<size_t> compares;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;
        if (op == OpExtInstImport && len >= 3 && !glsl_ext) {
            const char* name = reinterpret_cast<const char*>(&in[i + 2]);
            if (std::strncmp(name, "GLSL.std.450", 12) == 0) glsl_ext = in[i + 1];
        }
        if (op == OpTypeFloatOp && len == 3 && in[i + 2] == 32) float_type = in[i + 1];
        if (op == OpConstantOp && len == 4 && float_type && in[i + 1] == float_type && in[i + 3] == 0x3f800000u && !one)
            one = in[i + 2], one_end = i + len;
        if (op == OpFDiv && len == 5 && float_type && one && in[i + 1] == float_type && in[i + 3] == one && !fdiv_at)
            fdiv_at = i;
        if (op == OpFOrdGreaterThanEqual && len == 5 && one && in[i + 4] == one) compares.push_back(i);
        // P5R's HUD pass (21835d19dd86fcec) computes (tex.rgb / a) * (a >= 1.0 ? ubo : 0.2475).
        // When 0 < a < 0.2475 on anti-aliased portrait edges, 0.2475 / a > 1.0 amplifies the 3D background
        // into bright pink/white 1px halos. Clamping the divisor with FMax(a, 0.2475) caps low-alpha edges
        // at 1.0x while leaving drop shadows (a = 0.8235) and opaque HUD (a >= 0.9) bit-identical.
        if (op == OpSelect && len == 6 && float_type && in[i + 1] == float_type && !compares.empty() && !dim_const)
            dim_const = in[i + 4];
        i += len;
    }
    if (!one || compares.empty()) return false;
    const uint32_t id = in[3];  // the module's bound: the new constant's id
    uint32_t bits;
    std::memcpy(&bits, &threshold, 4);
    out.assign(in.begin(), in.begin() + long(one_end));
    out.insert(out.end(), {(4u << 16) | OpConstantOp, float_type, id, bits});
    out.insert(out.end(), in.begin() + long(one_end), in.end());
    out[3] = id + 1;
    for (size_t at : compares) out[at + 4 + 4] = id;  // shifted by the 4 words inserted before them
    if (glsl_ext && fdiv_at && dim_const && fdiv_at >= one_end) {
        const size_t fdiv_out = fdiv_at + 4;  // shifted by the 4-word OpConstant inserted at one_end
        const uint32_t clamped_id = out[3]++;
        const uint32_t div_rhs = out[fdiv_out + 4];
        out[fdiv_out + 4] = clamped_id;
        out.insert(out.begin() + long(fdiv_out),
                   {(7u << 16) | OpExtInst, float_type, clamped_id, glsl_ext, GlslFMax, div_rhs, dim_const});
    }
    return true;
}

float opaque_threshold_for(const std::string& hash) {
    static const std::vector<std::pair<std::string, float>> list = [] {
        std::vector<std::pair<std::string, float>> v;
        const char* e = std::getenv("NX_OPAQUE_FS");
        for (const char* p = e; p && *p;) {
            const char* colon = std::strchr(p, ':');
            const char* comma = std::strchr(p, ',');
            if (!colon || (comma && comma < colon)) break;
            v.push_back({std::string(p, colon), std::strtof(colon + 1, nullptr)});
            p = comma ? comma + 1 : nullptr;
        }
        return v;
    }();
    for (const auto& [h, t] : list)
        if (hash.compare(0, h.size(), h) == 0) return t;
    return 0;
}

uint32_t unwritten_inputs(const ShaderInfo* vs, const ShaderInfo* fs) {
    uint32_t mask = 0;
    if (!vs || !fs) return 0;
    for (const ShaderIo& in : fs->refl.inputs)
        for (uint32_t l = in.location; l < in.location + in.array && l < 32; l++) mask |= 1u << l;
    for (const ShaderIo& out : vs->refl.outputs)
        for (uint32_t l = out.location; l < out.location + out.array && l < 32; l++) mask &= ~(1u << l);
    return mask;
}

// Optimization pass for ARM Mali GPUs (e.g. Mali-G57 MC2 Bifrost/Valhall).
// Strips OpNop (0), OpLine (8), OpNoLine (317) to eliminate dead debug code,
// and enforces DontUnroll (0x2) on OpLoopMerge (37) to prevent Mali register file spilling.
bool optimize_spirv_mali(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    if (in.size() < 5) return false;

    out.clear();
    out.reserve(in.size());
    out.assign(in.begin(), in.begin() + 5);

    bool modified = false;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;

        // Strip debug/nop instructions
        if (op == 0 /* OpNop */ || op == 8 /* OpLine */ || op == 317 /* OpNoLine */) {
            modified = true;
            i += len;
            continue;
        }

        // OpLoopMerge: word 0 = (len << 16) | 37, word 1 = merge id, word 2 = continue id, word 3 = loop control mask
        if (op == 37 /* OpLoopMerge */ && len >= 4) {
            uint32_t loop_control = in[i + 3];
            // Clear Unroll (0x1), set DontUnroll (0x2)
            uint32_t new_control = (loop_control & ~1u) | 2u;
            if (new_control != loop_control) {
                modified = true;
            }
            out.push_back(in[i]);
            out.push_back(in[i + 1]);
            out.push_back(in[i + 2]);
            out.push_back(new_control);
            for (size_t k = 4; k < len; ++k) {
                out.push_back(in[i + k]);
            }
            i += len;
            continue;
        }

        out.insert(out.end(), in.begin() + i, in.begin() + i + len);
        i += len;
    }

    return modified;
}

// Injects OpExecutionMode %main EarlyFragmentTests (ExecutionMode 9) for opaque fragment shaders
// on ARM Mali GPUs (e.g. Mali-G57 MC2). This enables Forward Pixel Kill (FPK) hardware to discard
// occluded fragments prior to shader execution, eliminating fragment shading for hidden surfaces.
bool inject_early_fragment_tests_mali(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    constexpr uint32_t OpEntryPointOp = 15, OpExecutionModeOp = 16, OpExecutionModeIdOp = 331;
    constexpr uint32_t ExecutionModelFragment = 4;
    constexpr uint32_t ModeEarlyFragmentTests = 9;
    constexpr uint32_t ModeDepthReplacing = 12;

    if (in.size() < 5) return false;

    uint32_t entry_id = 0;
    size_t after_mode = 0;
    bool has_discard = false;
    bool has_early_tests = false;
    bool is_fragment = false;

    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;
        const uint32_t* w = &in[i];

        if (op == OpEntryPointOp && len >= 3) {
            if (w[1] == ExecutionModelFragment) {
                is_fragment = true;
                entry_id = w[2];
            }
            after_mode = std::max(after_mode, i + len);
        } else if ((op == OpExecutionModeOp || op == OpExecutionModeIdOp) && len >= 3) {
            after_mode = std::max(after_mode, i + len);
            if (w[2] == ModeEarlyFragmentTests) has_early_tests = true;
            if (w[2] == ModeDepthReplacing) has_discard = true;
        } else if (op == 252 /* OpKill */ || op == 5380 /* OpDemoteToHelperInvocationEXT */ ||
                   op == 4416 /* OpTerminateInvocation */) {
            has_discard = true;
        }
        i += len;
    }

    if (!is_fragment || !entry_id || !after_mode || has_discard || has_early_tests) return false;

    const std::vector<uint32_t> mode_inst = {(3u << 16) | OpExecutionModeOp, entry_id, ModeEarlyFragmentTests};

    out.assign(in.begin(), in.begin() + long(after_mode));
    out.insert(out.end(), mode_inst.begin(), mode_inst.end());
    out.insert(out.end(), in.begin() + long(after_mode), in.end());
    return true;
}

// Dataflow-taint-protected RelaxedPrecision (FP16 / mediump) injector for ARM Mali GPUs (Mali-G57 MC2 Valhall).
// Protects all texture coordinates, Dref, LOD/bias, FragDepth, BuiltIns, OpFDiv (when protect_div=true),
// InverseSqrt, Floor/Fract, constants outside safe normal FP16 range (>16384 or <1e-4), and float->int bitcast
// chains consumed by integer/bitwise/pack ops in exact FP32, while relaxing pure color ALU to FP16 (2x Mali ALU).
bool inject_fp16_relaxed_precision_mali(const std::vector<uint32_t>& in, std::vector<uint32_t>& out,
                                        bool is_vertex = false, bool allow_gamma_fp16 = false,
                                        bool protect_gbuf_normal = false, bool protect_div = false) {
    if (in.size() < 5) return false;

    uint32_t f32_type = 0;
    uint32_t glsl_id = 0;
    std::unordered_set<uint32_t> fp32_types;
    std::unordered_set<uint32_t> already_relaxed;
    std::unordered_set<uint32_t> builtins;
    std::unordered_set<uint32_t> builtin_types;
    std::unordered_set<uint32_t> frag_depth_vars;
    std::unordered_set<uint32_t> func_vars;
    std::unordered_set<uint32_t> non_func_vars;
    std::unordered_set<uint32_t> output_vars;
    std::unordered_set<uint32_t> vs_protected_outputs;
    std::unordered_map<uint32_t, uint32_t> ptr_elem_type;
    std::unordered_map<uint32_t, uint32_t> var_location;
    std::unordered_map<uint32_t, uint32_t> ptr_base;
    std::unordered_map<uint32_t, uint32_t> type_of;
    std::unordered_map<uint32_t, std::vector<uint32_t>> all_stores;
    std::unordered_set<uint32_t> int_op_args;
    std::unordered_set<uint32_t> fp16_unsafe_consts;

    size_t insert_pos = 0;

    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;
        const uint32_t* w = &in[i];

        if (!insert_pos && ((op >= 19 && op <= 39) || (op >= 41 && op <= 52) || op == 59)) {
            insert_pos = i;
        }
        if (op == 11 /* OpExtInstImport */ && len >= 3 &&
            std::strcmp(reinterpret_cast<const char*>(w + 2), "GLSL.std.450") == 0) {
            glsl_id = w[1];
        } else if (op == 22 /* OpTypeFloat */ && len == 3 && w[2] == 32) {
            f32_type = w[1];
            fp32_types.insert(w[1]);
        } else if (op == 43 /* OpConstant */ && len == 4 && f32_type && w[1] == f32_type) {
            float fv = 0.0f;
            std::memcpy(&fv, &w[3], sizeof(fv));
            const float af = fv < 0.0f ? -fv : fv;
            if (af > 16384.0f || (af > 0.0f && af < 1e-4f)) {
                fp16_unsafe_consts.insert(w[2]);
            }
        } else if (op == 23 /* OpTypeVector */ && len == 4) {
            if (f32_type && w[2] == f32_type) {
                fp32_types.insert(w[1]);
            }
        } else if (op == 32 /* OpTypePointer */ && len == 4) {
            ptr_elem_type[w[1]] = w[3];
        } else if (op == 72 /* OpMemberDecorate */ && len >= 4 && w[3] == 11 /* BuiltIn */) {
            builtin_types.insert(w[1]);
        } else if (op == 71 /* OpDecorate */ && len >= 3) {
            if (w[2] == 0 /* DecorationRelaxedPrecision */) {
                already_relaxed.insert(w[1]);
            } else if (w[2] == 11 /* DecorationBuiltIn */) {
                builtins.insert(w[1]);
                if (len >= 4 && w[3] == 22 /* FragDepth */) {
                    frag_depth_vars.insert(w[1]);
                }
            } else if (w[2] == 30 /* DecorationLocation */ && len >= 4) {
                var_location[w[1]] = w[3];
            }
        } else if (op == 59 /* OpVariable */ && len >= 4) {
            ptr_base[w[2]] = w[2];
            if (w[3] == 7 /* StorageClass Function */) {
                func_vars.insert(w[2]);
            } else if (w[3] == 6 /* Private */ || w[3] == 12 /* StorageBuffer */ || w[3] == 2 /* Uniform */) {
                non_func_vars.insert(w[2]);
            } else if (w[3] == 3 /* StorageClass Output */) {
                output_vars.insert(w[2]);
                auto pit = ptr_elem_type.find(w[1]);
                if (pit != ptr_elem_type.end() && builtin_types.count(pit->second)) {
                    builtins.insert(w[2]);
                }
            }
        } else if ((op == 65 /* OpAccessChain */ || op == 66 /* OpInBoundsAccessChain */) && len >= 4) {
            auto it = ptr_base.find(w[3]);
            if (it != ptr_base.end()) ptr_base[w[2]] = it->second;
        } else if (op == 62 /* OpStore */ && len >= 3) {
            auto it = ptr_base.find(w[1]);
            uint32_t base = (it != ptr_base.end()) ? it->second : w[1];
            all_stores[base].push_back(w[2]);
        }
        if (len >= 3 && op != 62 && op != 71 && op != 72 && op != 248 && op != 54 && (op < 246 || op > 256)) {
            type_of[w[2]] = w[1];
        }
        if ((op == 128 || op == 130 || op == 132 || op == 134 || op == 135 ||
             (op >= 137 && op <= 140) || (op >= 170 && op <= 179) || (op >= 194 && op <= 205)) &&
            len >= 4) {
            for (uint32_t k = 3; k < len; k++) int_op_args.insert(w[k]);
        } else if (op == 12 /* OpExtInst */ && len >= 5 && glsl_id && w[3] == glsl_id &&
                   w[4] >= 58 && w[4] <= 61 /* Pack* */) {
            for (uint32_t k = 5; k < len; k++) int_op_args.insert(w[k]);
        }
        i += len;
    }

    if (!f32_type || !insert_pos) return false;
    if (is_vertex) {
        for (uint32_t vid : output_vars) {
            auto lit = var_location.find(vid);
            if (lit != var_location.end() && lit->second == 0) vs_protected_outputs.insert(vid);
        }
    } else if (protect_gbuf_normal) {
        for (uint32_t vid : output_vars) {
            auto lit = var_location.find(vid);
            if (lit != var_location.end() && lit->second == 1) vs_protected_outputs.insert(vid);
        }
    }

    std::unordered_map<uint32_t, uint32_t> last_bb_store;
    std::unordered_map<uint32_t, std::vector<uint32_t>> deps;
    std::vector<uint32_t> taint_stack;
    std::unordered_set<uint32_t> tainted;
    std::unordered_set<uint32_t> rsqrt_ids;
    std::unordered_set<uint32_t> rsqrt_vars;
    std::vector<uint32_t> candidates;
    candidates.reserve(1024);

    auto mark_taint = [&](uint32_t id) {
        if (id && tainted.insert(id).second) taint_stack.push_back(id);
    };

    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) return false;
        const uint32_t* w = &in[i];

        if (op == 248 /* OpLabel */) {
            last_bb_store.clear();
            rsqrt_vars.clear();
        } else if (op == 62 /* OpStore */ && len >= 3) {
            auto it = ptr_base.find(w[1]);
            uint32_t base = (it != ptr_base.end()) ? it->second : w[1];
            if (func_vars.count(base) && w[1] == base) {
                last_bb_store[base] = w[2];
                if (rsqrt_ids.count(w[2])) rsqrt_vars.insert(base);
                else rsqrt_vars.erase(base);
            } else {
                last_bb_store.erase(base);
                rsqrt_vars.erase(base);
            }
            if (frag_depth_vars.count(base) || builtins.count(base) || non_func_vars.count(base) ||
                vs_protected_outputs.count(base)) {
                mark_taint(w[2]);
            }
        } else if (op == 61 /* OpLoad */ && len >= 4) {
            auto it = ptr_base.find(w[3]);
            uint32_t base = (it != ptr_base.end()) ? it->second : w[3];
            auto lbit = last_bb_store.find(base);
            if (lbit != last_bb_store.end() && w[3] == base) {
                deps[w[2]] = {lbit->second};
            } else if (auto sit = all_stores.find(base); sit != all_stores.end()) {
                deps[w[2]] = sit->second;
            }
            if (rsqrt_vars.count(base)) rsqrt_ids.insert(w[2]);
            if (func_vars.count(base) && fp32_types.count(w[1])) {
                candidates.push_back(w[2]);
            }
        } else if (op >= 87 && op <= 97 && len >= 5) {
            mark_taint(w[4]);
            const bool has_dref_or_comp = (op == 89 || op == 90 || op == 93 || op == 94 || op == 96 || op == 97);
            if (has_dref_or_comp && len >= 6 && op != 96) {
                mark_taint(w[5]);
            }
            const uint32_t extra_start = has_dref_or_comp ? 7u : 6u;
            for (uint32_t k = extra_start; k < len; k++) {
                mark_taint(w[k]);
            }
            if ((op == 87 || op == 88) && fp32_types.count(w[1])) {
                candidates.push_back(w[2]);
            }
        } else if ((op == 109 /* OpConvertFToU */ || op == 110 /* OpConvertFToS */) && len >= 4) {
            mark_taint(w[3]);
            deps[w[2]] = {w[3]};
        } else if (op == 124 /* OpBitcast */ && len >= 4) {
            auto tit = type_of.find(w[3]);
            if (tit != type_of.end() && fp32_types.count(tit->second) &&
                !fp32_types.count(w[1]) && int_op_args.count(w[2])) {
                mark_taint(w[3]);
            }
            deps[w[2]] = {w[3]};
        } else if ((op == 111 /* OpConvertSToF */ || op == 112 /* OpConvertUToF */) && len >= 4) {
            deps[w[2]] = {w[3]};
        } else if (op >= 180 && op <= 191 && len >= 5) {
            deps[w[2]] = {w[3], w[4]};
        } else if (op == 12 /* OpExtInst */ && len >= 5 && glsl_id && w[3] == glsl_id) {
            const uint32_t ext = w[4];
            auto& d = deps[w[2]];
            bool uses_unsafe_const = false;
            bool uses_rsqrt = false;
            for (uint32_t k = 5; k < len; k++) {
                d.push_back(w[k]);
                if (fp16_unsafe_consts.count(w[k])) uses_unsafe_const = true;
                if (rsqrt_ids.count(w[k])) uses_rsqrt = true;
            }
            // Protect Sqrt/InverseSqrt/Length/Distance/Normalize and their 1-hop FMA consumers in FP32:
            // P5R world/view coordinates are in centimeters, so dot(v, v) overflows FP16 (65504) at ~2.56m,
            // collapsing normalize(to_cam) to (0,0,0) and causing a moving white sphere + un-faded light rays.
            if (uses_unsafe_const || ext == 8 /* Floor */ || ext == 10 /* Fract */ ||
                ext == 31 /* Sqrt */ || ext == 32 /* InverseSqrt */ ||
                ext == 66 /* Length */ || ext == 67 /* Distance */ || ext == 69 /* Normalize */ ||
                (ext == 50 /* Fma */ && uses_rsqrt)) {
                mark_taint(w[2]);
                if (ext == 32 /* InverseSqrt */) rsqrt_ids.insert(w[2]);
            } else if (fp32_types.count(w[1]) &&
                       (ext == 4 || ext == 37 || ext == 40 || ext == 43 ||
                        ext == 46 || ext == 48 || ext == 49 || ext == 50 || ext == 62 ||
                        (allow_gamma_fp16 && (ext == 29 || ext == 30)))) {
                candidates.push_back(w[2]);
            }
        } else if ((op == 127 || op == 129 || op == 131 || op == 133 || op == 136 ||
                    op == 142 || op == 143 || op == 144 || op == 145 || op == 148) &&
                   len >= 4) {
            auto& d = deps[w[2]];
            bool uses_unsafe_const = false;
            bool uses_rsqrt = false;
            for (uint32_t k = 3; k < len; k++) {
                d.push_back(w[k]);
                if (fp16_unsafe_consts.count(w[k])) uses_unsafe_const = true;
                if (rsqrt_ids.count(w[k])) uses_rsqrt = true;
            }
            if (uses_unsafe_const || (protect_div && op == 136 /* OpFDiv */) ||
                ((op == 133 /* OpFMul */ || op == 142 /* OpVectorTimesScalar */) && uses_rsqrt)) {
                mark_taint(w[2]);
            } else if (fp32_types.count(w[1]) &&
                       (op == 127 || op == 129 || op == 131 || op == 133 || op == 142 || op == 148)) {
                candidates.push_back(w[2]);
            }
        } else if (op == 79 /* OpVectorShuffle */ && len >= 5) {
            deps[w[2]] = {w[3], w[4]};
            if (fp32_types.count(w[1])) candidates.push_back(w[2]);
        } else if (op == 80 /* OpCompositeConstruct */ && len >= 4) {
            auto& d = deps[w[2]];
            for (uint32_t k = 3; k < len; k++) d.push_back(w[k]);
            if (fp32_types.count(w[1])) candidates.push_back(w[2]);
        } else if ((op == 81 /* OpCompositeExtract */ || op == 83 /* OpCopyObject */) && len >= 4) {
            deps[w[2]] = {w[3]};
            if (fp32_types.count(w[1])) candidates.push_back(w[2]);
        } else if (op == 82 /* OpCompositeInsert */ && len >= 5) {
            deps[w[2]] = {w[3], w[4]};
            if (fp32_types.count(w[1])) candidates.push_back(w[2]);
        } else if (op == 169 /* OpSelect */ && len >= 6) {
            deps[w[2]] = {w[3], w[4], w[5]};
            if (fp32_types.count(w[1])) candidates.push_back(w[2]);
        } else if (op == 245 /* OpPhi */ && len >= 5) {
            auto& d = deps[w[2]];
            for (uint32_t k = 3; k + 1 < len; k += 2) d.push_back(w[k]);
            if (fp32_types.count(w[1])) candidates.push_back(w[2]);
        } else if ((op == 128 || op == 130 || op == 132 || op == 134 || op == 135 ||
                    (op >= 137 && op <= 140) || (op >= 170 && op <= 179) || (op >= 194 && op <= 205)) &&
                   len >= 4) {
            auto& d = deps[w[2]];
            for (uint32_t k = 3; k < len; k++) d.push_back(w[k]);
        }
        i += len;
    }

    if (candidates.empty()) return false;

    while (!taint_stack.empty()) {
        uint32_t cur = taint_stack.back();
        taint_stack.pop_back();
        auto dit = deps.find(cur);
        if (dit == deps.end()) continue;
        for (uint32_t d : dit->second) {
            mark_taint(d);
        }
    }

    std::vector<uint32_t> final_targets;
    final_targets.reserve(candidates.size());
    for (uint32_t id : candidates) {
        if (!tainted.count(id) && !already_relaxed.count(id) && !builtins.count(id)) {
            already_relaxed.insert(id);
            final_targets.push_back(id);
        }
    }

    if (final_targets.empty()) return false;

    out.clear();
    out.reserve(in.size() + final_targets.size() * 3);
    out.assign(in.begin(), in.begin() + insert_pos);

    for (uint32_t id : final_targets) {
        out.push_back((3u << 16) | 71u);  // OpDecorate
        out.push_back(id);
        out.push_back(0u);               // DecorationRelaxedPrecision
    }

    out.insert(out.end(), in.begin() + insert_pos, in.end());
    return true;
}

// Rewrite GLSL.std.450 FMin/FMax/FClamp -> NMin/NMax/NClamp (Maxwell NaN semantics) and clamp scalar Log2 inputs to
// FLT_MIN (1.175e-38f) so 0 * Log2(0) never generates NaN on Mali/Xclipse fragment shaders.
bool patch_maxwell_nan_safe(const std::vector<uint32_t>& in, std::vector<uint32_t>& out) {
    enum : uint32_t {
        OpExtInstImport = 11, OpExtInst = 12, OpEntryPointOp = 15, OpConstant = 43, ModelFragment = 4,
        GlslLog2 = 30, GlslFMin = 37, GlslFMax = 40, GlslFClamp = 43,
        GlslNMin = 79, GlslNMax = 80, GlslNClamp = 81,
    };
    if (in.size() < 5) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    uint32_t glsl_id = 0, f32 = 0;
    bool is_fragment = false;
    size_t first_function = in.size();
    bool has_minmax = false, has_log2_f32 = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpExtInstImport && n.len >= 3 &&
            std::strcmp(reinterpret_cast<const char*>(w + 2), "GLSL.std.450") == 0) {
            glsl_id = w[1];
        } else if (n.op == OpEntryPointOp && n.len >= 3) {
            is_fragment |= (w[1] == ModelFragment);
        } else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) {
            f32 = w[1];
        } else if (n.op == OpFunction) {
            first_function = std::min(first_function, n.at);
        } else if (n.op == OpExtInst && n.len >= 6 && glsl_id && w[3] == glsl_id) {
            if (w[4] == GlslFMin || w[4] == GlslFMax || w[4] == GlslFClamp) has_minmax = true;
            else if (w[4] == GlslLog2 && n.len == 6 && f32 && w[1] == f32) has_log2_f32 = true;
        }
    }
    if (!is_fragment || !glsl_id || first_function >= in.size() || (!has_minmax && !has_log2_f32)) return false;

    uint32_t bound = in[3];
    const uint32_t eps_id = has_log2_f32 ? bound++ : 0u;
    out.clear();
    out.reserve(in.size() + (has_log2_f32 ? 64 : 0));
    out.insert(out.end(), in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == first_function && eps_id) {
            out.insert(out.end(), {(4u << 16) | OpConstant, f32, eps_id, 0x00800000u});
        }
        const uint32_t* w = &in[n.at];
        if (n.op == OpExtInst && n.len >= 6 && w[3] == glsl_id) {
            if (w[4] == GlslFMin || w[4] == GlslFMax || w[4] == GlslFClamp) {
                const uint32_t repl = w[4] == GlslFMin ? GlslNMin : (w[4] == GlslFMax ? GlslNMax : GlslNClamp);
                out.insert(out.end(), w, w + n.len);
                out[out.size() - n.len + 4] = repl;
                continue;
            }
            if (w[4] == GlslLog2 && n.len == 6 && w[1] == f32 && eps_id) {
                const uint32_t clamped = bound++;
                out.insert(out.end(), {(7u << 16) | OpExtInst, f32, clamped, glsl_id, GlslNMax, w[5], eps_id});
                out.insert(out.end(), {w[0], w[1], w[2], w[3], w[4], clamped});
                continue;
            }
        }
        out.insert(out.end(), w, w + n.len);
    }
    out[3] = bound;
    return true;
}

// Clamp fragment outputs targeting R11G11B10F (NVN 0x3f) via GLSL NClamp(0.0, 64512.0) so NaN/negative/Inf values
// cannot corrupt native B10G11R11_UFLOAT_PACK32 or poison downstream RGBA16F blurs on Mali/Xclipse.
bool clamp_ufloat_fragment_outputs(const std::vector<uint32_t>& in, uint32_t ufloat_mask, std::vector<uint32_t>& out) {
    enum : uint32_t {
        OpExtInstImport = 11, OpExtInst = 12, OpMemoryModel = 14, OpEntryPointOp = 15,
        OpConstant = 43, OpConstantComposite = 44, OpStore = 62,
        StorageOutput = 3, ModelFragment = 4, GlslNClamp = 81,
    };
    if (in.size() < 5 || !ufloat_mask) return false;

    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }

    uint32_t glsl_id = 0, f32 = 0, v4f = 0, ptr_f32 = 0, ptr_v4f = 0;
    bool is_fragment = false;
    size_t mem_model_at = in.size();
    size_t first_function = in.size();
    std::unordered_map<uint32_t, uint32_t> location;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpExtInstImport && n.len >= 3 &&
            std::strcmp(reinterpret_cast<const char*>(w + 2), "GLSL.std.450") == 0) {
            glsl_id = w[1];
        } else if (n.op == OpMemoryModel) {
            mem_model_at = std::min(mem_model_at, n.at);
        } else if (n.op == OpEntryPointOp && n.len >= 3) {
            is_fragment |= (w[1] == ModelFragment);
        } else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) {
            location[w[1]] = w[3];
        } else if (n.op == OpTypeFloat && n.len == 3 && w[2] == 32) {
            f32 = w[1];
        } else if (n.op == OpTypeVector && n.len == 4 && f32 && w[2] == f32 && w[3] == 4) {
            v4f = w[1];
        } else if (n.op == OpTypePointer && n.len == 4 && w[2] == StorageOutput) {
            if (f32 && w[3] == f32) ptr_f32 = w[1];
            else if (v4f && w[3] == v4f) ptr_v4f = w[1];
        } else if (n.op == OpFunction) {
            first_function = std::min(first_function, n.at);
        }
    }
    if (!is_fragment || !f32 || first_function == in.size() || (!glsl_id && mem_model_at == in.size())) return false;

    std::unordered_map<uint32_t, bool> out_ptrs;  // ptr id -> true if vec4, false if scalar f32
    bool need_vec4 = false;
    bool any_store = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpVariable && n.len >= 4 && w[3] == StorageOutput) {
            const bool is_vec = (ptr_v4f && w[1] == ptr_v4f);
            if (!is_vec && !(ptr_f32 && w[1] == ptr_f32)) continue;
            auto lit = location.find(w[2]);
            if (lit == location.end() || lit->second >= 8 || !((ufloat_mask >> lit->second) & 1u)) continue;
            out_ptrs[w[2]] = is_vec;
        } else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 5 && out_ptrs.count(w[3])) {
            if (out_ptrs[w[3]]) out_ptrs[w[2]] = false;
        } else if (n.op == OpStore && n.len >= 3) {
            auto pit = out_ptrs.find(w[1]);
            if (pit != out_ptrs.end()) {
                any_store = true;
                need_vec4 |= pit->second;
            }
        }
    }
    if (!any_store) return false;

    uint32_t bound = in[3];
    const bool inject_glsl = (glsl_id == 0);
    if (inject_glsl) glsl_id = bound++;
    const uint32_t c_zero_f = bound++;
    const uint32_t c_max_f = bound++;
    uint32_t c_zero_v4 = 0, c_max_v4 = 0;
    std::vector<uint32_t> consts;
    consts.insert(consts.end(), {
        (4u << 16) | OpConstant, f32, c_zero_f, 0x00000000u,  // 0.0f
        (4u << 16) | OpConstant, f32, c_max_f, 0x477C0000u,   // 64512.0f (max finite 10-bit B in B10G11R11_UFLOAT)
    });
    if (need_vec4 && v4f) {
        c_zero_v4 = bound++;
        c_max_v4 = bound++;
        consts.insert(consts.end(), {
            (7u << 16) | OpConstantComposite, v4f, c_zero_v4, c_zero_f, c_zero_f, c_zero_f, c_zero_f,
            (7u << 16) | OpConstantComposite, v4f, c_max_v4, c_max_f, c_max_f, c_max_f, c_max_f,
        });
    }

    out.clear();
    out.reserve(in.size() + consts.size() + 48);
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (inject_glsl && n.at == mem_model_at) {
            out.insert(out.end(), {(6u << 16) | OpExtInstImport, glsl_id,
                                   0x4C534C47u, 0x6474732Eu, 0x3035342Eu, 0x00000000u});
        }
        if (n.at == first_function) out.insert(out.end(), consts.begin(), consts.end());
        if (n.op == OpStore && n.len >= 3) {
            auto pit = out_ptrs.find(in[n.at + 1]);
            if (pit != out_ptrs.end()) {
                const bool is_vec = pit->second;
                const uint32_t ty = is_vec ? v4f : f32;
                const uint32_t lo = is_vec ? c_zero_v4 : c_zero_f;
                const uint32_t hi = is_vec ? c_max_v4 : c_max_f;
                const uint32_t clamped = bound++;
                out.insert(out.end(), {(8u << 16) | OpExtInst, ty, clamped, glsl_id, GlslNClamp, in[n.at + 2], lo, hi});
                std::vector<uint32_t> w(in.begin() + long(n.at), in.begin() + long(n.at + n.len));
                w[2] = clamped;
                out.insert(out.end(), w.begin(), w.end());
                continue;
            }
        }
        out.insert(out.end(), in.begin() + long(n.at), in.begin() + long(n.at + n.len));
    }
    out[3] = bound;
    return true;
}

// Rewrite fragment Output locations in `unused_mask` (trimmed/unbound MRT slots) to StorageClass Private so
// the Vulkan driver's compiler dead-code-eliminates all shader math feeding unused MRT outputs.
bool strip_unused_fragment_outputs(const std::vector<uint32_t>& in, uint32_t unused_mask, std::vector<uint32_t>& out) {
    enum : uint32_t {
        OpName = 5, OpMemberName = 6, OpEntryPointOp = 15, OpStore = 62, OpMemberDecorate = 72,
        StorageOutput = 3, StoragePrivate = 6, ModelFragment = 4,
    };
    if (in.size() < 5 || !unused_mask) return false;
    std::vector<Inst> insts;
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16;
        if (!len || i + len > in.size()) return false;
        insts.push_back({i, in[i] & 0xffff, len});
        i += len;
    }
    std::map<uint32_t, uint32_t> location;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> ptr;
    std::map<uint32_t, size_t> defined_at;
    bool fragment = false;
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op == OpEntryPointOp && n.len >= 3) fragment |= w[1] == ModelFragment;
        else if (n.op == OpDecorate && n.len >= 4 && w[2] == DecorationLocation) location[w[1]] = w[3];
        else if (n.op == OpTypePointer && n.len == 4) ptr[w[1]] = {w[2], w[3]};
        if (n.op >= 19 && n.op <= 39 && n.len >= 2) defined_at[w[1]] = n.at;
    }
    if (!fragment) return false;

    std::unordered_set<uint32_t> patched_vars;
    std::map<uint32_t, uint32_t> patched;  // var or access-chain id -> pointee type id
    size_t insert_at = in.size();
    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if (n.op != OpVariable || n.len < 4 || w[3] != StorageOutput) continue;
        auto l = location.find(w[2]);
        if (l == location.end() || l->second >= 32 || !(unused_mask >> l->second & 1)) continue;
        auto p = ptr.find(w[1]);
        if (p == ptr.end() || p->second.first != StorageOutput) return false;
        patched_vars.insert(w[2]);
        patched[w[2]] = p->second.second;
        insert_at = std::min(insert_at, n.at);
    }
    if (patched_vars.empty()) return false;

    for (const Inst& n : insts) {
        const uint32_t* w = &in[n.at];
        if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4 && patched.count(w[3])) {
            auto p = ptr.find(w[1]);
            if (p == ptr.end()) return false;
            patched[w[2]] = p->second.second;
        } else if (n.op == OpLoad && n.len >= 4 && patched.count(w[3])) {
            // Reading a Private variable is valid with the original load type.
        } else if (n.op == OpStore && n.len >= 3) {
            if (patched.count(w[2])) return false;
        } else if (n.op != OpName && n.op != OpMemberName && n.op != OpEntryPointOp &&
                   n.op != OpDecorate && n.op != OpMemberDecorate && n.op != OpVariable) {
            for (const auto& [id, pointee] : patched) {
                for (uint32_t k = 1; k < n.len; k++)
                    if (w[k] == id && (other_pointer_use(w, n.op, n.len, id, false) || n.op == 169 || n.op == 245))
                        return false;
            }
        }
    }

    uint32_t bound = in[3];
    std::map<uint32_t, uint32_t> private_ptr;
    std::vector<uint32_t> globals;
    for (const auto& [id, pointee] : patched) {
        auto& pid = private_ptr[pointee];
        if (!pid) {
            if (defined_at.count(pointee) && defined_at[pointee] >= insert_at) return false;
            pid = bound++;
            globals.insert(globals.end(), {(4u << 16) | OpTypePointer, pid, StoragePrivate, pointee});
        }
    }

    const bool interface_private = in[1] >= 0x10400;
    out.assign(in.begin(), in.begin() + 5);
    for (const Inst& n : insts) {
        if (n.at == insert_at) out.insert(out.end(), globals.begin(), globals.end());
        std::vector<uint32_t> w(in.begin() + n.at, in.begin() + n.at + n.len);
        if (n.op == OpEntryPointOp && !interface_private) {
            size_t k = 3;
            while (k < w.size() && (w[k] >> 24) != 0) k++;
            std::vector<uint32_t> e(w.begin(), w.begin() + std::min(k + 1, w.size()));
            for (size_t j = k + 1; j < w.size(); j++)
                if (!patched_vars.count(w[j])) e.push_back(w[j]);
            e[0] = uint32_t(e.size()) << 16 | OpEntryPointOp;
            w = std::move(e);
        } else if (n.op == OpDecorate && n.len >= 3 && patched_vars.count(w[1])) {
            continue;
        } else if (n.op == OpVariable && n.len >= 4 && patched_vars.count(w[2])) {
            w[1] = private_ptr[patched[w[2]]];
            w[3] = StoragePrivate;
        } else if ((n.op == OpAccessChain || n.op == OpInBoundsAccessChain) && n.len >= 4 && patched.count(w[2])) {
            w[1] = private_ptr[patched[w[2]]];
        }
        out.insert(out.end(), w.begin(), w.end());
    }
    out[3] = bound;
    return true;
}

std::vector<uint32_t> patched_spirv(const ShaderInfo* s, const uint8_t* kinds, uint32_t unwritten, bool* int_inputs,
                                    uint32_t ufloat_outputs, uint32_t unused_outputs) {
    std::vector<uint32_t> code = s->spirv, next;  // each pass reads `code` and leaves its result in `next`
    if (strip_interlock(code, next)) code.swap(next);
    if (s->stage == ShaderStage::Fragment && unused_outputs &&
        strip_unused_fragment_outputs(code, unused_outputs, next)) {
        code.swap(next);
        static int strip_logs = 0;
        if (strip_logs++ < 12)
            log("nvn/vk: shader %s: stripped unused MRT output(s) %#x", s->hash.c_str(), unused_outputs);
    }
    bool is_int = kinds && patch_int_inputs(code, kinds, next);
    if (is_int) code.swap(next);
    if (int_inputs) *int_inputs = is_int;
    if (s->stage == ShaderStage::Compute && s->control.shared_size &&
        resize_shared_memory(code, s->control.shared_size, next)) {
        code.swap(next);
        log("nvn/vk: shader %s: shared memory declared as %u bytes", s->hash.c_str(), s->control.shared_size);
    }
    if (unwritten) {
        bool ok = default_unwritten_inputs(code, unwritten, next);
        if (ok) code.swap(next);
        log("nvn/vk: shader %s: inputs %#x not written by the vertex stage%s", s->hash.c_str(), unwritten,
            ok ? " read (0, 0, 0, 1)" : ", left as they are");
    }
    if (clamp_uniform_indices(code, next, nullptr)) code.swap(next);
    if (s->stage == ShaderStage::Fragment)
        if (float t = opaque_threshold_for(s->hash); t > 0 && opaque_threshold(code, t, next)) {
            code.swap(next);
            static int logged = 0;
            if (logged++ < 8) log("nvn/vk: shader %s: alpha >= 1 tests take %g as opaque", s->hash.c_str(), t);
        }
    static const bool zero_outputs = [] {  // NX_ZERO_VS_OUTPUTS=0 turns it off (1 turns it on for MoltenVK, not tried)
        const char* e = std::getenv("NX_ZERO_VS_OUTPUTS");
#if defined(__APPLE__)
        const bool v = e && e[0] == '1';
#else
        const bool v = !(e && e[0] == '0');
#endif
        if (e && e[0]) log("nvn/vk: NX_ZERO_VS_OUTPUTS=%s -> %s", e, v ? "on" : "off");
        return v;
    }();
    if (zero_outputs && s->stage == ShaderStage::Vertex && zero_vertex_outputs(code, next)) code.swap(next);
    static const bool invariant = [] {
        const char* e = std::getenv("NX_INVARIANT");  // off by default: it did not change the Intel silhouettes
        return e && std::atoi(e) != 0;
    }();
    if (invariant && s->stage == ShaderStage::Vertex && make_position_invariant(code, next)) code.swap(next);
    static const bool fc = [] {
        const char* e = std::getenv("NX_FLOAT_CONTROLS");
        const bool v = e && std::atoi(e) != 0;
        if (e && e[0]) log("nvn/vk: NX_FLOAT_CONTROLS=%s -> %s", e, v ? "on" : "off");
        return v;
    }();
    if (fc && s->stage != ShaderStage::Compute && preserve_inf_nan(code, next)) code.swap(next);
    static const bool mali_opt = [] {
        const char* e = std::getenv("NX_MALI_SPIRV_OPT");
        return e && e[0] == '1';
    }();
    if (mali_opt && optimize_spirv_mali(code, next)) code.swap(next);
    static const bool early_tests_on = [] {
        if (const char* no = std::getenv("NX_NO_MALI_EARLY_TESTS"); no && no[0] == '1') return false;
        if (const char* e = std::getenv("NX_MALI_EARLY_TESTS"); e && e[0] == '1') return true;
#if defined(__ANDROID__)
        return is_mali() && !is_mali_legacy_driver();
#else
        return false;
#endif
    }();
    if (early_tests_on && s->stage == ShaderStage::Fragment && inject_early_fragment_tests_mali(code, next)) {
        code.swap(next);
        static int early_logs = 0;
        if (early_logs++ < 8) log("nvn/vk: shader %s: injected EarlyFragmentTests for Mali FPK hardware culling", s->hash.c_str());
    }
    static const bool mali_fp16_bloom = [] {
        const char* e = std::getenv("NX_MALI_FP16_BLOOM");
        return e && e[0] == '1';
    }();
    static const bool mali_fp16_all = [] {
        const char* e = std::getenv("NX_MALI_FP16");
        return e && e[0] == '1';
    }();
    // Under NX_SHADOWS=0, fold OpImageSampleDrefImplicitLod/ExplicitLod (89/90) -> 1.0f and
    // OpImageDrefGather (97) -> vec4(1.0f) BEFORE FP16 taint analysis so dead shadow fetches
    // neither execute nor taint downstream lighting math.
    static const bool fold_shadow_dref = [] {
        const char* se = std::getenv("NX_SHADOWS");
        if (!(se && se[0] == '0')) return false;
        const char* no = std::getenv("NX_NO_SHADOW_FOLD");
        return !(no && no[0] == '1');
    }();
    if (fold_shadow_dref && s->stage == ShaderStage::Fragment && code.size() >= 5) {
        uint32_t f32_ty = 0, v4f_ty = 0;
        size_t first_fn = code.size();
        uint32_t dref_scalar = 0, dref_gather = 0;
        for (size_t i = 5; i < code.size();) {
            const uint32_t len = code[i] >> 16, op = code[i] & 0xffff;
            if (!len || i + len > code.size()) {
                dref_scalar = dref_gather = 0;
                break;
            }
            if (op == OpTypeFloat && len == 3 && code[i + 2] == 32) f32_ty = code[i + 1];
            else if (op == OpTypeVector && len == 4 && f32_ty && code[i + 2] == f32_ty && code[i + 3] == 4)
                v4f_ty = code[i + 1];
            else if (op == OpFunction) first_fn = std::min(first_fn, i);
            else if ((op == 89u /* OpImageSampleDrefImplicitLod */ || op == 90u /* OpImageSampleDrefExplicitLod */) &&
                     len >= 6 && f32_ty && code[i + 1] == f32_ty) {
                dref_scalar++;
            } else if (op == 97u /* OpImageDrefGather */ && len >= 6 && v4f_ty && code[i + 1] == v4f_ty) {
                dref_gather++;
            }
            i += len;
        }
        if (f32_ty && (dref_scalar > 0 || dref_gather > 0) && first_fn < code.size()) {
            uint32_t bound = code[3];
            const uint32_t one_f = bound++;
            const uint32_t one_v4 = (dref_gather > 0 && v4f_ty) ? bound++ : 0u;
            next.clear();
            next.reserve(code.size() + 12);
            next.assign(code.begin(), code.begin() + 5);
            for (size_t i = 5; i < code.size();) {
                const uint32_t len = code[i] >> 16, op = code[i] & 0xffff;
                if (!len || i + len > code.size()) break;
                if (i == first_fn) {
                    next.insert(next.end(), {(4u << 16) | 43u /* OpConstant */, f32_ty, one_f, 0x3f800000u});
                    if (one_v4) {
                        next.insert(next.end(), {(7u << 16) | 44u /* OpConstantComposite */, v4f_ty, one_v4,
                                                 one_f, one_f, one_f, one_f});
                    }
                }
                if ((op == 89u || op == 90u) && len >= 6 && code[i + 1] == f32_ty) {
                    next.insert(next.end(), {(4u << 16) | 83u /* OpCopyObject */, f32_ty, code[i + 2], one_f});
                } else if (op == 97u && len >= 6 && one_v4 && code[i + 1] == v4f_ty) {
                    next.insert(next.end(), {(4u << 16) | 83u /* OpCopyObject */, v4f_ty, code[i + 2], one_v4});
                } else {
                    next.insert(next.end(), code.begin() + i, code.begin() + i + len);
                }
                i += len;
            }
            next[3] = bound;
            code.swap(next);
            static int dref_logs = 0;
            if (dref_logs++ < 15)
                log("nvn/vk: shader %s: NX_SHADOWS=0 folded %u Dref + %u DrefGather tap(s) to 1.0",
                    s->hash.c_str(), dref_scalar, dref_gather);
        }
    }
    // Verified P5R-specific taint-protected Mali FP16 allowlist (NOT global FP16):
    // covers P00 normal-buffer shaders (6-bit B10G11R11F output), P01 deferred light volumes, Post-FX
    // (excl. FXAA dfe4e3fd), 1280x720 HUD, and verified 3D diffuse/transparent shaders. Override: NX_MALI_P5R_FP16=0.
    static const bool mali_p5r_fp16 = [] {
        if (const char* e = std::getenv("NX_MALI_P5R_FP16")) return e[0] != '0';
#if defined(__ANDROID__)
        return is_mali() && !is_mali_legacy_driver();
#else
        return false;
#endif
    }();
    // Sorted taint-audited P5R Mali FP16 allowlists (O(log N) binary_search; excludes FXAA dfe4e3fd/ddd65478,
    // R32F depth/exposure shaders, packed-bitfield shaders, and self-feedback refraction d3e70fa8).
    static constexpr std::array<std::string_view, 351> kP5rSafeFp16 = {{
        "00ba6c7084435602", "00ba830730de9117", "00c9a5a4195e160d", "00d1b7c9ef0bfb84",
        "00fd0132d75adade", "01758c50a483ce84", "022838b6688d8103", "04453da023d6fb27",
        "04a441212fb72d4e", "04d5bb9f0f4ec028", "050b9d6a8c441d15", "059c61559cb38acb",
        "05bac27356876b8d", "0630932166c25524", "0654de01c6f23531", "06e3d6a819521af6",
        "080e7d1291eba530", "085247e53270c367", "087c7e18d2827d06", "089da3846f6a3b46",
        "0953762e8f531c5a", "09cf196fd4954709", "0c3474542ace1cd7", "0e1e3ef3ecb4a3e0",
        "0e4f23115a0d2f8f", "0fc26f227b405909", "10c77cc52e6d1e62", "121a04677f550add",
        "13266c0fd292461e", "142eb2880f0a6d03", "143bf181bc9ada47", "15c9aee92bf03669",
        "1622b8c9747b1cd8", "173987c46fcdf1f4", "17568721261622f9", "17b0f13bc4d11dc7",
        "196c55bb151d0d4d", "1998ab4c1217029f", "1a7a5c3e3f228220", "1b955fda1f655b7c",
        "1bb2d6743f63b705", "1bbc406f0ac06a9f", "1c62eea589d94325", "1d635f774adc23bb",
        "1e0455ccc9923f2e", "20ad01e01c546e78", "217081275c4ccef1", "21948fb86ee51c72",
        "2205365d04479a65", "23de482b86f7567d", "247f32f994461a45", "24961ad83cbcf45e",
        "2542ca905bf8be67", "25662835aff9dab3", "26ba9fe8131fe68d", "2732582df660eeed",
        "27451aa43c66d6f0", "292221e7fcea8c48", "29bb7e521967a3fa", "2a5d831400f68bab",
        "2a8bd64a393886a6", "2bff54aa2245da47", "2cdc81f9ac23155f", "2d57cf7c26159eda",
        "2d97d74f9d99727f", "2dc4bae260e95207", "2fa6a81ce37ca802", "304d4348b6a0d452",
        "31da0c7722a991cb", "31f1e7bb580fe831", "325b4442578fd1d6", "32e7cbfcc5c4bec1",
        "32ed7d88c70e522a", "3431e2c1b4dd3a4f", "343e791d00d94c05", "34779330134e358d",
        "351ae53191f8d8c4", "36453b7900617a32", "36a7ca45557070c5", "36aa7e1dc5bfbab1",
        "379da9a75a76687b", "39adb41146dce477", "39faa94c61158cb2", "3b26f0b0be648560",
        "3d003b2a689dca0f", "3e420eb09a817f50", "3ffece148d442ffc", "405b19fe101d8afa",
        "40869c9ceff9e22a", "40d4218aa161131d", "419e182aeddd72f9", "41e742977ddb9dd9",
        "41e9dde2cf7806ec", "42b7df6c294d56f7", "4311f88b76dc8265", "460c92c68f49441a",
        "472ac08c8009fc13", "47a4f1a3f2fa9083", "47b893e68afeaf40", "4a391296f58925a6",
        "4c71cb02c24838f3", "4cfeff10f4f6522f", "5001e4fbe2cfad6b", "501330a43627acfc",
        "505c10d336fb30a8", "50f9e703e1208c25", "516830bf09f02443", "52f603e5540a6c3f",
        "53cb6235ce27af51", "549255bdc3d78362", "566b2d86b1bf796f", "56cd706f746f77b3",
        "57ebc0498b042cb4", "587cd6e45a0e29db", "5ae489fb64bbf8d8", "5b94dab5741d30a2",
        "5c5cb4e89e72b58c", "5d1a13754d451b3c", "5dd9cac507577bec", "6004e7f35030c986",
        "608c8d3818e4b8ea", "60d9b4ceeb72761b", "6103f5f6cb2c2247", "6177e5f3a8512b5d",
        "61a27fed465427bf", "61cca918a81ab5e3", "628b26fb77a26fef", "628cbd0c7191fcef",
        "6290c7e12739d8af", "63cca46452f28d00", "655b99c74508b4ba", "6645e48d51e206cc",
        "67081171c984a1c5", "67574a4d21ee3e8e", "686b521d2ff8aa4b", "68d69b57ce932bb6",
        "691869417eef85c4", "692cc4e242b0e97c", "69c320a69b77ff68", "6a3bd13a0f263d08",
        "6c095dd65e6506de", "6d08c5004744e0e8", "6d2294d7ba03d188", "6d605e4c1c80471a",
        "6dce0409a428c3b7", "6ee818ce86114cab", "701ec115e60faabf", "705c7a0e492573e3",
        "7162039867010b63", "725e26637951156b", "74447f45cf9fbf60", "75097a472812eccf",
        "752f1897e5527f42", "7567fd47c37f5064", "76c965a6e35fedfa", "770615bc8f49dbd7",
        "7864e5cda31dcf6c", "78c72d9a9914f730", "79373fadf02a579b", "7d047c3e49d593fc",
        "7d050027522dd421", "7fb0d53cbde2ee52", "81bc864e852429ac", "821195991d61e5f9",
        "821285f6a3cea5dd", "82507916b67e86ac", "83000df0e472722a", "83c251ae6fe9e535",
        "8539ac120183b7d8", "85d5c94fe37dd985", "867c8d319739f36c", "86a1988ae55e53b7",
        "86b59d12b5721ce4", "87e250374b769dd8", "87f4b5b53fd31b6e", "8870fbde1343b44f",
        "895aa990a561bb6e", "8a330653feaa44b8", "8b33eac2b0db91df", "8c2d59bc4cbf4845",
        "8d07f0b80ccf45d6", "8d9884885627d3ba", "8e7e2d2751abce1d", "8f8b22123c9f7207",
        "8fb910bfbf6dfad3", "9016d81d14270515", "91dda12c495cbb26", "928fffee0737924f",
        "94328034e2225cea", "94980f376d0046b1", "969a412cc29ff34d", "96bc2890e9d4d2f8",
        "974f73171cf05d85", "98013984b3dd6065", "9874f20f803c0b6e", "991d12b54d446865",
        "996e7e63c639381c", "9a02e3dddc16cab0", "9a60dc641b60bcff", "9b4c52ee50fd65dc",
        "9b68879cd3c6a6e5", "9b86b3a2816a7382", "9c4bf41fa0c72a2c", "9cacc5b93df36263",
        "9d439d88f8fd316b", "9dcec6a730abc440", "9ea06884158f3e9b", "9ee314600d1833b4",
        "9f22cdf7bb2c920d", "9fde23aaab5b23bd", "a01dc0e5bbd14326", "a210a002b55595ae",
        "a23291e2c7e9223c", "a3b5e6c8130a737e", "a428e9a2232c876b", "a5d82f4b47085b04",
        "a6a55591d2509060", "a7f38a9a4614c45e", "a80038319b081e11", "a8caf4e786ee5407",
        "a9abaff78b92b1b4", "aa0946831240013c", "ab72fc5f8d7354cd", "abc87c3c392772bb",
        "ad2d19b6b4ad8afd", "ad4493b480cdc529", "ae9b7c02ba0d5fb5", "af20939b0825b206",
        "af48a047345f2fc8", "afc18d0a8dc16f60", "b05514fe1afc46ea", "b14de09a7f9cc99e",
        "b163caabcb289553", "b18497e7f61c9ea9", "b184d9b503b84e89", "b1c84dc8e2634975",
        "b1fb6f6a80e346eb", "b315a24bcebcab17", "b3641b62f6de309f", "b38324d22f60c7de",
        "b3be95e957917659", "b48d4b8ec7ebd320", "b4fd6e7eea224c27", "b51acc4f5b731388",
        "b670f51317832410", "b82193e4d7196f5f", "b97abfd993600083", "bb5a6a21d9ecf3be",
        "bbc67fa46155adf0", "bbdc3064c549893c", "bc72dbe180ce69f0", "bc931cb8f4f3350b",
        "bcbfbca47ee578ea", "bd4ca2a1718527e8", "bd648ac1087935ff", "be454f4f1fb1a307",
        "c0840307c80f7036", "c0977c8b6cd7e768", "c177ede25115e7fd", "c1c1f1999438c5f5",
        "c1d2e0ea90e11932", "c2bbfb8dac5d5773", "c35534f8ee029e27", "c35aa717006cb95b",
        "c3837400f711b385", "c436b6fddb085a29", "c4b48ca44071644b", "c4cbc9e107d58c8b",
        "c5a7d72c0c3493de", "c5cf443f8ee85e6e", "c6683d82c609a3ed", "c736d6eae4faaeae",
        "c8ce86f6d0967d85", "c96c2e142caea2cc", "c9daa3379bee8450", "cb0845012b7a13b8",
        "cb5128e0d96035ee", "cba2d945f72753ad", "ccbc60bbcd78ec1d", "cd790d544aed7815",
        "cdf46bfeca5b418b", "ce92ef4be58f6b8f", "cef8c17ab77a0c01", "d18ab515df9a0941",
        "d1ba8eeb7c82c69e", "d32830af799692d2", "d38aad6faa5c1a90", "d3aab0d9f3902e28",
        "d3b710c5179c2064", "d40280a103c6bfdf", "d5647d9d864472d7", "d586c22f9c5bc8cd",
        "d59800304aea4d1a", "d5fad600d6211e36", "d5fc020c11402c0a", "d685db5c2f0a6a8b",
        "d6a9804eb7ba457b", "d72d34e3024641c3", "d91c3e65a0abf0e7", "da45dbb91bb41810",
        "dc3df068bed4804f", "dc57540a57c71626", "dca5370899684042", "dcb394989a7cadcd",
        "df28dc18af0149f9", "dfdda918f0554580", "e064768d0d334061", "e211cb47441bbda0",
        "e24e3cba2b20ec74", "e262d3d1464b8a6f", "e2e62c7e4c49a537", "e3dfaca3648ce569",
        "e550bf35bf6f5623", "e6d116b9849156e5", "e74b57829c62757b", "e9239158aa25fc6e",
        "e98a902e639ee6bf", "e9957139692172df", "e9961a6331f5277b", "ea936e7df85816cc",
        "eaec6eb55198d763", "ec9cc20829302946", "ecca4155262ba80c", "edb1d4ea49f0346f",
        "eeaea3496696c175", "eeb52529b49f7d4e", "f00a74654b8973df", "f02b9ce3f6c63107",
        "f04ccf2b9e681f0e", "f096aa0808a61bb5", "f24e72611f94cdb9", "f2c6c3a45bfadb77",
        "f3a789b2b5dd782b", "f6c3358594875a8b", "f7b07fd2049e4e53", "f7b1c032dd091cdb",
        "f7da485efd9c8f46", "f8469af77a46e6b2", "f89fc63bfc678a77", "f8e321f554b46633",
        "f9310714c1d47f15", "f952ebbb00cdaed1", "fa3e06c23bdeec48", "fb123982f1df878e",
        "fbbde3d3bca11472", "fc35dde63b915fee", "fc767ab8168680c5", "fcfbbc606c3e6757",
        "fed22c18f911b0b3", "ff3d0f1850db7343", "ffc66ede8802e2d4"
    }};
    static constexpr std::array<std::string_view, 265> kP5rSafeFp16Dref = {{
        "0118b9293acdb83d", "01c38512e4c208d0", "03043323811aa8ab", "0335ba177c150d93",
        "073441753bbcbc25", "0740c26c0ff58820", "079e15bf47aa284d", "0867498838e0ec5b",
        "088ed42f780e9ce5", "094bf33ab9a5f8fa", "0c84c590ef9e039e", "0d1c3f008bfc7301",
        "0d355c1b6aa0f014", "1088547e2f817cbe", "12ccf4b20a7ace30", "13296829facc756b",
        "13c166b528c4c4fb", "13f371e519726d0e", "14bbb8bc9f4fe957", "15cd96e6f47e42c0",
        "181c102e96817931", "18a3c23c5637c0e2", "194d6869038cbd10", "19646b16c7218f50",
        "19d6a6a3eacd24b0", "1ad03094e5cb014a", "1af5e4109ad901be", "1af7dd00853a18da",
        "1d3ea391a1362061", "1e79d77f29f576cc", "1f95a77f087c4f84", "1fb6923f9cb54713",
        "2524253ee0a72e3c", "261d1085c883c5a5", "27d914f0aa596d10", "27e3e2221fcfaf26",
        "2a4e8d7e50eb3b40", "2a99e08910e7605b", "2b1ddf51b8e3d76d", "2b86af3fdb9d6630",
        "2c40ce8634a067d9", "2c55c0b63984bea3", "2c9d6cf1be6cded3", "2d7a696919fa7907",
        "2d7e5d6e70dd40bb", "2f3c76357143fa04", "318b43e0381fb8a0", "3392cf6f3fe8ff0c",
        "33e0105dfc38299a", "34881cecf63f2276", "34e5f277249d7563", "35b362e0f1df75fa",
        "3829fff20ab167e4", "39dc34af32f36408", "3afd31195ad8bca9", "3c78ab161322f596",
        "3dab4fc5fc977b1b", "3e6d57a5f1d949ef", "3eabb1d0db10a159", "41b3448302810030",
        "425932338277acc9", "43637995d83f0697", "4629d9c41850766a", "46446e263b5d9466",
        "46c7dc62297b938b", "47112f5436f59243", "478a699863710575", "47cb9ae0c95d1d44",
        "47dbc58091d8a44b", "4837ac97e99f5a53", "49160860e2d28315", "4a416588480c1ff6",
        "4ba219dcb9aa1879", "4ca7c209bcfb4463", "4fc7155af80e4ebf", "504686f10e84d4e8",
        "508281607b3a4ab6", "517bfb1a03c21c08", "51ce7866d20a64ca", "5292b15c4f65fb03",
        "5315856ab2a46e5d", "544598533897e9e7", "54fcc3d116042148", "574f2c3238c645d9",
        "5a88ae4b848bc206", "5bb4208e2d2000f8", "5bbdb96d78056ce0", "5bcd6de605c5ed90",
        "5be4fbda1cd342d3", "5bf551b0d4ee9aca", "5c961a8dd77178aa", "5db3885ec40c3279",
        "5e9daed738547b32", "5f295ea9ac0ed65c", "5f58907fa2303abc", "5f89fd98d8734cbe",
        "60d1b9596d763981", "60f7603d303d77d1", "6185de72ed71187a", "62e93bc100a1c9b8",
        "67ced462d1d40330", "6890d1c8409f8c0d", "698b07bd5e063517", "69d3356b11e7a5b9",
        "6ad48b8616e07516", "6b5558c8d580f749", "6cac8094aabef3dd", "6d9904c51fb4338c",
        "6e07770876196fa2", "6fb7fe7d1f28be64", "72354669e873cde4", "740d776fd758207e",
        "765128cca58c1987", "772d093e45c05d4a", "77830216077e5532", "77a12c80fe155aab",
        "77eea9294246dded", "784c105e75dcf4b1", "7953bee62acb1625", "7a8f4d5c341f6ba1",
        "7af6e1bfdc144062", "7d994643ccab83fd", "7ed46e9fee9383c7", "7f5a1c0b4be7dab3",
        "7f782ad6a5fcdaea", "7fd3fa3a4e60f897", "8183be2bc3e26b96", "82196e0276199226",
        "83b1a312ad0241aa", "863ee068171980f3", "88c31928f862731b", "890ac654f3c46566",
        "894d27bde88608f1", "89df879ec79fc7f6", "8c70d521b60e77f2", "8c9ff8d2f2f2f8c9",
        "8d267c85c9106d25", "8e59af2a77b8876f", "8f0a93c02ccc4ffb", "91615d4df6255602",
        "93dbf535b80fe752", "944e84159a5566b8", "94e60213d7a90a34", "94ebea417bd1064d",
        "961643182ec61ab1", "9670c63c370e469d", "9800cddb60a72209", "9862e4fb4e26567e",
        "98ee63a399cb6521", "99c8e193c8ab17f3", "9ac780d8f03bb94b", "9b2fcd68fe36fd66",
        "9c445774af8739ea", "9c7d5de0caf8c245", "9d86447d177d47d1", "9dc148acca5aa63c",
        "9dfddf294d6dd57e", "9e3df5734efc12b1", "9e68528adf88439b", "9efca3c3cd51459c",
        "a00e36659781c6f8", "a0f1539035e4b4b1", "a12c53fbd98015c6", "a179edf4a41f6f21",
        "a1ba249356f91097", "a1e9ed940ea541b8", "a5b8c9b61855e6eb", "a61673ca085e8e54",
        "a7612d6a1817ea4c", "a7b9a1ecd9214f21", "a98660770087d368", "a99ed958a55f61f7",
        "aa48c02f27ff1681", "aae9987abed16b5e", "ab72b8152bd389a6", "ae7ff1e14d69c48a",
        "ae994a936bcaa111", "af792b5129bec71c", "afa0177277a92db5", "afc4ca982ca32b84",
        "b162ce9434ca1e11", "b16d06446f1b43a8", "b21e978257903c69", "b33d72e6c20ae7ca",
        "b4c650cf178bac40", "b70d67c40c5029b7", "b76f55a755157663", "b774df7da3aebf6e",
        "b84722ca95a3a6dc", "b8f80175cff1e8ff", "bb1f61420380241a", "bd11dcd3c8294859",
        "bdd550f664400de3", "bfad4fb3e9466b15", "c0946e0bc3bee0e9", "c2c3b2f13da38573",
        "c3dcd5d047e0bd60", "c3dfca061455d36a", "c43cd681bb6bc393", "c4a2c13f302fc488",
        "c5598f9259fcec89", "c5a48183c6585798", "c5ad257da6ebc5e2", "c7b48835fc9f25a7",
        "ca1ff0992cbdc8be", "caaad3336a82c504", "cc7977df16818720", "cc946470a5ea0d35",
        "cd8be988a58ffba2", "d20a0fcc368314c5", "d2e2aad5f475230d", "d2f7a8f92c6137c3",
        "d4d8d43cfaad2f25", "d4e73192d222766a", "d510d5a39e50bcd3", "d5434828ce0008b5",
        "d7412fe813e04282", "d7b5fce3dda962cd", "d991c76fcda99086", "db094ca29d4c1972",
        "dd6b5e53d6c86aab", "dd8abed6d24e467e", "ddc75bd67c2cc870", "ded0d2499a2aa319",
        "dff87742b8f9134a", "e08a9953345c3b7a", "e12fb04eb0aab387", "e2d06d1877a3b82c",
        "e3fe837a1bedb1ae", "e4976cb0f7d2228f", "e4c7236e4c65c809", "e4e51740e0b80be7",
        "e506164fb0647dbc", "e5a59371f0de9b8f", "e62bd4775d3a213b", "e6a4fb302fab1e80",
        "e7aa35b0cc539ef4", "e98290e3c5e2ea37", "e9f8b0c6b72d90df", "ea3d420cde43bc1e",
        "eb0f7136932144e5", "eb9502c836aa6d95", "ec07f6438ce82b0d", "ecf3d56314e438b3",
        "ee082fe4b97611db", "ef5a0da2dd618b18", "f151b476b00c9bd6", "f197e78183788535",
        "f20bd333057e0ce2", "f2c51adfdfacc0eb", "f2deebf10a258323", "f2e3d50122e9b0bf",
        "f4ece2aa68d398c3", "f52ad9368996710f", "f55ef0c6b3f7196a", "f5dc639391ec2de9",
        "f641cc8caa6720ec", "f6f03648f105c2c7", "f75d024ac1d74b0d", "f76f69906b75edfc",
        "f93380d2e809512d", "fa11c88e2d5134f8", "fb262f0d406b1fd8", "fd1a28b2d6ceef8a",
        "fef2cf95ece8b8a2"
    }};
    const std::string_view sh_h = s->hash;
    const bool is_p5r_safe_fp16 =
        mali_p5r_fp16 && s->stage == ShaderStage::Fragment &&
        (std::binary_search(kP5rSafeFp16.begin(), kP5rSafeFp16.end(), sh_h) ||
         (fold_shadow_dref &&
          std::binary_search(kP5rSafeFp16Dref.begin(), kP5rSafeFp16Dref.end(), sh_h)));
    bool is_bloom_postfx = (s->refl.inputs.size() <= 2);
    if ((mali_fp16_all || (mali_fp16_bloom && is_bloom_postfx) || is_p5r_safe_fp16) &&
        s->stage == ShaderStage::Fragment &&
        inject_fp16_relaxed_precision_mali(code, next, false, false, false, /*protect_div=*/true)) {
        code.swap(next);
        static int fp16_logs = 0;
        if (fp16_logs++ < 32)
            log("nvn/vk: shader %s (%s): injected taint-protected FP16 RelaxedPrecision",
                s->hash.c_str(), is_p5r_safe_fp16 ? "p5r-allowlist" : (is_bloom_postfx ? "bloom/postfx" : "general"));
    }
    static const bool maxwell_nan_safe = [] {
        if (const char* e = std::getenv("NX_MAXWELL_NAN_SAFE")) return e[0] != '0';
        return is_mali() || is_xclipse();
    }();
    if (maxwell_nan_safe && s->stage == ShaderStage::Fragment && patch_maxwell_nan_safe(code, next)) {
        code.swap(next);
    }
    if ((is_mali() || is_xclipse()) && s->stage == ShaderStage::Fragment && ufloat_outputs &&
        clamp_ufloat_fragment_outputs(code, ufloat_outputs, next)) {
        code.swap(next);
        static int ufloat_logs = 0;
        if (ufloat_logs++ < 10)
            log("nvn/vk: shader %s: clamped R11G11B10F HDR output(s) %#x with NClamp(0, 64512)",
                s->hash.c_str(), ufloat_outputs);
    }
    return code;
}

uint64_t dynamic_uniform_bindings(const ShaderInfo* s) {
    if (s->masks_known) return s->dynamic_uniforms;
    static std::mutex lock;
    static std::map<const ShaderInfo*, uint64_t> cache;
    std::lock_guard lk(lock);
    auto it = cache.find(s);
    if (it != cache.end()) return it->second;
    std::vector<uint32_t> unused;
    uint64_t mask = 0;
    clamp_uniform_indices(s->spirv, unused, &mask);
    return cache[s] = mask;
}

// Bindings (set 0..1, binding < 64) of storage buffers the shader writes: OpStore or an atomic through a pointer into
// them. Compute results are copied back to guest memory after the submit only for these, and a submit with
// write-backs is waited for before the next replay (NX_ASYNC_GPU): read-only storage counted too (DEBUG.md #32).
uint64_t written_storage_bindings(const ShaderInfo* s) {
    if (s->masks_known) return s->written_storage;
    static std::mutex lock;
    static std::map<const ShaderInfo*, uint64_t> cache;
    std::lock_guard lk(lock);
    if (auto it = cache.find(s); it != cache.end()) return it->second;
    const std::vector<uint32_t>& in = s->spirv;
    std::map<uint32_t, uint32_t> binding, base;  // variable -> binding; pointer -> the variable it points into
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) break;
        const uint32_t* w = &in[i];
        if (op == 71 && len >= 4 && w[2] == 33) binding[w[1]] = w[3];  // OpDecorate Binding
        if (op == 59 && len >= 4) base[w[2]] = w[2];                    // OpVariable
        if ((op == 65 || op == 66 || op == 67) && len >= 4 && base.count(w[3])) base[w[2]] = base[w[3]];
        i += len;
    }
    uint64_t mask = 0;
    auto mark = [&](uint32_t ptr) {
        auto b = base.find(ptr);
        if (b == base.end()) mask = ~0ull;  // a pointer not traced to a variable: assume every binding is written
        else if (binding.count(b->second) && binding[b->second] < 64) mask |= 1ull << binding[b->second];
    };
    for (size_t i = 5; i < in.size();) {
        uint32_t len = in[i] >> 16, op = in[i] & 0xffff;
        if (!len || i + len > in.size()) break;
        const uint32_t* w = &in[i];
        if ((op == 62 || op == 63 || op == 228) && len >= 3) mark(w[1]);  // OpStore, OpCopyMemory, OpAtomicStore
        else if (((op >= 229 && op <= 242) || op == 5614 || op == 5615 || op == 6035) && len >= 4)
            mark(w[3]);  // read-modify-write atomics (float ones too)
        i += len;
    }
    return cache[s] = mask;
}

namespace {

template <typename Fn>
bool visit_fn_id_operands(uint32_t op, uint32_t* w, uint32_t wc, Fn&& fn) {
    switch (op) {
        case 12:  // OpExtInst: res_type, res_id, set, inst_lit, id_args...
            for (uint32_t p = 5; p < wc; p++) fn(w[p], p);
            return true;
        case 55: case 246: case 247: case 248: case 249: case 252: case 253:
            return true;
        case 59:  // OpVariable: res_type, res_id, storage_lit [, init_id]
            if (wc >= 5) fn(w[4], 4);
            return true;
        case 61:  // OpLoad: res_type, res_id, ptr [, mem_ops...]
            if (wc >= 4) fn(w[3], 3);
            return true;
        case 62:  // OpStore: ptr, obj [, mem_ops...]
            if (wc >= 3) {
                fn(w[1], 1);
                fn(w[2], 2);
            }
            return true;
        case 79:  // OpVectorShuffle: res_type, res_id, v1, v2, lit_comps...
            if (wc >= 5) {
                fn(w[3], 3);
                fn(w[4], 4);
            }
            return true;
        case 81:  // OpCompositeExtract: res_type, res_id, composite, lit_indices...
            if (wc >= 4) fn(w[3], 3);
            return true;
        case 87: case 88: case 95:  // OpImageSample{Implicit,Explicit}Lod, OpImageFetch
            if (wc >= 5) {
                fn(w[3], 3);
                fn(w[4], 4);
                for (uint32_t p = 6; p < wc; p++) fn(w[p], p);  // w[5] is ImageOperands bitmask
            }
            return true;
        case 89: case 96: case 97:  // OpImageSampleDrefImplicitLod, OpImageGather, OpImageDrefGather
            if (wc >= 6) {
                fn(w[3], 3);
                fn(w[4], 4);
                fn(w[5], 5);
                for (uint32_t p = 7; p < wc; p++) fn(w[p], p);  // w[6] is ImageOperands bitmask
            }
            return true;
        case 250:  // OpBranchConditional: cond, true_bb, false_bb [, weights...]
            if (wc >= 2) fn(w[1], 1);
            return true;
        case 254:  // OpReturnValue: val
            if (wc >= 2) fn(w[1], 1);
            return true;
        case 245:  // OpPhi: res_type, res_id, val0, bb0, val1, bb1, ...
            for (uint32_t p = 3; p + 1 < wc; p += 2) fn(w[p], p);
            return true;
        case 65: case 80: case 100: case 103:
        case 108: case 109: case 110: case 111: case 112: case 113: case 114: case 115: case 116: case 117: case 118:
        case 124:
        case 126: case 127: case 128: case 129: case 130: case 131: case 132: case 133: case 134: case 135: case 136:
        case 137: case 138: case 139: case 141: case 142: case 148:
        case 154: case 155: case 156: case 157:
        case 164: case 165: case 166: case 167: case 168: case 169: case 170: case 171: case 172: case 173: case 174:
        case 175: case 176: case 177: case 178: case 179: case 180: case 181: case 182: case 183: case 184: case 185:
        case 186: case 187: case 188: case 189: case 190: case 191:
        case 194: case 195: case 196: case 197: case 198: case 199: case 200: case 201: case 202: case 203:
        case 207: case 208: case 209:
            for (uint32_t p = 3; p < wc; p++) fn(w[p], p);
            return true;
        default:
            return false;
    }
}

bool dce_has_res_type_and_id(uint32_t op) {
    switch (op) {
        case 62: case 246: case 247: case 248: case 249: case 250: case 252: case 253: case 254:
            return false;
        default:
            return true;
    }
}

bool is_pure_dce_op(uint32_t op) {
    if (op == 65 || op == 79 || op == 80 || op == 81 || op == 124 || op == 141 || op == 142 || op == 148)
        return true;
    if (op >= 108 && op <= 118) return true;
    if (op >= 126 && op <= 139) return true;
    if (op >= 154 && op <= 157) return true;
    if (op >= 164 && op <= 191) return true;
    if (op >= 194 && op <= 203) return true;
    return false;
}

}  // namespace

// Conservative, self-verifying in-tree SPIR-V cleanup (single-store Function-scope mem2reg + pure SSA DCE +
// dead debug-opcode strip). Preserves all OpName on surviving descriptor variables for reflect_spirv().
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

    std::vector<uint8_t> decorated(bound, 0);
    std::vector<uint32_t> ptr_elem(bound, 0);
    std::vector<uint32_t> res_type(bound, 0);
    std::vector<uint32_t> bb_of(insts.size(), 0);
    std::vector<int32_t> var_index(bound, -1);

    struct VarUse {
        size_t inst_idx;
        uint32_t op;
        uint32_t pos;
        uint32_t wc;
    };
    struct FuncVar {
        uint32_t id;
        size_t inst_idx;
        uint32_t elem_type;
        std::vector<VarUse> uses;
    };
    std::vector<FuncVar> func_vars;

    uint32_t entry_bb = 0;
    uint32_t cur_bb = 0;
    in_fn = false;
    for (size_t idx = 0; idx < insts.size(); idx++) {
        const auto& ins = insts[idx];
        const uint32_t* w = &words[ins.off];
        if (ins.op == 54) {
            in_fn = true;
            entry_bb = 0;
            cur_bb = 0;
            continue;
        }
        if (ins.op == 56) {
            in_fn = false;
            cur_bb = 0;
            continue;
        }
        if (in_fn && ins.op == 248 && ins.wc >= 2) {
            cur_bb = w[1];
            if (entry_bb == 0) entry_bb = cur_bb;
        }
        if (in_fn) bb_of[idx] = cur_bb;

        if ((ins.op == 71 || ins.op == 72 || ins.op == 332) && ins.wc >= 2 && w[1] < bound) {
            decorated[w[1]] = 1;
        } else if (ins.op == 32 && ins.wc >= 4 && w[1] < bound) {
            ptr_elem[w[1]] = w[3];
        } else if ((ins.op == 41 || ins.op == 42 || ins.op == 43 || ins.op == 44 || ins.op == 46 || ins.op == 55 ||
                    ins.op == 59) &&
                   ins.wc >= 3 && w[2] < bound) {
            res_type[w[2]] = w[1];
        } else if (in_fn && dce_has_res_type_and_id(ins.op) && ins.wc >= 3 && w[2] < bound) {
            res_type[w[2]] = w[1];
        }
        if (in_fn && ins.op == 59 && ins.wc == 4 && w[3] == 7 && w[1] < bound && w[2] < bound) {
            var_index[w[2]] = int32_t(func_vars.size());
            func_vars.push_back({w[2], idx, ptr_elem[w[1]], {}});
        }
    }

    // Collect all uses of candidate Function-scope OpVariables.
    for (size_t idx = 0; idx < insts.size(); idx++) {
        if (bb_of[idx] == 0) continue;
        const auto& ins = insts[idx];
        if (ins.op == 59) continue;
        visit_fn_id_operands(ins.op, &words[ins.off], ins.wc, [&](uint32_t& id, uint32_t pos) {
            if (id < bound && var_index[id] >= 0) {
                func_vars[size_t(var_index[id])].uses.push_back({idx, ins.op, pos, ins.wc});
            }
        });
    }

    std::vector<uint8_t> dead_inst(insts.size(), 0);
    std::vector<uint32_t> remap(bound, 0);
    bool any_remap = false;

    for (const FuncVar& fv : func_vars) {
        if (decorated[fv.id] || fv.elem_type == 0) continue;
        std::vector<size_t> stores, loads;
        bool clean = true;
        for (const VarUse& u : fv.uses) {
            if (u.op == 62 && u.pos == 1 && u.wc == 3) {
                stores.push_back(u.inst_idx);
            } else if (u.op == 61 && u.pos == 3 && u.wc == 4) {
                loads.push_back(u.inst_idx);
            } else {
                clean = false;
                break;
            }
        }
        if (!clean) continue;
        if (loads.empty()) {
            dead_inst[fv.inst_idx] = 1;
            for (size_t s_idx : stores) dead_inst[s_idx] = 1;
        } else if (stores.size() == 1) {
            const size_t s_idx = stores[0];
            const uint32_t s_val = words[insts[s_idx].off + 2];
            const uint32_t s_bb = bb_of[s_idx];
            if (s_val >= bound || res_type[s_val] != fv.elem_type) continue;
            bool ok_loads = true;
            for (size_t l_idx : loads) {
                const uint32_t l_type = words[insts[l_idx].off + 1];
                const uint32_t l_id = words[insts[l_idx].off + 2];
                if (l_idx <= s_idx || l_id >= bound || decorated[l_id] || l_type != fv.elem_type ||
                    (s_bb != entry_bb && bb_of[l_idx] != s_bb)) {
                    ok_loads = false;
                    break;
                }
            }
            if (!ok_loads) continue;
            dead_inst[fv.inst_idx] = 1;
            dead_inst[s_idx] = 1;
            for (size_t l_idx : loads) {
                const uint32_t l_id = words[insts[l_idx].off + 2];
                remap[l_id] = s_val;
                dead_inst[l_idx] = 1;
                any_remap = true;
            }
        }
    }

    // Transitively resolve chained promotions with cycle detection.
    if (any_remap) {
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
    }

    std::vector<uint32_t> work = words;
    if (any_remap) {
        for (size_t idx = 0; idx < insts.size(); idx++) {
            if (bb_of[idx] == 0 || dead_inst[idx]) continue;
            const auto& ins = insts[idx];
            visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t) {
                if (id < bound && remap[id] != 0) id = remap[id];
            });
        }
    }

    // Iterative pure-SSA dead code elimination (up to 4 passes).
    std::vector<uint32_t> use_cnt(bound, 0);
    for (int pass = 0; pass < 4; pass++) {
        std::fill(use_cnt.begin(), use_cnt.end(), 0u);
        for (size_t idx = 0; idx < insts.size(); idx++) {
            if (bb_of[idx] == 0 || dead_inst[idx]) continue;
            const auto& ins = insts[idx];
            visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t) {
                if (id < bound) use_cnt[id]++;
            });
        }
        bool removed_any = false;
        for (size_t idx = 0; idx < insts.size(); idx++) {
            if (bb_of[idx] == 0 || dead_inst[idx]) continue;
            const auto& ins = insts[idx];
            if (is_pure_dce_op(ins.op) && ins.wc >= 3) {
                const uint32_t rid = work[ins.off + 2];
                if (rid < bound && use_cnt[rid] == 0 && !decorated[rid]) {
                    dead_inst[idx] = 1;
                    removed_any = true;
                }
            }
        }
        if (!removed_any) break;
    }

    // Collect dead result IDs and self-verify no surviving in-function instruction references any dead ID.
    std::vector<uint8_t> dead_id(bound, 0);
    for (size_t idx = 0; idx < insts.size(); idx++) {
        if (!dead_inst[idx]) continue;
        const auto& ins = insts[idx];
        if (ins.op != 62 && ins.wc >= 3) {
            const uint32_t rid = work[ins.off + 2];
            if (rid < bound) dead_id[rid] = 1;
        }
    }
    bool valid = true;
    for (size_t idx = 0; idx < insts.size() && valid; idx++) {
        if (bb_of[idx] == 0 || dead_inst[idx]) continue;
        const auto& ins = insts[idx];
        visit_fn_id_operands(ins.op, &work[ins.off], ins.wc, [&](uint32_t& id, uint32_t) {
            if (id >= bound || dead_id[id]) valid = false;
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
        if (ins.op == 1 || ins.op == 2 || ins.op == 3 || ins.op == 4 || ins.op == 8 || ins.op == 317) continue;
        if ((ins.op == 5 || ins.op == 6) && ins.wc >= 2 && w[1] < bound && dead_id[w[1]]) continue;
        out.insert(out.end(), w, w + ins.wc);
    }
    if (out.size() >= words.size() || out.size() < 5) return false;
    words.swap(out);
    return true;
}

}  // namespace nx::nvn
