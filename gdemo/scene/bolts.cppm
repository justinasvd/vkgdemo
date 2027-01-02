// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:bolts;

import :device;
import :level_effects;
import :level_shaders;
import :render_graph;
import :scene_view;
import :shader;

namespace gdemo
{

/// @brief Draws lightning and laser beams.
class bolts
{
public:
    /// @param list Laser beams come last
    bolts(const device& dev, render_graph& graph, std::vector<level_effects::bolt> list);

    // Stages refer to it
    bolts(bolts&&) = delete;
    bolts& operator=(bolts&&) = delete;

    /// @brief Adds the stage that draws the bolts on top of a picture of the level.
    /// @param picture Its depth is what hides the bolts
    /// @return The color with the bolts
    [[nodiscard]] image_version add_stages(render_graph& graph, const scene_view& view,
                                           const scene_images& picture);

    void update(std::chrono::duration<float> time, bool is_enabled);

private:
    shader bolt_vert_;
    shader bolt_frag_;
    node_handle<buffer_resource> buffer_;
    std::vector<level_effects::bolt> list_;
    std::vector<level_effects::bolt> current_; // What they are like in this frame
    bool is_enabled_ = true;
};

bolts::bolts(const device& dev, render_graph& graph, std::vector<level_effects::bolt> list)
    : bolt_vert_(dev, vk::ShaderStageFlagBits::eVertex, "bolt.vert", shaders::bolt_vert())
    , bolt_frag_(dev, vk::ShaderStageFlagBits::eFragment, "bolt.frag", shaders::bolt_frag())
    , buffer_(graph.add<buffer_resource>("bolts", vk::BufferUsageFlagBits::eStorageBuffer))
    , list_(std::move(list))
{
    // Tells the graph the size; update() does the rest
    buffer_->schedule_upload(std::span<const level_effects::bolt>{list_});
}

image_version bolts::add_stages(render_graph& graph, const scene_view& view,
                                const scene_images& picture)
{
    if (list_.empty()) {
        return picture.color;
    }
    auto stage = graph.add<graphics_stage>(std::format("{}: bolts", view.name));
    stage->time_as("bolts");
    stage->set_condition(view.when([this] { return is_enabled_; }));
    stage->read(view.uniforms);
    stage->bind_buffer(view.uniforms, 0);
    stage->read(buffer_);
    stage->bind_buffer(buffer_, 1);
    stage->bind_texture(picture.depth, 2);
    stage->add_shader(bolt_vert_);
    stage->add_shader(bolt_frag_);
    stage->set_blend_attachment({
        true,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
        vk::BlendFactor::eZero,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
    });

    const auto count = static_cast<std::uint32_t>(list_.size());
    const auto arc_count = static_cast<std::uint32_t>(
        std::ranges::count_if(list_, std::not_fn(&level_effects::bolt::is_laser)));
    stage->set_on_record([count, arc_count](const graphics_pass&,
                                            const vk::raii::CommandBuffer& cmd_buf) {
        // Mirrors shaders/bolt.vert: the trunk, and then the branches
        static constexpr std::uint32_t arc_segments = 48 + 7 * 12;
        cmd_buf.draw(6 * arc_segments, arc_count, 0, 0);
        cmd_buf.draw(6, count - arc_count, 0, arc_count);
    });
    return stage->write(picture.color, load_op::load);
}

void bolts::update(std::chrono::duration<float> time, bool is_enabled)
{
    is_enabled_ = is_enabled;
    if (list_.empty() || !is_enabled) {
        return;
    }
    current_.assign_range(list_ | std::views::transform([time](const level_effects::bolt& b) {
                              return b.at(time);
                          }));
    buffer_->schedule_upload(std::span<const level_effects::bolt>{current_});
}

} // namespace gdemo
