// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <span>
#include <tuple>

#include "common/logging/log.h"
#include "video_core/host_shaders/post_fx_bloom_frag_spv.h"
#include "video_core/host_shaders/post_fx_blur_frag_spv.h"
#include "video_core/host_shaders/post_fx_cartoon_frag_spv.h"
#include "video_core/host_shaders/post_fx_cel_frag_spv.h"
#include "video_core/host_shaders/post_fx_chroma_frag_spv.h"
#include "video_core/host_shaders/post_fx_crt_frag_spv.h"
#include "video_core/host_shaders/post_fx_deband_frag_spv.h"
#include "video_core/host_shaders/post_fx_denoise_frag_spv.h"
#include "video_core/host_shaders/post_fx_filmic_frag_spv.h"
#include "video_core/host_shaders/post_fx_grade_frag_spv.h"
#include "video_core/host_shaders/post_fx_grain_frag_spv.h"
#include "video_core/host_shaders/post_fx_lens_frag_spv.h"
#include "video_core/host_shaders/post_fx_levels_frag_spv.h"
#include "video_core/host_shaders/post_fx_mono_frag_spv.h"
#include "video_core/host_shaders/post_fx_pixelate_frag_spv.h"
#include "video_core/host_shaders/post_fx_scanlines_frag_spv.h"
#include "video_core/host_shaders/post_fx_sharpen_frag_spv.h"
#include "video_core/host_shaders/post_fx_split_frag_spv.h"
#include "video_core/host_shaders/post_fx_vignette_frag_spv.h"
#include "video_core/host_shaders/post_fx_vert_spv.h"
#include "video_core/post_effects_chain.h"
#include "video_core/renderer_vulkan/present/fg_common.h"
#include "video_core/renderer_vulkan/present/post_effects.h"
#include "video_core/renderer_vulkan/present/util.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

namespace {

// Render targets keep their framebuffer compression in this format, and it can always be drawn,
// filtered and blitted. It holds the frame's values as they are, already encoded for the display.
constexpr VkFormat TARGET_FORMAT = VK_FORMAT_R8G8B8A8_UNORM;

struct EffectInfo {
    std::string_view id;
    std::span<const u32> code;
    std::array<f32, 8> defaults;
};

// The ids and the order of the parameters are shared with the app (PostEffects.kt).
const std::array EFFECTS{
    EffectInfo{"sharpen", POST_FX_SHARPEN_FRAG_SPV, {0.5f}},
    EffectInfo{"bloom", POST_FX_BLOOM_FRAG_SPV, {0.6f, 1.5f, 0.4f}},
    EffectInfo{"blur", POST_FX_BLUR_FRAG_SPV, {2.0f, 1.0f, 0.0f, 0.4f}},
    EffectInfo{"crt", POST_FX_CRT_FRAG_SPV, {0.5f, 0.3f, 0.08f, 480.0f, 1.0f, 0.0f}},
    EffectInfo{"scanlines", POST_FX_SCANLINES_FRAG_SPV, {0.35f, 540.0f, 0.5f}},
    EffectInfo{"vignette", POST_FX_VIGNETTE_FRAG_SPV, {0.5f, 0.8f, 0.45f}},
    EffectInfo{"chroma", POST_FX_CHROMA_FRAG_SPV, {1.5f, 1.5f}},
    EffectInfo{"grain", POST_FX_GRAIN_FRAG_SPV, {0.04f, 1.5f, 0.0f}},
    EffectInfo{"grade", POST_FX_GRADE_FRAG_SPV, {0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f}},
    EffectInfo{"filmic", POST_FX_FILMIC_FRAG_SPV, {0.0f, 0.4f, 0.5f, 1.0f}},
    EffectInfo{"levels", POST_FX_LEVELS_FRAG_SPV, {0.0f, 1.0f, 1.0f, 0.0f, 1.0f}},
    EffectInfo{"split", POST_FX_SPLIT_FRAG_SPV, {210.0f, 0.2f, 40.0f, 0.2f, 0.0f}},
    EffectInfo{"deband", POST_FX_DEBAND_FRAG_SPV, {0.012f, 12.0f, 0.5f}},
    EffectInfo{"denoise", POST_FX_DENOISE_FRAG_SPV, {0.25f, 1.0f}},
    EffectInfo{"cartoon", POST_FX_CARTOON_FRAG_SPV, {1.0f, 0.2f, 6.0f, 1.15f}},
    EffectInfo{"cel", POST_FX_CEL_FRAG_SPV, {4.0f, 0.2f, 0.8f, 0.25f, 1.2f}},
    EffectInfo{"lens", POST_FX_LENS_FRAG_SPV, {0.15f, 1.0f}},
    EffectInfo{"pixelate", POST_FX_PIXELATE_FRAG_SPV, {4.0f}},
    EffectInfo{"mono", POST_FX_MONO_FRAG_SPV, {1.0f, 0.0f}},
};

struct PushConstants {
    std::array<f32, 4> size;
    std::array<f32, 4> time;
    std::array<f32, 8> params;
};
static_assert(sizeof(PushConstants) == 64);

constexpr VkImageSubresourceLayers COLOR_LAYERS{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
    .mipLevel = 0,
    .baseArrayLayer = 0,
    .layerCount = 1,
};

VkImageMemoryBarrier MakeBarrier(VkImage image, VkAccessFlags src, VkAccessFlags dst,
                                 VkImageLayout old_layout) {
    return VkImageMemoryBarrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = src,
        .dstAccessMask = dst,
        .oldLayout = old_layout,
        .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange{
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };
}

/// Copies the [extent] at [src_offset] of [src] to [dst_offset] of [dst], both in GENERAL. A blit,
/// as the formats can differ.
void Copy(vk::CommandBuffer cmdbuf, VkImage src, VkOffset2D src_offset, VkImage dst,
          VkOffset2D dst_offset, VkExtent2D extent) {
    const s32 width = static_cast<s32>(extent.width);
    const s32 height = static_cast<s32>(extent.height);
    const VkImageBlit region{
        .srcSubresource = COLOR_LAYERS,
        .srcOffsets = {VkOffset3D{src_offset.x, src_offset.y, 0},
                       VkOffset3D{src_offset.x + width, src_offset.y + height, 1}},
        .dstSubresource = COLOR_LAYERS,
        .dstOffsets = {VkOffset3D{dst_offset.x, dst_offset.y, 0},
                       VkOffset3D{dst_offset.x + width, dst_offset.y + height, 1}},
    };
    cmdbuf.BlitImage(src, VK_IMAGE_LAYOUT_GENERAL, dst, VK_IMAGE_LAYOUT_GENERAL, region,
                     VK_FILTER_NEAREST);
}

} // Anonymous namespace

PostEffects::PostEffects(const Device& device_, MemoryAllocator& memory_allocator_,
                         Scheduler& scheduler_)
    : device{device_}, memory_allocator{memory_allocator_}, scheduler{scheduler_} {}

PostEffects::~PostEffects() = default;

// `id:p0,p1,...` entries separated by `;`, in order. A `!` before the id keeps the entry but skips
// it. Unknown ids are ignored and missing parameters take their defaults.
void PostEffects::ParseChain(std::string_view chain) {
    effects.clear();
    while (!chain.empty() && effects.size() < MAX_EFFECTS) {
        const size_t end = chain.find(';');
        const std::string_view entry = chain.substr(0, end);
        chain.remove_prefix(end == std::string_view::npos ? chain.size() : end + 1);
        const size_t colon = entry.find(':');
        const auto info = std::ranges::find(EFFECTS, entry.substr(0, colon), &EffectInfo::id);
        if (info == EFFECTS.end()) {
            continue;
        }
        Effect effect{static_cast<size_t>(info - EFFECTS.begin()), info->defaults};
        if (colon != std::string_view::npos) {
            const std::string values{entry.substr(colon + 1)};
            const char* cursor = values.c_str();
            for (f32& param : effect.params) {
                char* value_end = nullptr;
                const f32 value = std::strtof(cursor, &value_end);
                if (value_end == cursor) {
                    break;
                }
                if (std::isfinite(value)) {
                    param = value;
                }
                if (*value_end != ',') {
                    break;
                }
                cursor = value_end + 1;
            }
        }
        effects.push_back(effect);
    }
}

void PostEffects::CreateBase() {
    sampler = CreateFgSampler(device, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    render_pass = CreateWrappedRenderPass(device, TARGET_FORMAT, VK_IMAGE_LAYOUT_UNDEFINED);
    set_layout =
        CreateWrappedDescriptorSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER});
    descriptor_pool = CreateWrappedDescriptorPool(device, targets.size(), targets.size());
    const std::array layouts{*set_layout, *set_layout};
    descriptor_sets = CreateWrappedDescriptorSets(descriptor_pool, layouts);
    const VkPushConstantRange range{
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(PushConstants),
    };
    pipeline_layout = device.GetLogical().CreatePipelineLayout(VkPipelineLayoutCreateInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .setLayoutCount = 1,
        .pSetLayouts = set_layout.address(),
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range,
    });
    vertex_shader = CreateWrappedShaderModule(device, POST_FX_VERT_SPV);
    pipelines.resize(EFFECTS.size());
}

void PostEffects::Release() {
    if (!targets[0].image) {
        return;
    }
    // Frames in flight may still use them.
    scheduler.Finish();
    device.GetLogical().WaitIdle();
    targets = {};
    extent = {};
}

void PostEffects::Rebuild() {
    std::vector<VkDescriptorImageInfo> image_infos;
    std::vector<VkWriteDescriptorSet> updates;
    image_infos.reserve(targets.size());
    for (size_t i = 0; i < targets.size(); ++i) {
        Target& target = targets[i];
        target.image = memory_allocator.CreateImage(VkImageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = TARGET_FORMAT,
            .extent = {.width = extent.width, .height = extent.height, .depth = 1},
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        });
        target.view = CreateWrappedImageView(device, target.image, TARGET_FORMAT);
        target.framebuffer = CreateWrappedFramebuffer(device, render_pass, target.view, extent);
        updates.push_back(CreateWriteDescriptorSet(image_infos, *sampler, *target.view,
                                                   descriptor_sets[i], 0));
    }
    device.GetLogical().UpdateDescriptorSets(updates, {});
}

bool PostEffects::Prepare(const Common::Rectangle<u32>& screen, VkExtent2D frame_extent) {
    if (VideoCore::post_effects_chain.Update(setting_version, setting)) {
        ParseChain(setting);
        LOG_INFO(Render_Vulkan, "Post-processing effects: {}",
                 effects.empty() ? std::string_view{"none"} : std::string_view{setting});
    }
    const u32 left = std::min(screen.left, frame_extent.width);
    const u32 top = std::min(screen.top, frame_extent.height);
    const VkExtent2D size{
        .width = std::min(screen.right, frame_extent.width) - left,
        .height = std::min(screen.bottom, frame_extent.height) - top,
    };
    if (effects.empty() || screen.right <= left || screen.bottom <= top || size.width == 0 ||
        size.height == 0) {
        Release();
        return false;
    }
    if (pipelines.empty()) {
        CreateBase();
    }
    offset = {static_cast<s32>(left), static_cast<s32>(top)};
    if (size.width != extent.width || size.height != extent.height) {
        Release();
        extent = size;
        Rebuild();
    }
    for (const Effect& effect : effects) {
        vk::Pipeline& pipeline = pipelines[effect.index];
        if (!pipeline) {
            auto fragment_shader = CreateWrappedShaderModule(device, EFFECTS[effect.index].code);
            pipeline = CreateWrappedPipeline(device, render_pass, pipeline_layout,
                                             std::tie(vertex_shader, fragment_shader));
        }
    }
    return true;
}

void PostEffects::Record(VkImage frame) {
    struct Pass {
        VkPipeline pipeline;
        std::array<f32, MAX_PARAMS> params;
    };
    std::array<Pass, MAX_EFFECTS> passes{};
    const size_t pass_count = effects.size();
    for (size_t i = 0; i < pass_count; ++i) {
        passes[i] = {*pipelines[effects[i].index], effects[i].params};
    }
    const f32 width = static_cast<f32>(extent.width);
    const f32 height = static_cast<f32>(extent.height);
    const f64 seconds =
        std::chrono::duration<f64>(std::chrono::steady_clock::now() - start).count();
    const PushConstants base{
        .size = {width, height, 1.0f / width, 1.0f / height},
        .time = {static_cast<f32>(std::fmod(seconds, 3600.0)),
                 static_cast<f32>(presented++ % 65536), 0.0f, 0.0f},
        .params = {},
    };
    const std::array images{*targets[0].image, *targets[1].image};
    const std::array framebuffers{*targets[0].framebuffer, *targets[1].framebuffer};
    const std::array<VkDescriptorSet, 2> sets{descriptor_sets[0], descriptor_sets[1]};

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([=, render_pass_ = *render_pass, layout = *pipeline_layout,
                      offset_ = offset, extent_ = extent](vk::CommandBuffer cmdbuf) {
        constexpr VkPipelineStageFlags draw_stages =
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        constexpr VkAccessFlags frame_writes =
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;

        // The game's part of the frame into the first target, after whoever used both last.
        const std::array before_copy{
            MakeBarrier(frame, frame_writes, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL),
            MakeBarrier(images[0], 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED),
        };
        cmdbuf.PipelineBarrier(draw_stages | VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, {}, {}, before_copy);
        Copy(cmdbuf, frame, offset_, images[0], {0, 0}, extent_);

        PushConstants push{base};
        size_t current = 0;
        for (size_t i = 0; i < pass_count; ++i) {
            // What was just written is read, and the other target's readers are done with it. The
            // render pass discards what the target held.
            const VkImageMemoryBarrier written =
                MakeBarrier(images[current], frame_writes, VK_ACCESS_SHADER_READ_BIT,
                            VK_IMAGE_LAYOUT_GENERAL);
            cmdbuf.PipelineBarrier(draw_stages | VK_PIPELINE_STAGE_TRANSFER_BIT, draw_stages, 0,
                                   written);
            push.params = passes[i].params;
            BeginRenderPass(cmdbuf, render_pass_, framebuffers[1 - current], extent_);
            cmdbuf.BindPipeline(VK_PIPELINE_BIND_POINT_GRAPHICS, passes[i].pipeline);
            cmdbuf.BindDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, sets[current],
                                      {});
            cmdbuf.PushConstants(layout, VK_SHADER_STAGE_FRAGMENT_BIT, push);
            cmdbuf.Draw(3, 1, 0, 0);
            cmdbuf.EndRenderPass();
            current = 1 - current;
        }

        // Back into the frame, whose presentation expects render pass writes.
        const std::array before_return{
            MakeBarrier(images[current], frame_writes, VK_ACCESS_TRANSFER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL),
            MakeBarrier(frame, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_IMAGE_LAYOUT_GENERAL),
        };
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                   VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_PIPELINE_STAGE_TRANSFER_BIT, 0, {}, {}, before_return);
        Copy(cmdbuf, images[current], {0, 0}, frame, offset_, extent_);
        const VkImageMemoryBarrier finished =
            MakeBarrier(frame, VK_ACCESS_TRANSFER_WRITE_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT,
                        VK_IMAGE_LAYOUT_GENERAL);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                   VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, finished);
    });
}

} // namespace Vulkan
