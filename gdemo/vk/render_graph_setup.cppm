// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

/// @brief How a render_graph sorts its stages, and creates what they need.
module gdemo:render_graph_setup;

import :device;
import :frame_plan;
import :gpu_image;
import :pipeline;
import :render_graph;
import :swapchain;

namespace gdemo
{

auto render_graph::stages() const -> storage_t<const render_stage*>
{
    storage_t<const render_stage*> res;
    static constexpr auto address = [](const auto& stage) { return &stage; };
    res.append_range(nodes<graphics_stage>() | std::views::transform(address));
    res.append_range(nodes<compute_stage>() | std::views::transform(address));
    return res;
}

void render_graph::sort_stages()
{
    const auto stages = this->stages();
    io_ = stages | std::views::transform([](const render_stage* stage) { return stage->io_; }) |
          std::ranges::to<storage_t<stage_io>>();
    uses_ = stages |
            std::views::transform([this](const render_stage* stage) { return uses_of(*stage); }) |
            std::ranges::to<storage_t<std::vector<resource_use>>>();

    // Images start out empty, unless they keep what the previous frame has left there. Textures and
    // buffers are filled by schedule_upload().
    auto order = order_stages(io_, [this](const resource_ref& r) {
        return r.kind != resource_kind::image || nodes<image_resource>()[r.index].is_persistent();
    });
    if (!order) {
        throw describe(order.error());
    }
    order_ = *std::move(order);

    spdlog::trace("Final stage order:");
    for (const std::size_t i : order_) {
        spdlog::trace("  - {}", stages[i]->name());
    }
}

std::logic_error render_graph::describe(const order_error& error) const
{
    const auto stages = this->stages();
    const auto& stage = stages[error.stage]->name();
    // Only images and buffers have more than one version
    const auto& [kind, index, version] = error.resource;
    const auto resource = [&] {
        return kind == resource_kind::image
                   ? std::format("image '{}'", nodes<image_resource>()[index].name())
                   : std::format("buffer '{}'", nodes<buffer_resource>()[index].name());
    };

    using enum order_error::reason;
    switch (error.why) {
    case written_twice:
        return std::logic_error{
            std::format("Stages '{}' and '{}' write the same version of {}. One of them has to "
                        "write the version that the other one returns.",
                        stage, stages[error.other]->name(), resource())};
    case used_twice:
        return std::logic_error{
            std::format("Stage '{}' uses {} more than once", stage, resource())};
    case unknown_version:
        return std::logic_error{
            std::format("Stage '{}' uses a version of {} that no stage of this graph has returned",
                        stage, resource())};
    case reads_nothing:
        return std::logic_error{
            std::format("Stage '{}' reads {}, which nothing has written yet", stage, resource())};
    case loads_nothing:
        return std::logic_error{
            std::format("Stage '{}' loads {}, which nothing has written yet", stage, resource())};
    case cycle:
        break;
    }
    return std::logic_error{std::format(
        "Cycle detected in render graph; remaining stages: {}",
        error.cycle | std::views::transform([&](std::size_t i) { return stages[i]->name(); }))};
}

std::vector<std::uint32_t> render_graph::needed_writes() const
{
    const auto stages = this->stages();
    const auto holds = [](const std::function<bool()>& condition) {
        return !condition || condition();
    };
    return find_needed_writes(
        io_, order_, [&](std::size_t stage) { return holds(stages[stage]->condition_); },
        [&](std::size_t stage, std::size_t read) {
            return holds(stages[stage]->read_conditions_[read]);
        },
        [this](const resource_ref& r) {
            return r.kind == resource_kind::image &&
                   nodes<image_resource>()[r.index].is_bound_to_swapchain();
        });
}

void render_graph::instantiate(const device& dev, const swapchain& swapch)
{
    // A frame has only one swapchain image to stand in for
    if (std::ranges::count_if(nodes<image_resource>(), [](const image_resource& img) {
            return img.is_bound_to_swapchain();
        }) > 1) {
        throw std::logic_error{"More than one image is backed by the swapchain"};
    }

    reset_runtime<image_resource>(); // Even those that persist
    auto& buffers = reset_runtime<buffer_resource>();
    buffers.resize(nodes<buffer_resource>().size());
    for (auto&& [buf, physical] : std::views::zip(nodes<buffer_resource>(), buffers)) {
        if (buf.has_pending_upload() || buf.reserved_size_ != 0) {
            allocate_buffer(dev, buf, physical);
        }
    }

    const float max_anisotropy =
        dev.enabled_device_features().samplerAnisotropy
            ? dev.physical_device().getProperties().limits.maxSamplerAnisotropy
            : 0.0f;
    auto& textures = reset_runtime<texture_resource>();
    for (const texture_resource& tex : nodes<texture_resource>()) {
        vk::SamplerCreateInfo sampler_ci{
            {},
            vk::Filter::eLinear,
            vk::Filter::eLinear,
            vk::SamplerMipmapMode::eLinear,
            tex.address_mode(),
            tex.address_mode(),
            tex.address_mode(),
        };
        sampler_ci.maxLod = vk::LodClampNone;
        sampler_ci.anisotropyEnable = max_anisotropy > 1.0f;
        sampler_ci.maxAnisotropy = std::min(max_anisotropy, 8.0f);

        textures.emplace_back(
            gpu_image{dev,
                      tex.format(),
                      vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
                      vk::SampleCountFlagBits::e1,
                      tex.extent(),
                      tex.name(),
                      {tex.mip_levels(), tex.layers(), vk::ImageViewType::e2DArray}},
            dev.named(dev.handle().createSampler(sampler_ci), tex.name()));
    }

    create_images(dev, swapch);

    const auto create_descriptors = [&](const render_stage& stage) {
        auto contents = collect_descriptors(stage);
        auto descriptors = stage.build_descriptors(dev, contents);
        stage.write_descriptors(dev, descriptors, std::move(contents));
        return descriptors;
    };
    auto& passes = reset_runtime<graphics_stage>();
    for (const graphics_stage& stage : nodes<graphics_stage>()) {
        auto descriptors = create_descriptors(stage);
        auto layout = stage.build_pipeline_layout(dev, descriptors);
        passes.emplace_back(std::move(descriptors), std::move(layout));
    }
    update_graphics_passes(dev);

    auto& compute_passes = reset_runtime<compute_stage>();
    for (const compute_stage& stage : nodes<compute_stage>()) {
        if (stage.shader_ == nullptr) {
            throw std::logic_error{std::format("Stage '{}' has no shader", stage.name())};
        }
        auto descriptors = create_descriptors(stage);
        auto layout = stage.build_pipeline_layout(dev, descriptors);
        auto pipe = create_compute_pipeline(dev, *stage.shader_, *layout, stage.name());
        compute_passes.emplace_back(std::move(descriptors), std::move(layout), std::move(pipe));
    }
}

/// @brief Creates the sampler for an image that stages draw to and sample.
/// @return Null if the image is never sampled
[[nodiscard]] static vk::raii::Sampler create_image_sampler(const device& dev,
                                                            const image_resource& img)
{
    if (!(img.usage() & vk::ImageUsageFlagBits::eSampled)) {
        return nullptr;
    }
    const vk::ImageAspectFlags aspect = image_aspect(img.format());
    if (aspect == (vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil)) {
        throw std::logic_error{std::format("Image '{}' can't be sampled, because it has both depth "
                                           "and stencil",
                                           img.name())};
    }

    // Not every device can filter depth
    const vk::FormatFeatureFlags features =
        dev.physical_device().getFormatProperties(img.format()).optimalTilingFeatures;
    const bool can_filter{features & vk::FormatFeatureFlagBits::eSampledImageFilterLinear};
    const vk::Filter filter = can_filter ? vk::Filter::eLinear : vk::Filter::eNearest;
    return dev.named(dev.handle().createSampler(vk::SamplerCreateInfo{
                         {},
                         filter,
                         filter,
                         vk::SamplerMipmapMode::eNearest,
                         vk::SamplerAddressMode::eClampToEdge,
                         vk::SamplerAddressMode::eClampToEdge,
                         vk::SamplerAddressMode::eClampToEdge,
                         0.0f,
                         false,
                         0.0f,
                         img.compare().has_value(),
                         img.compare().value_or(vk::CompareOp::eNever),
                         0.0f,
                         vk::LodClampNone,
                     }),
                     img.name());
}

void render_graph::create_images(const device& dev, const swapchain& swapch)
{
    auto old_images = std::exchange(runtime<image_resource>(), {});
    auto& images = reset_runtime<image_resource>();

    // Don't keep two sets of the others at a time
    for (auto&& [img, old] : std::views::zip(nodes<image_resource>(), old_images)) {
        if (!img.is_persistent()) {
            const auto unused = std::move(old);
        }
    }
    image_memory_.clear();

    // What lasts only for a part of the frame, by the types of memory that it can be in
    struct transient {
        std::uint32_t image;
        memory_block block;
    };
    std::map<std::uint32_t, std::vector<transient>> transients;
    for (const auto [i, img] : std::views::enumerate(nodes<image_resource>())) {
        if (img.is_bound_to_swapchain()) {
            img.format(swapch.format());
            continue;
        }
        if (img.format() == vk::Format::eUndefined) [[unlikely]] {
            throw std::logic_error{std::format("{} has undefined format", img.name())};
        }
        if (!img.is_persistent()) {
            const vk::Extent2D extent = img.extent(swapch.extent());
            const auto needs =
                gpu_image::requirements(dev, img.format(), img.usage(), extent, img.shape(extent));
            const auto index = static_cast<std::uint32_t>(i);
            transients[needs.memoryTypeBits].push_back(
                {index,
                 {.size = needs.size,
                  .alignment = needs.alignment,
                  .used = find_lifetime(io_, order_, {resource_kind::image, index})}});
        }
    }

    struct place {
        std::size_t memory = 0; // Index into image_memory_
        vk::DeviceSize offset = 0;
        std::vector<resource_ref> neighbors;
    };
    std::vector<place> places(nodes<image_resource>().size());
    for (const auto& [type_bits, group] : transients) {
        const auto blocks =
            group | std::views::transform(&transient::block) | std::ranges::to<std::vector>();
        const memory_layout layout = share_memory(blocks);
        for (const auto& [lhs, lhs_offset] : std::views::zip(group, layout.offsets)) {
            place& p = places[lhs.image];
            p.memory = image_memory_.size();
            p.offset = lhs_offset;
            for (const auto& [rhs, rhs_offset] : std::views::zip(group, layout.offsets)) {
                if (lhs.image != rhs.image && lhs_offset < rhs_offset + rhs.block.size &&
                    rhs_offset < lhs_offset + lhs.block.size) {
                    p.neighbors.push_back({resource_kind::image, rhs.image});
                }
            }
        }

        const auto alignment =
            std::ranges::max(blocks | std::views::transform(&memory_block::alignment));
        image_memory_.emplace_back(dev, vk::MemoryRequirements{layout.size, alignment, type_bits},
                                   "temporary images");
        const auto sum = std::ranges::fold_left(blocks | std::views::transform(&memory_block::size),
                                                std::uint64_t{0}, std::plus{});
        spdlog::debug("{} images with {:.1f} MiB share {:.1f} MiB", group.size(),
                      static_cast<double>(sum) / (1 << 20),
                      static_cast<double>(layout.size) / (1 << 20));
    }

    for (auto&& [img, place] : std::views::zip(nodes<image_resource>(), places)) {
        if (img.is_persistent() && images.size() < old_images.size()) {
            images.push_back(std::move(old_images[images.size()]));
            continue;
        }
        if (img.is_bound_to_swapchain()) {
            images.emplace_back(swapch);
            continue;
        }
        const vk::Extent2D extent = img.extent(swapch.extent());
        const image_shape shape = img.shape(extent);
        gpu_image image =
            img.is_persistent()
                ? gpu_image{dev,    img.format(), img.usage(), vk::SampleCountFlagBits::e1,
                            extent, img.name(),   shape}
                : gpu_image{
                      dev,          img.format(), img.usage(), extent, image_memory_[place.memory],
                      place.offset, img.name(),   shape};
        std::vector<vk::raii::ImageView> level_views;
        if (img.usage() & vk::ImageUsageFlagBits::eStorage) {
            for (std::uint32_t level = 0; level != shape.mip_levels; ++level) {
                level_views.push_back(
                    create_image_view(dev, image.image(), img.format(), img.name(), {}, level));
            }
        }
        images
            .emplace_back(std::move(image), std::move(level_views), extent,
                          create_image_sampler(dev, img))
            .neighbors = std::move(place.neighbors);
    }
}

void render_graph::update_graphics_passes(const device& dev)
{
    for (auto&& [stage, pass] :
         std::views::zip(nodes<graphics_stage>(), runtime<graphics_stage>())) {
        pass.extent = stage.output_extent(runtime<image_resource>());

        // They are empty at first, but never afterwards, because every stage writes something
        auto formats = stage.output_formats(nodes<image_resource>());
        if (formats == pass.formats) {
            continue;
        }
        pass.formats = std::move(formats);
        if (!stage.shaders_.empty()) {
            pass.pipe = stage.build_graphics_pipeline(dev, nodes<buffer_resource>(), *pass.layout,
                                                      pass.formats);
        }
        if (stage.on_create_) {
            stage.on_create_(pass);
        }
    }
}

void render_graph::rebuild_swapchain_targets(const device& dev, const swapchain& swapch)
{
    create_images(dev, swapch);
    update_graphics_passes(dev);

    const auto refresh_descriptors = [&](const auto& stages, const auto& passes) {
        for (const auto& [stage, pass] : std::views::zip(stages, passes)) {
            if (!stage.image_bindings_.empty() || !stage.storage_image_bindings_.empty()) {
                stage.write_descriptors(dev, pass.descriptors, collect_descriptors(stage));
            }
        }
    };
    refresh_descriptors(nodes<graphics_stage>(), runtime<graphics_stage>());
    refresh_descriptors(nodes<compute_stage>(), runtime<compute_stage>());
}

void render_graph::allocate_buffer(const device& dev, const buffer_resource& buf,
                                   physical_buffer& physical)
{
    physical.capacity = std::max(buf.data().size(), buf.reserved_size_);
    physical.needs_zeros = buf.reserved_size_ != 0;
    physical.buffer.emplace(dev.allocator(), physical.capacity,
                            buf.usage() | vk::BufferUsageFlagBits::eTransferDst,
                            memory_domain::device, buf.name());
    physical.state = {};
}

} // namespace gdemo
