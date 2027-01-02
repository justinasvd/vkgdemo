// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

/// @brief How stages create their descriptors and pipelines.
module gdemo:render_stage;

import :device;
import :frame_plan;
import :pipeline;
import :render_graph;

namespace gdemo
{

vk::raii::PipelineLayout render_stage::build_pipeline_layout(
    const device& dev, const stage_descriptors& descriptors) const
{
    const vk::DescriptorSetLayout set_layout = *descriptors.layout;
    const vk::PipelineLayoutCreateInfo pipeline_layout_ci{
        {},
        set_layout ? 1u : 0u,
        &set_layout,
        static_cast<std::uint32_t>(push_constant_ranges_.size()),
        push_constant_ranges_.data(),
    };
    return dev.named(dev.handle().createPipelineLayout(pipeline_layout_ci), name());
}

descriptor_contents render_stage::collect_descriptors(
    const node_list<buffer_resource>& buffers, std::span<const physical_buffer> physical_buffers,
    std::span<const physical_texture> physical_textures, const node_list<image_resource>& images,
    std::span<const physical_image> physical_images) const
{
    // The writes point to the infos, so these must not move
    descriptor_contents res;
    res.buffers.reserve(buffer_bindings_.size());
    res.images.reserve(std::ranges::fold_left(
        texture_bindings_ |
            std::views::transform([](const auto& entry) { return entry.first.size(); }),
        image_bindings_.size() + storage_image_bindings_.size() * max_mip_levels, std::plus{}));

    for (const auto& [index, binding] : buffer_bindings_) {
        const buffer_resource& buf = buffers[index];
        if (!(buf.usage() & descriptor_buffer_usage)) {
            continue;
        }
        const auto is_buf = [index](const resource_ref& r) {
            return r.kind == resource_kind::buffer && r.index == index;
        };
        if (std::ranges::none_of(io_.reads, is_buf) &&
            std::ranges::none_of(io_.writes, is_buf, &resource_write::target)) {
            throw std::logic_error{std::format("Stage '{}' binds buffer '{}', but isn't declared "
                                               "to read or write it",
                                               name(), buf.name())};
        }
        if (!physical_buffers[index].buffer) {
            throw std::logic_error{std::format("Buffer '{}' has no size; reserve it or schedule "
                                               "its data before compiling the graph",
                                               buf.name())};
        }
        res.writes.emplace_back(
            nullptr, binding, 0, 1,
            buf.usage() & vk::BufferUsageFlagBits::eUniformBuffer
                ? vk::DescriptorType::eUniformBuffer
                : vk::DescriptorType::eStorageBuffer,
            nullptr,
            &res.buffers.emplace_back(physical_buffers[index].buffer->handle(), 0, vk::WholeSize));
    }
    for (const auto& [indices, binding] : texture_bindings_) {
        res.writes.emplace_back(nullptr, binding, 0, static_cast<std::uint32_t>(indices.size()),
                                vk::DescriptorType::eCombinedImageSampler,
                                res.images.data() + res.images.size());
        for (const std::size_t index : indices) {
            const physical_texture& tex = physical_textures[index];
            res.images.emplace_back(*tex.sampler, tex.image.view(),
                                    vk::ImageLayout::eShaderReadOnlyOptimal);
        }
    }
    for (const auto& [index, binding] : image_bindings_) {
        const physical_image& img = physical_images[index];
        if (!img.sampler()) {
            throw std::logic_error{std::format("Stage '{}' samples image '{}', which needs "
                                               "eSampled usage, and can't be the swapchain's",
                                               name(), images[index].name())};
        }
        res.writes.emplace_back(nullptr, binding, 0, 1, vk::DescriptorType::eCombinedImageSampler,
                                &res.images.emplace_back(img.sampler(), img.view(0),
                                                         vk::ImageLayout::eShaderReadOnlyOptimal));
    }
    for (const auto& [index, binding] : storage_image_bindings_) {
        const auto views = physical_images[index].level_views();
        const bool is_written = std::ranges::any_of(io_.writes, [&](const resource_write& w) {
            return w.target.is_same_resource(
                {resource_kind::image, static_cast<std::uint32_t>(index)});
        });
        if (views.empty() || views.size() > max_mip_levels || !is_written) {
            throw std::logic_error{std::format("Stage '{}' binds storage image '{}', which needs "
                                               "eStorage usage, a sane size, and to be declared as "
                                               "written",
                                               name(), images[index].name())};
        }
        res.writes.emplace_back(nullptr, binding, 0, max_mip_levels,
                                vk::DescriptorType::eStorageImage,
                                res.images.data() + res.images.size());
        for (std::size_t level = 0; level != max_mip_levels; ++level) {
            res.images.emplace_back(nullptr, *views[std::min(level, views.size() - 1)],
                                    vk::ImageLayout::eGeneral);
        }
    }
    return res;
}

stage_descriptors render_stage::build_descriptors(const device& dev,
                                                  const descriptor_contents& contents) const
{
    stage_descriptors res;
    if (contents.writes.empty()) {
        return res;
    }

    std::vector<vk::DescriptorSetLayoutBinding> bindings;
    std::map<vk::DescriptorType, std::uint32_t> type_counts;
    for (const vk::WriteDescriptorSet& write : contents.writes) {
        bindings.emplace_back(write.dstBinding, write.descriptorType, write.descriptorCount,
                              shader_stages_);
        type_counts[write.descriptorType] += write.descriptorCount;
    }
    const auto pool_sizes = type_counts | std::views::transform([](const auto& entry) {
                                return vk::DescriptorPoolSize{entry.first, entry.second};
                            }) |
                            std::ranges::to<std::vector>();

    res.layout = dev.named(dev.handle().createDescriptorSetLayout(vk::DescriptorSetLayoutCreateInfo{
                               {}, static_cast<std::uint32_t>(bindings.size()), bindings.data()}),
                           name());
    res.pool =
        dev.named(dev.handle().createDescriptorPool(vk::DescriptorPoolCreateInfo{
                      {}, 1, static_cast<std::uint32_t>(pool_sizes.size()), pool_sizes.data()}),
                  name());
    res.set = dev.allocate_descriptor_set(*res.pool, *res.layout, name());
    return res;
}

void render_stage::write_descriptors(const device& dev, const stage_descriptors& descriptors,
                                     descriptor_contents contents)
{
    for (vk::WriteDescriptorSet& write : contents.writes) {
        write.dstSet = descriptors.set;
    }
    dev.handle().updateDescriptorSets(contents.writes, {});
}

vk::raii::Pipeline graphics_stage::build_graphics_pipeline(const device& dev,
                                                           const node_list<buffer_resource>& res,
                                                           vk::PipelineLayout layout,
                                                           const attachment_formats& formats) const
{
    // Every vertex buffer that the stage reads gets a binding
    std::vector<vk::VertexInputAttributeDescription> attribute_bindings;
    std::vector<vk::VertexInputBindingDescription> vertex_bindings;
    for (const auto& [kind, index, version] : io_.reads) {
        if (kind != resource_kind::buffer) {
            continue;
        }

        const buffer_resource& buf = res[index];
        if (!(buf.usage() & vk::BufferUsageFlagBits::eVertexBuffer)) {
            continue;
        }

        const auto it = buffer_bindings_.find(index);
        if (it == buffer_bindings_.end()) {
            throw std::logic_error{std::format("Stage '{}' reads vertex buffer '{}' without a "
                                               "binding",
                                               name(), buf.name())};
        }
        if (buf.element_size() == 0) {
            throw std::logic_error{std::format("Vertex buffer '{}' has no stride; schedule its "
                                               "data before compiling the graph",
                                               buf.name())};
        }

        // Locations are numbered across all the vertex buffers, in read() order
        for (vk::VertexInputAttributeDescription attribute : buf.vertex_attributes()) {
            attribute.location = static_cast<std::uint32_t>(attribute_bindings.size());
            attribute.binding = it->second;
            attribute_bindings.push_back(attribute);
        }
        vertex_bindings.emplace_back(it->second, buf.element_size(), vk::VertexInputRate::eVertex);
    }

    return create_graphics_pipeline(dev, attribute_bindings, vertex_bindings, shaders_,
                                    blend_attachment_, layout, formats,
                                    {
                                        .depth_test = has_option(options::depth_test),
                                        .depth_clamp = has_option(options::depth_clamp),
                                        .front_face = front_face_,
                                    },
                                    name());
}

vk::Extent2D graphics_stage::output_extent(std::span<const physical_image> images) const
{
    std::optional<vk::Extent2D> res;
    for (const resource_write& write : io_.writes) {
        const vk::Extent2D extent = images[write.target.index].extent();
        if (res.value_or(extent) != extent) {
            throw std::logic_error{
                std::format("Stage '{}' writes images that differ in size", name())};
        }
        res = extent;
    }
    if (!res) {
        throw std::logic_error{std::format("Stage '{}' writes nothing", name())};
    }
    return *res;
}

attachment_formats graphics_stage::output_formats(const node_list<image_resource>& res) const
{
    attachment_formats formats;
    bool has_depth = false;
    for (const resource_write& write : io_.writes) {
        const image_resource& img = res[write.target.index];
        if (img.has_mip_levels()) {
            throw std::logic_error{
                std::format("Stage '{}' draws to '{}', which has mip levels", name(), img.name())};
        }
        if (!(img.usage() & vk::ImageUsageFlagBits::eDepthStencilAttachment)) {
            formats.color.push_back(img.format());
            continue;
        }

        if (std::exchange(has_depth, true)) {
            throw std::logic_error{
                std::format("Stage '{}' writes to more than one depth attachment", name())};
        }
        const vk::ImageAspectFlags aspect = image_aspect(img.format());
        if (aspect & vk::ImageAspectFlagBits::eDepth) {
            formats.depth = img.format();
        }
        if (aspect & vk::ImageAspectFlagBits::eStencil) {
            formats.stencil = img.format();
        }
    }
    return formats;
}

} // namespace gdemo
