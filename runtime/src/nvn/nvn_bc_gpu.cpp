// GPU Compute BC7 (0x4d/0x4e), BC6H (0x4f/0x50), and BC1/BC1a/BC3 -> native ASTC 4x4 decoder/transcoder:
// Stages raw compressed blocks (8 B/block for BC1/BC1a, 16 B/block for BC3/BC7/BC6H), decodes or transcodes
// them on Mali/Vulkan compute into a reusable 16 MB device-local scratch buffer, and copies into the
// optimal-tiling VkImage via vkCmdCopyBufferToImage.
// This preserves Mali AFBC (no VK_IMAGE_USAGE_STORAGE_BIT on the destination image), keeps 4x native ASTC 4x4
// compression for BC1/BC1a/BC3, supports UNORM/SRGB/RGBA16F and all image types (2D, array, cube, 3D, mips,
// sub-regions), and removes BC transcode CPU spikes from the replay thread.
// Overrides: NX_GPU_BC7=0 (BC7/BC6H CPU fallback), NX_GPU_BC_ASTC=0 (BC1/BC1a/BC3->ASTC CPU fallback).
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "nvn_draw_state.h"
#include "nvn_pipeline.h"
#include "nvn_vk.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {

#include "nvn_bc_gpu_spirv.inc"

constexpr uint64_t kScratchBytes = 16ull << 20;  // 16 MB reusable device-local decode scratch

struct BcGpuPush {
    uint32_t src_base_block;
    uint32_t dst_base_px;
    uint32_t width;
    uint32_t height;
    uint32_t bw;
    uint32_t bh;
    uint32_t total_blocks;
    uint32_t flags;  // BC6H: bit 0=is_signed; ASTC: 0=BC1, 1=BC1a, 2=BC3
};

VkDescriptorSetLayout g_set_layout = VK_NULL_HANDLE;
VkPipelineLayout g_pipe_layout = VK_NULL_HANDLE;
VkPipeline g_bc7_pipe = VK_NULL_HANDLE;
VkPipeline g_bc6_pipe = VK_NULL_HANDLE;
VkPipeline g_astc_pipe = VK_NULL_HANDLE;
VkPipeline g_bc7_astc_pipe = VK_NULL_HANDLE;
VkBuffer g_scratch_buf = VK_NULL_HANDLE;
VkDeviceMemory g_scratch_mem = VK_NULL_HANDLE;
uint64_t g_min_ssbo_align = 256;
bool g_init_tried = false;
bool g_init_ok = false;
bool g_scratch_ever_copied = false;
uint64_t g_scratch_cursor = 0;
uint64_t g_scratch_submit = UINT64_MAX;
VkCommandBuffer g_scratch_cb = VK_NULL_HANDLE;

std::atomic<uint64_t> g_gpu_bc7_count{0};
std::atomic<uint64_t> g_gpu_bc7_raw_bytes{0};
std::atomic<uint64_t> g_gpu_astc_count{0};
std::atomic<uint64_t> g_gpu_astc_raw_bytes{0};
std::atomic<uint64_t> g_gpu_bc7_astc_count{0};
std::atomic<uint64_t> g_gpu_bc7_astc_raw_bytes{0};

bool bc_gpu_bc7_enabled() {
    static const bool on = [] {
        if (const char* e = std::getenv("NX_GPU_BC7")) return e[0] != '0';
        return true;
    }();
    return on;
}

bool bc_gpu_astc_enabled() {
    static const bool on = [] {
        if (const char* e = std::getenv("NX_GPU_BC_ASTC")) return e[0] != '0';
        return true;
    }();
    return on;
}

bool ensure_init() {
    if (g_init_ok) return true;
    if (g_init_tried) return false;
    g_init_tried = true;

    VkDevice d = vk_device();
    if (!d || !vk_physical()) return false;

    VkPhysicalDeviceProperties props{};
    p_vkGetPhysicalDeviceProperties(vk_physical(), &props);
    g_min_ssbo_align = std::max<uint64_t>(16ull, props.limits.minStorageBufferOffsetAlignment);

    // Reusable 16 MB device-local scratch buffer.
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = kScratchBytes;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (p_vkCreateBuffer(d, &bi, nullptr, &g_scratch_buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(d, g_scratch_buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (p_vkAllocateMemory(d, &ai, nullptr, &g_scratch_mem) != VK_SUCCESS) return false;
    if (p_vkBindBufferMemory(d, g_scratch_buf, g_scratch_mem, 0) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding bindings[2]{};
    for (uint32_t k = 0; k < 2; k++) {
        bindings[k].binding = k;
        bindings[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[k].descriptorCount = 1;
        bindings[k].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = 2;
    dli.pBindings = bindings;
    if (p_vkCreateDescriptorSetLayout(d, &dli, nullptr, &g_set_layout) != VK_SUCCESS) return false;
    register_descriptor_layout_counts(g_set_layout, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2);

    VkPushConstantRange pc{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(BcGpuPush)};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &g_set_layout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pc;
    if (p_vkCreatePipelineLayout(d, &pli, nullptr, &g_pipe_layout) != VK_SUCCESS) return false;

    auto make_pipe = [&](const uint32_t* code, size_t bytes, VkPipeline& out) -> bool {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize = bytes;
        mi.pCode = code;
        VkShaderModule mod = VK_NULL_HANDLE;
        if (p_vkCreateShaderModule(d, &mi, nullptr, &mod) != VK_SUCCESS) return false;
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = mod;
        ci.stage.pName = "main";
        ci.layout = g_pipe_layout;
        VkResult r = p_vkCreateComputePipelines(d, pipeline_cache(), 1, &ci, nullptr, &out);
        p_vkDestroyShaderModule(d, mod, nullptr);
        return r == VK_SUCCESS && out != VK_NULL_HANDLE;
    };

    if (!make_pipe(kBc7DecodeSpirv, sizeof(kBc7DecodeSpirv), g_bc7_pipe)) return false;
    if (!make_pipe(kBc6hDecodeSpirv, sizeof(kBc6hDecodeSpirv), g_bc6_pipe)) return false;
    if (!make_pipe(kBcAstcTranscodeSpirv, sizeof(kBcAstcTranscodeSpirv), g_astc_pipe)) return false;
    if (!make_pipe(kBc7AstcTranscodeSpirv, sizeof(kBc7AstcTranscodeSpirv), g_bc7_astc_pipe)) return false;

    g_init_ok = true;
    log("nvn/vk: GPU compute BC decoder active (%llu MB scratch: BC7/BC1/BC1a/BC3 -> native ASTC 4x4 + BC6H)",
        (unsigned long long)(kScratchBytes >> 20));
    return true;
}

void scratch_barrier(VkCommandBuffer cb, VkPipelineStageFlags src_stage, VkAccessFlags src_acc,
                     VkPipelineStageFlags dst_stage, VkAccessFlags dst_acc,
                     uint64_t offset = 0, uint64_t size = VK_WHOLE_SIZE) {
    VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    b.srcAccessMask = src_acc;
    b.dstAccessMask = dst_acc;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.buffer = g_scratch_buf;
    b.offset = offset;
    b.size = size;
    p_vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, nullptr, 1, &b, 0, nullptr);
}

}  // namespace

uint32_t bc_gpu_src_block_bytes(uint32_t nvn_format) {
    switch (nvn_format) {
        case 0x41: case 0x45: case 0x42: case 0x46: return 8u;
        case 0x44: case 0x48: case 0x4d: case 0x4e: case 0x4f: case 0x50: return 16u;
        default: return 0u;
    }
}

bool bc_gpu_can_decode(uint32_t nvn_format) {
    if (!bc_host_decode(nvn_format)) return false;
    if (bc_astc_transcode(nvn_format)) {
        if (nvn_format == 0x4d || nvn_format == 0x4e) return bc_gpu_bc7_enabled() && bc_gpu_astc_enabled();
        return bc_gpu_astc_enabled() &&
               (nvn_format == 0x41 || nvn_format == 0x45 || nvn_format == 0x42 || nvn_format == 0x46 ||
                nvn_format == 0x44 || nvn_format == 0x48);
    }
    return bc_gpu_bc7_enabled() &&
           (nvn_format == 0x4d || nvn_format == 0x4e || nvn_format == 0x4f || nvn_format == 0x50);
}

bool bc_gpu_blocks_all_opaque(uint32_t nvn_format, const uint8_t* blocks, uint64_t block_count) {
    if (nvn_format == 0x41 || nvn_format == 0x45) return true;  // BC1 RGB is always opaque
    if (nvn_format == 0x42 || nvn_format == 0x46) {             // BC1a: check 3-color mode + index 3
        for (uint64_t i = 0; i < block_count; i++) {
            const uint8_t* b = blocks + i * 8ull;
            const uint16_t c0 = uint16_t(b[0] | (b[1] << 8));
            const uint16_t c1 = uint16_t(b[2] | (b[3] << 8));
            if (c0 <= c1) {
                const uint32_t cbits = uint32_t(b[4] | (b[5] << 8) | (b[6] << 16) | (uint32_t(b[7]) << 24));
                if ((cbits & (cbits >> 1) & 0x55555555u) != 0u) return false;
            }
        }
        return true;
    }
    if (nvn_format == 0x44 || nvn_format == 0x48) {  // BC3: opaque when every alpha block is constant 255
        for (uint64_t i = 0; i < block_count; i++) {
            const uint8_t* b = blocks + i * 16ull;
            if (b[0] != 255u || b[1] != 255u) return false;
            if (b[2] != 0u || b[3] != 0u || b[4] != 0u || b[5] != 0u || b[6] != 0u || b[7] != 0u) {
                uint64_t bits = 0;
                for (int k = 0; k < 6; k++) bits |= uint64_t(b[2 + k]) << (8 * k);
                for (int p = 0; p < 16; p++) {
                    if (((bits >> (3 * p)) & 7u) == 6u) return false;
                }
            }
        }
        return true;
    }
    if (nvn_format == 0x4d || nvn_format == 0x4e) {  // BC7 modes 0..3 have alpha_bits == 0 (alpha == 255)
        for (uint64_t i = 0; i < block_count; i++) {
            if ((blocks[i * 16ull] & 0x0Fu) == 0u) return false;
        }
        return true;
    }
    return false;  // BC6H conservatively non-opaque
}

bool bc_gpu_decode_levels(VkCommandBuffer cb, uint32_t nvn_format, GpuImage& img, const Upload& src,
                          uint64_t total_raw_bytes, const BcGpuLevel* levels, uint32_t level_count) {
    if (!cb || !level_count || !total_raw_bytes || !src.buffer || (src.offset & 15ull) != 0) return false;
    if (!bc_gpu_can_decode(nvn_format) || !ensure_init()) return false;

    const bool is_astc = bc_astc_transcode(nvn_format);
    const bool is_bc7 = (nvn_format == 0x4d || nvn_format == 0x4e);
    const bool is_bc6 = (nvn_format == 0x4f || nvn_format == 0x50);
    const uint32_t src_bpb = bc_gpu_src_block_bytes(nvn_format);
    if (!src_bpb) return false;

    uint32_t flags = 0;
    VkPipeline pipe = g_bc7_pipe;
    if (is_astc) {
        if (is_bc7) {
            pipe = g_bc7_astc_pipe;
            flags = 0u;
        } else {
            pipe = g_astc_pipe;
            if (nvn_format == 0x42 || nvn_format == 0x46) flags = 1u;
            else if (nvn_format == 0x44 || nvn_format == 0x48) flags = 2u;
            else flags = 0u;
        }
    } else if (is_bc6) {
        pipe = g_bc6_pipe;
        flags = (nvn_format == 0x4f) ? 1u : 0u;
    }
    const uint32_t texel_bytes = is_bc6 ? 8u : 4u;

    const uint64_t align_mask = g_min_ssbo_align - 1ull;
    const uint64_t bind_off = src.offset & ~align_mask;
    const uint64_t rel_off = src.offset - bind_off;
    if ((rel_off % src_bpb) != 0) return false;
    const uint32_t base_block_in_bind = uint32_t(rel_off / src_bpb);
    const uint64_t bind_range = rel_off + total_raw_bytes;

    VkDescriptorSet set = ssbo_descriptor_set(g_set_layout);
    if (!set) return false;

    VkDescriptorBufferInfo bufs[2] = {
        {src.buffer, bind_off, bind_range},
        {g_scratch_buf, 0, kScratchBytes},
    };
    VkWriteDescriptorSet writes[2]{};
    for (uint32_t k = 0; k < 2; k++) {
        writes[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[k].dstSet = set;
        writes[k].dstBinding = k;
        writes[k].descriptorCount = 1;
        writes[k].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[k].pBufferInfo = &bufs[k];
    }
    p_vkUpdateDescriptorSets(vk_device(), 2, writes, 0, nullptr);

    transition(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_pipe_layout, 0, 1, &set, 0, nullptr);

    std::vector<VkBufferImageCopy> copies;
    copies.reserve(level_count + 8);

    // Persistent ring cursor inside the 16 MB scratch buffer across textures in the same command buffer:
    // consecutive textures write disjoint ranges without inter-texture TRANSFER->COMPUTE pipeline stalls.
    const uint64_t cur_submit = submit_start_ns();
    if (g_scratch_submit != cur_submit || g_scratch_cb != cb) {
        g_scratch_submit = cur_submit;
        g_scratch_cb = cb;
        g_scratch_cursor = 0;
        if (g_scratch_ever_copied) {
            scratch_barrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, 0, VK_WHOLE_SIZE);
            g_scratch_ever_copied = false;
        }
    }
    uint64_t batch_start = g_scratch_cursor;

    auto flush_batch = [&]() {
        if (copies.empty()) return;
        const uint64_t batch_len =
            g_scratch_cursor > batch_start ? (g_scratch_cursor - batch_start) : uint64_t(VK_WHOLE_SIZE);
        scratch_barrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, batch_start, batch_len);
        p_vkCmdCopyBufferToImage(cb, g_scratch_buf, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 uint32_t(copies.size()), copies.data());
        g_scratch_ever_copied = true;
        copies.clear();
        batch_start = g_scratch_cursor;
    };

    auto ensure_room = [&](uint64_t need_bytes) {
        if (g_scratch_cursor + need_bytes <= kScratchBytes) return;
        flush_batch();
        if (g_scratch_ever_copied) {
            scratch_barrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, 0, VK_WHOLE_SIZE);
            g_scratch_ever_copied = false;
        }
        g_scratch_cursor = 0;
        batch_start = 0;
    };

    const VkImageAspectFlags copy_aspect =
        img.aspect == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT)
            ? VkImageAspectFlags(VK_IMAGE_ASPECT_DEPTH_BIT)
            : img.aspect;

    // Fast path for ASTC 4x4 transcoding: both BC1/BC1a/BC3 -> ASTC and BC7 -> ASTC map 4x4 blocks 1-to-1
    // linearly without consulting width/height/bw/bh. When all mip levels are contiguous in src and fit in
    // the 16 MB scratch buffer, coalesce all levels (typically 9-11 mips) into ONE compute dispatch!
    bool coalesced_astc = false;
    if (is_astc && level_count > 1) {
        uint64_t all_blocks = 0;
        bool contiguous = true;
        for (uint32_t i = 0; i < level_count; i++) {
            const BcGpuLevel& L = levels[i];
            if (!L.width || !L.height || !L.slices) {
                contiguous = false;
                break;
            }
            const uint32_t bw = (L.width + 3u) / 4u;
            const uint32_t bh = (L.height + 3u) / 4u;
            if (uint64_t(L.src_block_offset) != all_blocks) {
                contiguous = false;
                break;
            }
            all_blocks += uint64_t(bw) * bh * L.slices;
        }
        const uint64_t all_bytes = all_blocks * 16ull;
        if (contiguous && all_blocks > 0 && all_blocks <= UINT32_MAX && all_bytes <= kScratchBytes) {
            ensure_room(all_bytes);
            const uint64_t base_cursor = g_scratch_cursor;
            BcGpuPush pc{base_block_in_bind,
                         uint32_t(base_cursor >> 4),
                         0u,
                         0u,
                         0u,
                         0u,
                         uint32_t(all_blocks),
                         flags};
            p_vkCmdPushConstants(cb, g_pipe_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            p_vkCmdDispatch(cb, (uint32_t(all_blocks) + 63u) / 64u, 1, 1);
            for (uint32_t i = 0; i < level_count; i++) {
                const BcGpuLevel& L = levels[i];
                const uint32_t bw = (L.width + 3u) / 4u;
                const uint32_t bh = (L.height + 3u) / 4u;
                const uint32_t dst_w = L.copy_width ? L.copy_width : L.width;
                const uint32_t dst_h = L.copy_height ? L.copy_height : L.height;
                VkBufferImageCopy r{};
                r.bufferOffset = base_cursor + uint64_t(L.src_block_offset) * 16ull;
                r.bufferRowLength = (dst_w < L.width) ? (bw * 4u) : 0u;
                r.bufferImageHeight = (dst_h < L.height) ? (bh * 4u) : 0u;
                r.imageSubresource = {copy_aspect, L.mip_level, L.is_3d ? 0u : L.base_layer,
                                      L.is_3d ? 1u : L.slices};
                r.imageOffset = {int32_t(L.dst_x), int32_t(L.dst_y), L.is_3d ? int32_t(L.dst_z) : 0};
                r.imageExtent = {dst_w, dst_h, L.is_3d ? L.slices : 1u};
                copies.push_back(r);
            }
            g_scratch_cursor = (base_cursor + all_bytes + 15ull) & ~15ull;
            coalesced_astc = true;
        }
    }

    for (uint32_t i = 0; !coalesced_astc && i < level_count; i++) {
        const BcGpuLevel& L = levels[i];
        if (!L.width || !L.height || !L.slices) continue;
        const uint32_t bw = (L.width + 3u) / 4u;
        const uint32_t bh = (L.height + 3u) / 4u;
        const uint32_t dst_w = L.copy_width ? L.copy_width : L.width;
        const uint32_t dst_h = L.copy_height ? L.copy_height : L.height;
        const uint64_t whole_bytes = is_astc ? (uint64_t(bw) * bh * L.slices * 16ull)
                                             : (uint64_t(L.width) * L.height * L.slices * texel_bytes);

        if (whole_bytes <= kScratchBytes) {
            ensure_room(whole_bytes);
            const uint32_t total_blocks = bw * bh * L.slices;
            BcGpuPush pc{base_block_in_bind + L.src_block_offset,
                         uint32_t(is_astc ? (g_scratch_cursor >> 4) : (g_scratch_cursor / texel_bytes)),
                         L.width,
                         L.height,
                         bw,
                         bh,
                         total_blocks,
                         flags};
            p_vkCmdPushConstants(cb, g_pipe_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            p_vkCmdDispatch(cb, (total_blocks + 63u) / 64u, 1, 1);

            VkBufferImageCopy r{};
            r.bufferOffset = g_scratch_cursor;
            if (is_astc) {
                r.bufferRowLength = (dst_w < L.width) ? (bw * 4u) : 0u;
                r.bufferImageHeight = (dst_h < L.height) ? (bh * 4u) : 0u;
            } else {
                r.bufferRowLength = L.width;
                r.bufferImageHeight = L.height;
            }
            r.imageSubresource = {copy_aspect, L.mip_level, L.is_3d ? 0u : L.base_layer,
                                  L.is_3d ? 1u : L.slices};
            r.imageOffset = {int32_t(L.dst_x), int32_t(L.dst_y), L.is_3d ? int32_t(L.dst_z) : 0};
            r.imageExtent = {dst_w, dst_h, L.is_3d ? L.slices : 1u};
            copies.push_back(r);
            g_scratch_cursor = (g_scratch_cursor + whole_bytes + 15ull) & ~15ull;
        } else {
            // Strip-slice large levels across the 16 MB scratch buffer.
            const uint64_t strip_row_bytes =
                is_astc ? (uint64_t(bw) * 16ull) : (uint64_t(L.width) * 4ull * texel_bytes);
            const uint32_t max_strip_bh = std::max<uint32_t>(1u, uint32_t(kScratchBytes / strip_row_bytes));
            for (uint32_t s = 0; s < L.slices; s++) {
                for (uint32_t by0 = 0; by0 < bh; by0 += max_strip_bh) {
                    const uint32_t strip_bh = std::min(max_strip_bh, bh - by0);
                    const uint32_t y_off = by0 * 4u;
                    const uint32_t strip_h = std::min(L.height - y_off, strip_bh * 4u);
                    if (y_off >= dst_h) break;
                    const uint32_t copy_h = std::min(strip_h, dst_h - y_off);
                    const uint64_t strip_bytes =
                        is_astc ? (uint64_t(bw) * strip_bh * 16ull) : (uint64_t(L.width) * strip_h * texel_bytes);
                    ensure_room(strip_bytes);
                    const uint32_t total_blocks = bw * strip_bh;
                    BcGpuPush pc{base_block_in_bind + L.src_block_offset + (s * bh + by0) * bw,
                                 uint32_t(is_astc ? (g_scratch_cursor >> 4) : (g_scratch_cursor / texel_bytes)),
                                 L.width,
                                 strip_h,
                                 bw,
                                 strip_bh,
                                 total_blocks,
                                 flags};
                    p_vkCmdPushConstants(cb, g_pipe_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                    p_vkCmdDispatch(cb, (total_blocks + 63u) / 64u, 1, 1);

                    VkBufferImageCopy r{};
                    r.bufferOffset = g_scratch_cursor;
                    if (is_astc) {
                        r.bufferRowLength = (dst_w < L.width) ? (bw * 4u) : 0u;
                        r.bufferImageHeight = (copy_h < strip_h) ? (strip_bh * 4u) : 0u;
                    } else {
                        r.bufferRowLength = L.width;
                        r.bufferImageHeight = strip_h;
                    }
                    r.imageSubresource = {copy_aspect, L.mip_level, L.is_3d ? 0u : (L.base_layer + s), 1u};
                    r.imageOffset = {int32_t(L.dst_x), int32_t(L.dst_y + y_off),
                                     L.is_3d ? int32_t(L.dst_z + s) : 0};
                    r.imageExtent = {dst_w, copy_h, 1u};
                    copies.push_back(r);
                    g_scratch_cursor = (g_scratch_cursor + strip_bytes + 15ull) & ~15ull;
                }
            }
        }
    }

    flush_batch();
    draw_invalidate_compute_state();

    if (is_astc && is_bc7) {
        const uint64_t n = g_gpu_bc7_astc_count.fetch_add(1, std::memory_order_relaxed) + 1;
        const uint64_t raw = g_gpu_bc7_astc_raw_bytes.fetch_add(total_raw_bytes, std::memory_order_relaxed) + total_raw_bytes;
        if (n == 1 || n == 16 || n == 64 || (n % 128 == 0)) {
            log("nvn/vk: GPU BC7 -> ASTC 4x4 transcoded %llu textures (%.1f MB ASTC vs %.1f MB RGBA8 = -%.1f MB VRAM)",
                (unsigned long long)n, double(raw) / 1e6, double(raw * 4ull) / 1e6, double(raw * 3ull) / 1e6);
        }
    } else if (is_astc) {
        const uint64_t n = g_gpu_astc_count.fetch_add(1, std::memory_order_relaxed) + 1;
        const uint64_t raw = g_gpu_astc_raw_bytes.fetch_add(total_raw_bytes, std::memory_order_relaxed) + total_raw_bytes;
        if (n == 1 || n == 32 || n == 128 || (n % 256 == 0)) {
            log("nvn/vk: GPU BC1/BC3 -> ASTC 4x4 transcoded %llu textures (%.1f MB raw blocks off CPU)",
                (unsigned long long)n, double(raw) / 1e6);
        }
    } else {
        const uint64_t n = g_gpu_bc7_count.fetch_add(1, std::memory_order_relaxed) + 1;
        const uint64_t raw = g_gpu_bc7_raw_bytes.fetch_add(total_raw_bytes, std::memory_order_relaxed) + total_raw_bytes;
        if (n == 1 || n == 16 || n == 64 || (n % 128 == 0)) {
            log("nvn/vk: GPU BC7/BC6H decoded %llu textures (%.1f MB raw blocks -> %.1f MB decoded off CPU)",
                (unsigned long long)n, double(raw) / 1e6, double(raw * 4ull) / 1e6);
        }
    }
    return true;
}

}  // namespace nx::nvn
