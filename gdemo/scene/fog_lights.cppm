// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:fog_lights;

import :device;
import :level_effects;
import :level_shaders;
import :render_graph;
import :scene_view;
import :shader;

namespace gdemo
{

/// @brief Draws the balls of glowing fog in a level.
class fog_lights
{
public:
    fog_lights(const device& dev, render_graph& graph,
               std::vector<level_effects::fog_light> lights);

    // Stages refer to it
    fog_lights(fog_lights&&) = delete;
    fog_lights& operator=(fog_lights&&) = delete;

    /// @brief Adds the stage that draws the fog on top of a picture of the level.
    /// @param picture Its depth is what hides the fog
    /// @return The color with the fog
    [[nodiscard]] image_version add_stages(render_graph& graph, const scene_view& view,
                                           const scene_images& picture);

    void enable(bool flag) noexcept { is_enabled_ = flag; }

private:
    shader fog_light_vert_;
    shader fog_light_frag_;
    node_handle<buffer_resource> buffer_;
    std::vector<level_effects::fog_light> lights_;
    bool is_enabled_ = true;
};

fog_lights::fog_lights(const device& dev, render_graph& graph,
                       std::vector<level_effects::fog_light> lights)
    : fog_light_vert_(dev, vk::ShaderStageFlagBits::eVertex, "fog_light.vert",
                      shaders::fog_light_vert())
    , fog_light_frag_(dev, vk::ShaderStageFlagBits::eFragment, "fog_light.frag",
                      shaders::fog_light_frag())
    , buffer_(graph.add<buffer_resource>("fog lights", vk::BufferUsageFlagBits::eStorageBuffer))
    , lights_(std::move(lights))
{
    buffer_->schedule_upload(std::span<const level_effects::fog_light>{lights_});
}

image_version fog_lights::add_stages(render_graph& graph, const scene_view& view,
                                     const scene_images& picture)
{
    if (lights_.empty()) {
        return picture.color;
    }
    auto stage = graph.add<graphics_stage>(std::format("{}: fog lights", view.name));
    stage->time_as("fog lights");
    stage->set_condition(view.when([this] { return is_enabled_; }));
    stage->read(view.uniforms);
    stage->bind_buffer(view.uniforms, 0);
    stage->read(buffer_);
    stage->bind_buffer(buffer_, 1);
    stage->bind_texture(picture.depth, 2);
    stage->add_shader(fog_light_vert_);
    stage->add_shader(fog_light_frag_);
    stage->set_blend_attachment({
        true,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
        vk::BlendFactor::eZero,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
    });
    stage->set_on_record([count = static_cast<std::uint32_t>(lights_.size())](
                             const graphics_pass&, const vk::raii::CommandBuffer& cmd_buf) {
        cmd_buf.draw(6 * count, 1, 0, 0);
    });
    return stage->write(picture.color, load_op::load);
}

} // namespace gdemo
