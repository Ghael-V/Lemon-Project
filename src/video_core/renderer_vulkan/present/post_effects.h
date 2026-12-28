// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"
#include "common/math_util.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

class Device;
class Scheduler;

/**
 * Post-processing effects (CRT, bloom, colour grading...) on presented frames, the ones frame
 * generation makes included: it works on the clean picture and every frame shown gets the same
 * look. Each effect is one fullscreen pass over the game's part of the screen, in the user's
 * order. With no effects nothing runs and no memory is held.
 *
 * Based on CapyPS5's effects chain, by the same author.
 */
class PostEffects {
public:
    explicit PostEffects(const Device& device, MemoryAllocator& memory_allocator,
                         Scheduler& scheduler);
    ~PostEffects();

    /**
     * Called once per frame drawn, on the emulation's render thread: takes the changes of the
     * setting and gets everything ready to draw on [screen] of frames of [frame_extent].
     * Returns whether there are effects to Record.
     */
    [[nodiscard]] bool Prepare(const Common::Rectangle<u32>& screen, VkExtent2D frame_extent);

    /// Records the effects over [frame] (in GENERAL layout, left in it, ready to be presented).
    void Record(VkImage frame);

private:
    static constexpr size_t MAX_EFFECTS = 16;
    static constexpr size_t MAX_PARAMS = 8;

    struct Target {
        vk::Image image;
        vk::ImageView view;
        vk::Framebuffer framebuffer;
    };

    struct Effect {
        size_t index{};
        std::array<f32, MAX_PARAMS> params{};
    };

    void ParseChain(std::string_view chain);
    void CreateBase();
    void Rebuild();
    void Release();

    const Device& device;
    MemoryAllocator& memory_allocator;
    Scheduler& scheduler;

    std::string setting;
    u64 setting_version{};
    std::vector<Effect> effects;

    vk::Sampler sampler;
    vk::RenderPass render_pass;
    vk::DescriptorSetLayout set_layout;
    vk::DescriptorPool descriptor_pool;
    vk::DescriptorSets descriptor_sets;
    vk::PipelineLayout pipeline_layout;
    vk::ShaderModule vertex_shader;
    /// One per known effect, made when it is first used.
    std::vector<vk::Pipeline> pipelines;

    /// The chain draws from one into the other in turns.
    std::array<Target, 2> targets;
    VkOffset2D offset{};
    VkExtent2D extent{};

    std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
    u32 presented{};
};

} // namespace Vulkan
