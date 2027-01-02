// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:coronas;

import :device;
import :level_effects;
import :level_shaders;
import :render_graph;
import :scene_view;
import :shader;

import glm;

namespace gdemo
{

/// @brief Draws the glare around the lights of a level.
class coronas
{
public:
    coronas(const device& dev, render_graph& graph, std::vector<level_effects::corona> lights);

    // Stages refer to it
    coronas(coronas&&) = delete;
    coronas& operator=(coronas&&) = delete;

    /// @brief Adds the stages that draw the coronas on top of a picture of the level.
    /// @param picture Its depth is what hides the lights
    /// @return The color with the coronas
    [[nodiscard]] image_version add_stages(render_graph& graph, const scene_view& view,
                                           const scene_images& picture);

    /// @param model_transforms One for each model of the level
    /// @param brightness 0 turns them off
    void update(std::span<const glm::mat4> model_transforms, float brightness);

private:
    shader corona_comp_;
    shader corona_vert_;
    shader corona_frag_;
    node_handle<buffer_resource> buffer_;

    std::vector<level_effects::corona> lights_;
    std::vector<level_effects::corona> placed_; // Where their models are in this frame
    float brightness_ = 1.0f;
};

coronas::coronas(const device& dev, render_graph& graph, std::vector<level_effects::corona> lights)
    : corona_comp_(dev, vk::ShaderStageFlagBits::eCompute, "corona.comp", shaders::corona_comp())
    , corona_vert_(dev, vk::ShaderStageFlagBits::eVertex, "corona.vert", shaders::corona_vert())
    , corona_frag_(dev, vk::ShaderStageFlagBits::eFragment, "corona.frag", shaders::corona_frag())
    , buffer_(graph.add<buffer_resource>("coronas", vk::BufferUsageFlagBits::eStorageBuffer))
    , lights_(std::move(lights))
{
    // Tells the graph the size; update() puts them in place
    buffer_->schedule_upload(std::span<const level_effects::corona>{lights_});
}

image_version coronas::add_stages(render_graph& graph, const scene_view& view,
                                  const scene_images& picture)
{
    const auto count = static_cast<std::uint32_t>(lights_.size());
    if (count == 0) {
        return picture.color;
    }
    const auto set_up = [&](auto& stage) {
        stage->time_as("coronas");
        stage->set_condition(view.when([this] { return brightness_ > 0.0f; }));
        stage->read(view.uniforms);
        stage->bind_buffer(view.uniforms, 0);
        stage->read(buffer_);
        stage->bind_buffer(buffer_, 1);
    };

    auto visibility = graph.add<buffer_resource>(std::format("{}: corona visibility", view.name),
                                                 vk::BufferUsageFlagBits::eStorageBuffer);
    visibility->reserve<float>(count);

    auto fade = graph.add<compute_stage>(std::format("{}: fade coronas", view.name));
    set_up(fade);
    fade->set_shader(corona_comp_);
    fade->bind_buffer(visibility, 2);
    fade->bind_texture(picture.depth, 3);
    fade->set_on_record([count](const compute_pass&, const vk::raii::CommandBuffer& cmd_buf) {
        cmd_buf.dispatch((count + 63) / 64, 1, 1);
    });

    auto draw = graph.add<graphics_stage>(std::format("{}: coronas", view.name));
    set_up(draw);
    draw->add_shader(corona_vert_);
    draw->add_shader(corona_frag_);
    draw->read(fade->write(visibility));
    draw->bind_buffer(visibility, 2);
    draw->set_blend_attachment({
        true,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
        vk::BlendFactor::eZero,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
    });
    draw->add_push_constant_range({vk::ShaderStageFlagBits::eFragment, 0, sizeof(float)});
    draw->set_on_record(
        [this, count](const graphics_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.pushConstants<float>(*pass.layout, vk::ShaderStageFlagBits::eFragment, 0,
                                         brightness_);
            cmd_buf.draw(6 * count, 1, 0, 0);
        });
    return draw->write(picture.color, load_op::load);
}

void coronas::update(std::span<const glm::mat4> model_transforms, float brightness)
{
    brightness_ = brightness;
    if (lights_.empty()) {
        return;
    }
    placed_.assign_range(lights_);
    for (level_effects::corona& c : placed_) {
        c.position = glm::vec3{model_transforms[c.model] * glm::vec4{c.position, 1.0f}};
    }
    buffer_->schedule_upload(std::span<const level_effects::corona>{placed_});
}

} // namespace gdemo
