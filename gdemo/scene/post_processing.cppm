// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:post_processing;

import :device;
import :level_shaders;
import :render_graph;
import :scene_view;
import :shader;

namespace gdemo
{

/// @brief Push constants of shaders/tonemap.frag.
struct tonemap_constants {
    float exposure; // A factor
    float bloom_share;
};

/// @brief Turns the light in a scene into what the display shows: bloom and tone mapping.
class post_processing
{
public:
    explicit post_processing(const device& dev);

    // Stages refer to it
    post_processing(post_processing&&) = delete;
    post_processing& operator=(post_processing&&) = delete;

    /// @param scene In hdr_format
    /// @return The target with the picture on it
    [[nodiscard]] image_version add_stages(render_graph& graph, const image_version& scene,
                                           const image_version& target);

    /// @param exposure In stops: each one doubles the light
    /// @param bloom The share of the light that is spread around; 0 turns it off
    void update(float exposure, float bloom) noexcept
    {
        constants_ = {.exposure = std::exp2(exposure), .bloom_share = bloom};
    }

private:
    [[nodiscard]] image_version add_bloom(render_graph& graph, const image_version& scene);

    shader fullscreen_vert_;
    shader bloom_down_frag_;
    shader bloom_up_frag_;
    shader tonemap_frag_;
    tonemap_constants constants_{.exposure = 1.0f, .bloom_share = 0.0f};
};

post_processing::post_processing(const device& dev)
    : fullscreen_vert_(dev, vk::ShaderStageFlagBits::eVertex, "fullscreen.vert",
                       shaders::fullscreen_vert())
    , bloom_down_frag_(dev, vk::ShaderStageFlagBits::eFragment, "bloom_down.frag",
                       shaders::bloom_down_frag())
    , bloom_up_frag_(dev, vk::ShaderStageFlagBits::eFragment, "bloom_up.frag",
                     shaders::bloom_up_frag())
    , tonemap_frag_(dev, vk::ShaderStageFlagBits::eFragment, "tonemap.frag",
                    shaders::tonemap_frag())
{
}

image_version post_processing::add_bloom(render_graph& graph, const image_version& scene)
{
    const auto set_up_bloom = [this](node_handle<graphics_stage>& stage, const shader& frag) {
        stage->add_shader(fullscreen_vert_);
        stage->add_shader(frag);
        stage->time_as("bloom");
        stage->set_condition([this] { return constants_.bloom_share > 0.0f; });
    };

    // The smallest image is 1/64 of the size, so the glow reaches far with few samples
    static constexpr std::uint32_t bloom_levels = 6;
    std::vector<image_version> levels;
    for (std::uint32_t i = 0; i != bloom_levels; ++i) {
        auto image = graph.add<image_resource>(std::format("bloom 1/{}", 2u << i),
                                               vk::ImageUsageFlagBits::eColorAttachment |
                                                   vk::ImageUsageFlagBits::eSampled);
        image->format(hdr_format);
        image->halve(i + 1);

        auto stage = graph.add<graphics_stage>(std::format("bloom down to 1/{}", 2u << i));
        set_up_bloom(stage, bloom_down_frag_);
        stage->bind_texture(i == 0 ? scene : levels.back(), 0);
        stage->add_push_constant_range(
            {vk::ShaderStageFlagBits::eFragment, 0, sizeof(std::uint32_t)});
        const std::uint32_t is_first = i == 0;
        stage->set_on_record([is_first](const graphics_pass& pass,
                                        const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.pushConstants<std::uint32_t>(*pass.layout, vk::ShaderStageFlagBits::eFragment,
                                                 0, is_first);
            cmd_buf.draw(3, 1, 0, 0);
        });
        levels.push_back(stage->write(image, load_op::discard));
    }

    // Back up again. Each level takes in all the smaller ones.
    image_version bloom = levels.back();
    for (std::uint32_t i = bloom_levels - 1; i-- != 0;) {
        auto stage = graph.add<graphics_stage>(std::format("bloom up to 1/{}", 2u << i));
        set_up_bloom(stage, bloom_up_frag_);
        stage->bind_texture(bloom, 0);
        stage->set_blend_attachment({
            true,
            vk::BlendFactor::eSrcAlpha,
            vk::BlendFactor::eOneMinusSrcAlpha,
            vk::BlendOp::eAdd,
            vk::BlendFactor::eOne,
            vk::BlendFactor::eZero,
            vk::BlendOp::eAdd,
        });
        stage->set_on_record([](const graphics_pass&, const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.draw(3, 1, 0, 0);
        });
        bloom = stage->write(levels[i], load_op::load);
    }

    return bloom;
}

image_version post_processing::add_stages(render_graph& graph, const image_version& scene,
                                          const image_version& target)
{
    const image_version bloom = add_bloom(graph, scene);

    auto tonemap = graph.add<graphics_stage>("tone mapping");
    tonemap->add_shader(fullscreen_vert_);
    tonemap->add_shader(tonemap_frag_);
    tonemap->bind_texture(scene, 0);
    tonemap->bind_texture(bloom, 1);
    tonemap->add_push_constant_range(
        {vk::ShaderStageFlagBits::eFragment, 0, sizeof(tonemap_constants)});
    tonemap->set_on_record([this](const graphics_pass& pass,
                                  const vk::raii::CommandBuffer& cmd_buf) {
        cmd_buf.pushConstants<tonemap_constants>(*pass.layout, vk::ShaderStageFlagBits::eFragment,
                                                 0, constants_);
        cmd_buf.draw(3, 1, 0, 0);
    });
    return tonemap->write(target, load_op::discard);
}

} // namespace gdemo
