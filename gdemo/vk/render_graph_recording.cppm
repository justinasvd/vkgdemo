// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief How a render_graph records a frame.
module gdemo:render_graph_recording;

import :barrier_plan;
import :device;
import :frame_context;
import :frame_plan;
import :gpu_image;
import :render_graph;
import :stage_time;

namespace gdemo
{

[[nodiscard]] static constexpr vk::AttachmentLoadOp to_vulkan(load_op op) noexcept
{
    switch (op) {
    case load_op::clear:
        return vk::AttachmentLoadOp::eClear;
    case load_op::load:
        return vk::AttachmentLoadOp::eLoad;
    case load_op::discard:
        break;
    }
    return vk::AttachmentLoadOp::eDontCare;
}

/// @brief Where the shaders of a stage run.
[[nodiscard]] static constexpr vk::PipelineStageFlags2 pipeline_stages(
    vk::ShaderStageFlags shaders) noexcept
{
    vk::PipelineStageFlags2 stages;
    if (shaders & vk::ShaderStageFlagBits::eVertex) {
        stages |= vk::PipelineStageFlagBits2::eVertexShader;
    }
    if (shaders & vk::ShaderStageFlagBits::eFragment) {
        stages |= vk::PipelineStageFlagBits2::eFragmentShader;
    }
    if (shaders & vk::ShaderStageFlagBits::eCompute) {
        stages |= vk::PipelineStageFlagBits2::eComputeShader;
    }
    return stages;
}

/// @brief How a stage reads a buffer.
[[nodiscard]] static access_state read_state(vk::BufferUsageFlags usage,
                                             vk::ShaderStageFlags shaders) noexcept
{
    access_state state;
    if (usage & vk::BufferUsageFlagBits::eVertexBuffer) {
        state.stages |= vk::PipelineStageFlagBits2::eVertexInput;
        state.access |= vk::AccessFlagBits2::eVertexAttributeRead;
    }
    if (usage & vk::BufferUsageFlagBits::eIndexBuffer) {
        state.stages |= vk::PipelineStageFlagBits2::eVertexInput;
        state.access |= vk::AccessFlagBits2::eIndexRead;
    }
    if (usage & vk::BufferUsageFlagBits::eUniformBuffer) {
        state.stages |= pipeline_stages(shaders);
        state.access |= vk::AccessFlagBits2::eUniformRead;
    }
    if (usage & vk::BufferUsageFlagBits::eStorageBuffer) {
        state.stages |= pipeline_stages(shaders);
        state.access |= vk::AccessFlagBits2::eShaderRead;
    }
    if (usage & vk::BufferUsageFlagBits::eIndirectBuffer) {
        state.stages |= vk::PipelineStageFlagBits2::eDrawIndirect;
        state.access |= vk::AccessFlagBits2::eIndirectCommandRead;
    }
    return state;
}

/// @brief How a stage reads an image.
[[nodiscard]] static constexpr access_state sampled_state(vk::ShaderStageFlags shaders) noexcept
{
    return {pipeline_stages(shaders), vk::AccessFlagBits2::eShaderRead,
            vk::ImageLayout::eShaderReadOnlyOptimal};
}

/// @brief How a stage writes an image.
[[nodiscard]] static access_state attachment_state(vk::ImageUsageFlags usage) noexcept
{
    if (usage & vk::ImageUsageFlagBits::eDepthStencilAttachment) {
        return {
            vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                vk::PipelineStageFlagBits2::eLateFragmentTests,
            vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
            vk::ImageLayout::eDepthStencilAttachmentOptimal,
        };
    }
    return {
        vk::PipelineStageFlagBits2::eColorAttachmentOutput,
        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite,
        vk::ImageLayout::eColorAttachmentOptimal,
    };
}

/// @brief How a compute stage writes a resource, which it may read as well.
static constexpr access_state storage_state{
    vk::PipelineStageFlagBits2::eComputeShader,
    vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite,
    vk::ImageLayout::eGeneral,
};

void render_graph::upload(const device& dev, frame_context& frame)
{
    // What vkCmdUpdateBuffer is limited to
    static constexpr std::size_t max_inline_update = 65536;

    static constexpr access_state copy_state{vk::PipelineStageFlagBits2::eAllTransfer,
                                             vk::AccessFlagBits2::eTransferWrite};
    static constexpr access_state texture_copy_state{vk::PipelineStageFlagBits2::eAllTransfer,
                                                     vk::AccessFlagBits2::eTransferWrite,
                                                     vk::ImageLayout::eTransferDstOptimal};

    const vk::raii::CommandBuffer& cmd_buf = frame.commands();
    std::vector<barrier> barriers;
    const auto prepare = [&](const resource_ref& resource, const access_state& state) {
        if (const auto b =
                plan_barrier({resource, state}, std::bind_front(&render_graph::state_of, this),
                             std::bind_front(&render_graph::neighbors_of, this))) {
            barriers.push_back(*b);
        }
    };
    for (auto&& [buf, physical] :
         std::views::zip(nodes<buffer_resource>(), runtime<buffer_resource>())) {
        if (!buf.has_pending_upload() && !physical.needs_zeros) {
            continue;
        }
        if (physical.capacity < buf.data().size()) {
            if (physical.buffer) {
                if (buf.usage() & descriptor_buffer_usage) {
                    throw std::logic_error{std::format(
                        "Buffer '{}' can't grow, because descriptor sets refer to it", buf.name())};
                }
                // Frames in flight may still be reading the old one
                frame.retire(std::move(*physical.buffer));
            }
            allocate_buffer(dev, buf, physical);
        }
        prepare({resource_kind::buffer, buf.index()}, copy_state);
    }
    for (const texture_resource& tex : nodes<texture_resource>()) {
        if (!tex.pending_upload_data_.empty()) {
            prepare({resource_kind::texture, tex.index()}, texture_copy_state);
        }
    }
    record_barriers(barriers, 0, cmd_buf);

    for (auto&& [buf, physical] :
         std::views::zip(nodes<buffer_resource>(), runtime<buffer_resource>())) {
        if (std::exchange(physical.needs_zeros, false)) {
            // An upload covers the start of it, if there is one
            const vk::DeviceSize offset = buf.data().size();
            if (offset < physical.capacity) {
                cmd_buf.fillBuffer(physical.buffer->handle(), offset, vk::WholeSize, 0);
            }
        }
        if (buf.has_pending_upload()) {
            const auto data = buf.data();
            if (!buf.repeats_upload_) {
                buf.pending_upload_data_ = {};
            }
            if (data.size() <= max_inline_update && data.size() % 4 == 0) {
                // Saves a staging buffer for small data that changes every frame
                cmd_buf.updateBuffer<std::byte>(physical.buffer->handle(), 0, data);
                continue;
            }
            cmd_buf.copyBuffer(frame.create_staging_buffer(data, buf.name()),
                               physical.buffer->handle(), vk::BufferCopy{0, 0, data.size()});
        }
    }

    std::vector<vk::BufferImageCopy> regions;
    for (auto&& [tex, physical] :
         std::views::zip(nodes<texture_resource>(), runtime<texture_resource>())) {
        const auto texels = std::exchange(tex.pending_upload_data_, {});
        if (texels.empty()) {
            continue;
        }

        const std::size_t texel_size = texels.size() / tex.texel_count();
        vk::DeviceSize offset = 0;
        regions.clear();
        for (std::uint32_t layer = 0; layer != tex.layers(); ++layer) {
            for (std::uint32_t mip = 0; mip != tex.mip_levels(); ++mip) {
                const auto [width, height] = mip_extent(tex.extent(), mip);
                regions.emplace_back(
                    offset, 0, 0,
                    vk::ImageSubresourceLayers{image_aspect(tex.format()), mip, layer, 1},
                    vk::Offset3D{}, vk::Extent3D{width, height, 1});
                offset += vk::DeviceSize{width} * height * texel_size;
            }
        }
        cmd_buf.copyBufferToImage(frame.create_staging_buffer(texels, tex.name()),
                                  physical.image.image(), texture_copy_state.layout, regions);
    }
}

access_state& render_graph::state_of(const resource_ref& r)
{
    switch (r.kind) {
    case resource_kind::image:
        return runtime<image_resource>()[r.index].state;
    case resource_kind::buffer:
        return runtime<buffer_resource>()[r.index].state;
    case resource_kind::texture:
        return runtime<texture_resource>()[r.index].state;
    }
    std::unreachable();
}

std::span<const resource_ref> render_graph::neighbors_of(const resource_ref& r) const
{
    if (r.kind != resource_kind::image) {
        return {};
    }
    return runtime<image_resource>()[r.index].neighbors;
}

std::vector<resource_use> render_graph::uses_of(const render_stage& stage) const
{
    std::vector<resource_use> res;
    for (const resource_ref& r : stage.io_.reads) {
        res.emplace_back(
            r, r.kind == resource_kind::buffer
                   ? read_state(nodes<buffer_resource>()[r.index].usage(), stage.shader_stages_)
                   : sampled_state(stage.shader_stages_));
    }
    const bool is_compute{stage.shader_stages_ & vk::ShaderStageFlagBits::eCompute};
    for (const auto& [target, load] : stage.io_.writes) {
        if (target.kind == resource_kind::buffer) {
            res.emplace_back(target, access_state{storage_state.stages, storage_state.access});
        } else {
            const vk::ImageUsageFlags usage = nodes<image_resource>()[target.index].usage();
            res.emplace_back(target, is_compute ? storage_state : attachment_state(usage),
                             load != load_op::load);
        }
    }
    return res;
}

void render_graph::check_uploads(const render_stage& stage) const
{
    for (const auto& [kind, i, version] : stage.io_.reads) {
        if (kind == resource_kind::buffer && !runtime<buffer_resource>()[i].buffer) {
            throw std::logic_error{std::format("Stage '{}' reads buffer '{}', which has never "
                                               "been uploaded",
                                               stage.name(), nodes<buffer_resource>()[i].name())};
        }
        if (kind == resource_kind::texture &&
            runtime<texture_resource>()[i].state.layout == vk::ImageLayout::eUndefined) {
            throw std::logic_error{std::format("Stage '{}' samples texture '{}', which has "
                                               "never been uploaded",
                                               stage.name(), nodes<texture_resource>()[i].name())};
        }
    }
}

void render_graph::record_barriers(std::span<const barrier> barriers, std::uint32_t image_index,
                                   const vk::raii::CommandBuffer& cmd_buf) const
{
    vk::MemoryBarrier2 memory; // Of all the buffers, and of images that share memory
    std::vector<vk::ImageMemoryBarrier2> images;
    images.reserve(barriers.size());
    const auto add_image = [&](const barrier& b, vk::Image image, vk::Format format) {
        images.push_back(vk::ImageMemoryBarrier2{
            b.before.stages,
            b.before.access,
            b.after.stages,
            b.after.access,
            b.before.layout,
            b.after.layout,
            vk::QueueFamilyIgnored,
            vk::QueueFamilyIgnored,
            image,
            vk::ImageSubresourceRange{image_aspect(format), 0, vk::RemainingMipLevels, 0,
                                      vk::RemainingArrayLayers},
        });
    };
    const auto add_memory = [&memory](const barrier& b, vk::AccessFlags2 written) {
        memory.srcStageMask |= b.before.stages;
        memory.srcAccessMask |= written;
        memory.dstStageMask |= b.after.stages;
        memory.dstAccessMask |= b.after.access;
    };
    for (const barrier& b : barriers) {
        const std::uint32_t i = b.resource.index;
        if (b.neighbor_writes) {
            add_memory(b, b.neighbor_writes);
        }
        switch (b.resource.kind) {
        case resource_kind::image:
            add_image(b, runtime<image_resource>()[i].image(image_index),
                      nodes<image_resource>()[i].format());
            break;
        case resource_kind::texture:
            add_image(b, runtime<texture_resource>()[i].image.image(),
                      nodes<texture_resource>()[i].format());
            break;
        case resource_kind::buffer:
            add_memory(b, b.before.access);
            break;
        }
    }

    const bool has_memory{memory.dstStageMask};
    if (has_memory || !images.empty()) {
        cmd_buf.pipelineBarrier2(vk::DependencyInfo{
            {},
            has_memory,
            &memory,
            0,
            nullptr,
            static_cast<std::uint32_t>(images.size()),
            images.data(),
        });
    }
}

void render_graph::record_compute_stage(std::size_t index,
                                        const vk::raii::CommandBuffer& cmd_buf) const
{
    const compute_stage& stage = nodes<compute_stage>()[index];
    const compute_pass& pass = runtime<compute_stage>()[index];

    cmd_buf.bindPipeline(vk::PipelineBindPoint::eCompute, *pass.pipe);
    if (pass.descriptors.set) {
        cmd_buf.bindDescriptorSets(vk::PipelineBindPoint::eCompute, *pass.layout, 0,
                                   pass.descriptors.set, {});
    }
    if (stage.on_record_) {
        stage.on_record_(pass, cmd_buf);
    }
}

void render_graph::record_graphics_stage(std::size_t index, std::uint32_t needed_writes,
                                         std::uint32_t image_index,
                                         const vk::raii::CommandBuffer& cmd_buf) const
{
    const graphics_stage& stage = nodes<graphics_stage>()[index];
    const graphics_pass& pass = runtime<graphics_stage>()[index];

    std::vector<vk::RenderingAttachmentInfo> colors;
    std::optional<vk::RenderingAttachmentInfo> depth; // And stencil
    for (const auto [i, write] : std::views::enumerate(stage.io_.writes)) {
        const auto& [target, load] = write;
        const image_resource& node = nodes<image_resource>()[target.index];
        const physical_image& img = runtime<image_resource>()[target.index];
        vk::RenderingAttachmentInfo attachment{img.view(image_index),
                                               attachment_state(node.usage()).layout};
        attachment.loadOp = to_vulkan(load);
        const bool is_needed = (needed_writes >> i & 1) != 0 || node.is_persistent();
        attachment.storeOp =
            is_needed ? vk::AttachmentStoreOp::eStore : vk::AttachmentStoreOp::eDontCare;
        if (node.usage() & vk::ImageUsageFlagBits::eDepthStencilAttachment) {
            attachment.clearValue = vk::ClearDepthStencilValue{1.0f, 0};
            depth = attachment;
        } else {
            attachment.clearValue = vk::ClearColorValue{stage.clear_color_};
            colors.push_back(attachment);
        }
    }

    cmd_buf.beginRendering(vk::RenderingInfo{
        {},
        vk::Rect2D{{}, pass.extent},
        1,
        0,
        static_cast<std::uint32_t>(colors.size()),
        colors.data(),
        pass.formats.depth != vk::Format::eUndefined ? &*depth : nullptr,
        pass.formats.stencil != vk::Format::eUndefined ? &*depth : nullptr,
    });

    if (*pass.pipe) {
        cmd_buf.bindPipeline(vk::PipelineBindPoint::eGraphics, *pass.pipe);
        cmd_buf.setViewport(0, vk::Viewport{0.0f, 0.0f, static_cast<float>(pass.extent.width),
                                            static_cast<float>(pass.extent.height), 0.0f, 1.0f});
        cmd_buf.setScissor(0, vk::Rect2D{{}, pass.extent});
        cmd_buf.setDepthWriteEnable(stage.has_option(graphics_stage::options::depth_write));
    }
    if (pass.descriptors.set) {
        cmd_buf.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, *pass.layout, 0,
                                   pass.descriptors.set, {});
    }
    for (const auto& [kind, i, version] : stage.io_.reads) {
        if (kind != resource_kind::buffer) {
            continue;
        }
        const buffer_resource& buf = nodes<buffer_resource>()[i];
        const vk::Buffer handle = runtime<buffer_resource>()[i].buffer->handle();
        if (buf.usage() & vk::BufferUsageFlagBits::eIndexBuffer) {
            cmd_buf.bindIndexBuffer(handle, 0,
                                    buf.element_size() == sizeof(std::uint16_t)
                                        ? vk::IndexType::eUint16
                                        : vk::IndexType::eUint32);
        }
        if (const auto it = stage.buffer_bindings_.find(i);
            it != stage.buffer_bindings_.end() &&
            buf.usage() & vk::BufferUsageFlagBits::eVertexBuffer) {
            cmd_buf.bindVertexBuffers(it->second, handle, vk::DeviceSize{0});
        }
    }
    if (stage.on_record_) {
        stage.on_record_(pass, cmd_buf);
    }

    cmd_buf.endRendering();
}

void render_graph::render(const device& dev, std::uint32_t image_index, frame_context& frame)
{
    frame.reserve_timestamps(dev, static_cast<std::uint32_t>(order_.size()) + 1);
    upload(dev, frame);

    for (auto&& [node, img] : std::views::zip(nodes<image_resource>(), runtime<image_resource>())) {
        if (img.is_swapchain()) {
            // Chain the first use to the semaphore wait of the submission
            img.state = {.stages = vk::PipelineStageFlagBits2::eColorAttachmentOutput};
        } else if (!node.is_persistent()) {
            // Others may have used its memory in the meantime
            img.state.layout = vk::ImageLayout::eUndefined;
        }
    }

    // Everything is decided before the first stage is recorded
    const auto needed = needed_writes();
    for (const auto& [stage, writes] : std::views::zip(stages(), needed)) {
        if (writes != 0) {
            check_uploads(*stage);
        }
    }
    const auto state_of = std::bind_front(&render_graph::state_of, this);
    const auto neighbors_of = std::bind_front(&render_graph::neighbors_of, this);
    const barrier_plan plan{uses_, order_, needed, state_of, neighbors_of};
    std::optional<barrier> before_present;
    for (const image_resource& img : nodes<image_resource>()) {
        if (img.is_bound_to_swapchain()) {
            before_present = plan_barrier(
                {{resource_kind::image, img.index()},
                 {vk::PipelineStageFlagBits2::eNone, {}, vk::ImageLayout::ePresentSrcKHR}},
                state_of, neighbors_of);
        }
    }

    frame.write_timestamp();
    const std::size_t graphics_count = nodes<graphics_stage>().size();
    for (std::size_t position = 0; position != order_.size(); ++position) {
        const std::size_t index = order_[position];
        if (needed[index] != 0) { // Otherwise nobody would notice
            record_barriers(plan.before(position), image_index, frame.commands());
            if (index < graphics_count) {
                record_graphics_stage(index, needed[index], image_index, frame.commands());
            } else {
                record_compute_stage(index - graphics_count, frame.commands());
            }
        }
        frame.write_timestamp();
    }
    if (before_present) {
        record_barriers({&*before_present, 1}, image_index, frame.commands());
    }
}

std::vector<stage_time> render_graph::stage_times(const frame_context& frame) const
{
    return std::ranges::to<std::vector>(std::views::zip_transform(
        [stages = stages()](std::size_t index, std::chrono::duration<double> time) {
            const render_stage& stage = *stages[index];
            return stage_time{stage.timed_as_.empty() ? stage.name() : stage.timed_as_, time};
        },
        order_, frame.timestamp_intervals()));
}

} // namespace gdemo
