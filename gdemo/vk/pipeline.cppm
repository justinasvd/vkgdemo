// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:pipeline;

import :device;
import :shader;

namespace gdemo
{

/// @brief Fixed-function state that varies between stages.
export struct pipeline_options {
    bool depth_test = false;
    bool depth_clamp = false;
    vk::FrontFace front_face = vk::FrontFace::eClockwise;
};

/// @brief The formats of what a pipeline draws to.
export struct attachment_formats {
    std::vector<vk::Format> color;
    vk::Format depth = vk::Format::eUndefined;
    vk::Format stencil = vk::Format::eUndefined;

    /// @return It refers to this object
    [[nodiscard]] vk::PipelineRenderingCreateInfo create_info() const noexcept
    {
        return {0, static_cast<std::uint32_t>(color.size()), color.data(), depth, stencil};
    }
};

/// @brief Creates a pipeline for dynamic rendering that draws triangles.
/// @param blend_attachment Applies to all the color attachments
/// @param extent Fixed, so the pipeline has to be recreated when the size changes. The scissor is
/// dynamic, and so is whether depth is written.
/// @param name Shown by debuggers
[[nodiscard]] vk::raii::Pipeline create_graphics_pipeline(
    const device& dev, std::span<const vk::VertexInputAttributeDescription> attribute_bindings,
    std::span<const vk::VertexInputBindingDescription> vertex_bindings,
    std::span<const vk::PipelineShaderStageCreateInfo> shaders,
    vk::PipelineColorBlendAttachmentState blend_attachment, vk::Extent2D extent,
    vk::PipelineLayout pipeline_layout, const attachment_formats& formats,
    const pipeline_options& opts, api_c_str name)
{
    const vk::PipelineVertexInputStateCreateInfo vertex_input{
        {},
        static_cast<std::uint32_t>(vertex_bindings.size()),
        vertex_bindings.data(),
        static_cast<std::uint32_t>(attribute_bindings.size()),
        attribute_bindings.data(),
    };

    const vk::PipelineInputAssemblyStateCreateInfo input_assembly{
        {},
        vk::PrimitiveTopology::eTriangleList,
        false,
    };

    const vk::PipelineDepthStencilStateCreateInfo depth_stencil{
        {},
        opts.depth_test,
        false, // Dynamic
        vk::CompareOp::eLessOrEqual,
    };

    const vk::PipelineRasterizationStateCreateInfo rasterization_state{
        {},
        opts.depth_clamp,
        false,
        vk::PolygonMode::eFill,
        vk::CullModeFlagBits::eBack,
        opts.front_face,
        {},
        {},
        {},
        {},
        1.0f,
    };

    const vk::PipelineMultisampleStateCreateInfo multisample_state{
        {},
        vk::SampleCountFlagBits::e1,
        {},
        1.0f,
    };

    blend_attachment.colorWriteMask =
        vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
        vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;

    const std::vector blend_attachments(formats.color.size(), blend_attachment);
    const vk::PipelineColorBlendStateCreateInfo blend_state{
        {},
        {},
        vk::LogicOp::eClear,
        static_cast<std::uint32_t>(blend_attachments.size()),
        blend_attachments.data(),
    };

    const vk::Viewport viewport{
        0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height),
        0.0f, 1.0f,
    };

    const vk::PipelineViewportStateCreateInfo viewport_state{
        {}, 1, &viewport, 1, nullptr,
    };

    static constexpr std::array dynamic_states{vk::DynamicState::eScissor,
                                               vk::DynamicState::eDepthWriteEnable};
    const vk::PipelineDynamicStateCreateInfo dynamic_state{
        {}, static_cast<std::uint32_t>(dynamic_states.size()), dynamic_states.data()};

    const vk::PipelineRenderingCreateInfo rendering_ci = formats.create_info();
    const vk::GraphicsPipelineCreateInfo pipeline_ci{
        {},
        static_cast<std::uint32_t>(shaders.size()),
        shaders.data(),
        &vertex_input,
        &input_assembly,
        nullptr,
        &viewport_state,
        &rasterization_state,
        &multisample_state,
        &depth_stencil,
        &blend_state,
        &dynamic_state,
        pipeline_layout,
        nullptr, // No render pass
        0,
        nullptr,
        0,
        &rendering_ci,
    };

    return dev.named(dev.handle().createGraphicsPipeline(nullptr, pipeline_ci), name);
}

/// @param name Shown by debuggers
[[nodiscard]] vk::raii::Pipeline create_compute_pipeline(const device& dev, const shader& sh,
                                                         vk::PipelineLayout pipeline_layout,
                                                         api_c_str name)
{
    const vk::ComputePipelineCreateInfo pipeline_ci{
        {},
        vk::PipelineShaderStageCreateInfo{{}, sh.type(), sh.handle(), sh.entry_point().c_str()},
        pipeline_layout,
    };
    return dev.named(dev.handle().createComputePipeline(nullptr, pipeline_ci), name);
}

} // namespace gdemo
