// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:level_scene;

import :bolts;
import :camera;
import :coronas;
import :device;
import :fog_lights;
import :level;
import :level_effects;
import :level_geometry;
import :level_lights;
import :level_mesh;
import :level_view;
import :lighting;
import :mirrors;
import :particles;
import :post_processing;
import :render_graph;
import :scene_view;

import glm;

namespace gdemo
{

/// @brief How the picture is developed from the light in the level.
export struct picture_settings {
    float exposure = 0.0f; // In stops: each one doubles the light
    float bloom = 0.1f;    // The share of the light that is spread around; 0 turns it off
    float coronas = 1.0f;  // How bright they are; 0 turns them off
    // How much brighter than their textures lava, lamps, screens and the sky are. The original
    // showed the plain textures.
    float surface_glow = 0.0f;
    bool particles = true;
    bool bolts = true;   // And the light that they give off
    bool lights = true;  // Otherwise there are only the lightmaps
    bool shadows = true; // Otherwise the static lights stay in the lightmaps
    bool culling = true; // Changes nothing but the time that it takes
};

/// @brief What the simulation wants to show.
export struct frame_view {
    camera eye;
    std::chrono::duration<float> time; // Drives the lights, the sky, textures and liquids

    // One for each model of the level. The identity leaves a model where the level has it.
    std::span<const glm::mat4> model_transforms;

    std::span<const signal> signals; // For the effects that wait for one

    picture_settings picture;
};

/// @brief A level with everything that belongs to its picture.
/// @details This is where the features meet. Each of them adds its own stages to the graph, and
/// knows nothing of the others.
export class [[nodiscard("level_scene is what the stages of the graph refer to")]] level_scene
{
public:
    /// @param graph Must outlive the scene, and not be rendered any more once the scene is gone
    level_scene(const device& dev, render_graph& graph, level_mesh mesh, level_lights lights,
                level_effects effects);

    // Stages refer to it
    level_scene(level_scene&&) = delete;
    level_scene& operator=(level_scene&&) = delete;

    /// @brief What the shaders need from the device.
    [[nodiscard]] static vk::PhysicalDeviceFeatures required_features() noexcept
    {
        vk::PhysicalDeviceFeatures res;
        res.shaderClipDistance = true;
        res.depthClamp = true;
        res.multiDrawIndirect = true;
        res.drawIndirectFirstInstance = true;
        res.shaderStorageImageArrayDynamicIndexing = true;
        return res;
    }

    /// @brief Adds all the stages. Call it once, with the graph of the constructor.
    /// @param target Gets covered by the picture
    /// @return The target with the picture on it
    [[nodiscard]] image_version add_stages(render_graph& graph, const image_version& target);

    /// @brief Comes before the graph is rendered.
    /// @param view Its transforms must stay valid until then
    /// @param extent The size of the picture
    void update(const frame_view& view, vk::Extent2D extent);

private:
    void update_uniforms(const frame_view& view, vk::Extent2D extent);

    buffer_resource& uniform_buffer_;
    level_geometry geometry_;
    level_view level_view_;
    lighting lighting_;
    mirrors mirrors_;
    particles particles_;
    fog_lights fog_lights_;
    bolts bolts_;
    coronas coronas_;
    post_processing post_processing_;

    frame_uniforms uniforms_{};
    std::optional<std::chrono::duration<float>> last_time_; // Of the previous frame_view
};

level_scene::level_scene(const device& dev, render_graph& graph, level_mesh mesh,
                         level_lights lights, level_effects effects)
    : uniform_buffer_(
          graph.add<buffer_resource>("frame uniforms", vk::BufferUsageFlagBits::eUniformBuffer))
    , geometry_(dev, graph, std::move(mesh))
    , level_view_("level", graph, geometry_)
    , lighting_(dev, graph, geometry_, std::move(lights))
    , mirrors_(dev, graph, geometry_)
    , particles_(dev, graph, std::move(effects.emitters), std::move(effects.triggers))
    , fog_lights_(dev, graph, std::move(effects.fog_lights))
    , bolts_(dev, graph, std::move(effects.bolts))
    , coronas_(dev, graph, std::move(effects.coronas))
    , post_processing_(dev)
{
    // Tells the graph the size; update() fills them in
    uniform_buffer_.schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});
}

image_version level_scene::add_stages(render_graph& graph, const image_version& target)
{
    auto& color = graph.add<image_resource>("scene", vk::ImageUsageFlagBits::eColorAttachment |
                                                         vk::ImageUsageFlagBits::eSampled);
    color.format(hdr_format);

    auto& depth =
        graph.add<image_resource>("depth buffer", vk::ImageUsageFlagBits::eDepthStencilAttachment |
                                                      vk::ImageUsageFlagBits::eSampled);
    depth.format(vk::Format::eD32Sfloat);

    const auto add_effects = [&](const scene_view& view, scene_images picture) {
        picture.color = particles_.add_stages(graph, view, picture);
        picture.color = fog_lights_.add_stages(graph, view, picture);
        picture.color = bolts_.add_stages(graph, view, picture);
        return coronas_.add_stages(graph, view, picture);
    };

    const surface_lights lights = lighting_.add_stages(graph);

    scene_images picture{.color = color, .depth = depth};
    load_op load = load_op::clear;
    if (!geometry_.mesh().mirrors.empty()) {
        // First the level as the mirror shows it, then the mirror with this image on it, and then
        // the level around it
        const scene_images reflection = mirrors_.add_reflection(graph, lights, picture.depth);
        picture.depth = reflection.depth;
        picture = mirrors_.add_surface(graph, add_effects(mirrors_.reflected_view(), reflection),
                                       uniform_buffer_, lights, picture);
        load = load_op::load;
    }

    const scene_view view{.name = "level", .uniforms = uniform_buffer_};
    picture = level_view_.add_stages(graph, view, lights, picture, load);
    return post_processing_.add_stages(graph, add_effects(view, picture), target);
}

void level_scene::update(const frame_view& view, vk::Extent2D extent)
{
    geometry_.update(view.model_transforms, view.time);
    update_uniforms(view, extent);
    mirrors_.update(uniforms_, extent, view.picture.culling);
    level_view_.update(uniforms_.eye, {.extent = extent,
                                       .area = {{}, extent},
                                       .skipped_mirror = mirrors_.visible(),
                                       .culling = view.picture.culling});
    const std::array views{&std::as_const(uniforms_), &mirrors_.uniforms()};
    lighting_.update(view.time, uniforms_.light_mode, view.picture.bolts,
                     std::span{views}.first(mirrors_.visible() ? 2 : 1));
    particles_.enable(view.picture.particles);
    particles_.update(view.signals);
    fog_lights_.enable(view.picture.lights);
    bolts_.update(view.time, view.picture.bolts);
    coronas_.update(view.model_transforms, view.picture.coronas);
    post_processing_.update(view.picture.exposure, view.picture.bloom);
}

void level_scene::update_uniforms(const frame_view& view, vk::Extent2D extent)
{
    const auto [width, height] = extent;
    uniforms_.view_proj =
        view.eye.view_projection(static_cast<float>(width) / static_cast<float>(height));
    uniforms_.eye = glm::vec4{view.eye.viewpoint.position, 1.0f};

    // Turning the sky is the same as turning the view direction the other way
    const level_mesh& mesh = geometry_.mesh();
    const float angle = -glm::radians(mesh.sky_degrees_per_minute * view.time.count() / 60.0f);
    uniforms_.sky_rotation = glm::mat3x4{glm::rotate(glm::mat4{1.0f}, angle, mesh.sky_axis)};

    const auto styles = light_style_intensities(view.time);
    static_assert(sizeof(styles) == sizeof(uniforms_.light_styles));
    std::memcpy(&uniforms_.light_styles, &styles, sizeof(styles));

    // Genesis3D ties it to the frame rate, so there is no right value
    static constexpr std::chrono::duration<float> wave_period{2.0f};
    uniforms_.wave_phase =
        2.0f * std::numbers::pi_v<float> * std::fmod(view.time / wave_period, 1.0f);

    uniforms_.clip_plane = glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}; // Everything is in front of it
    uniforms_.near_plane = view.eye.near_plane;
    uniforms_.far_plane = view.eye.far_plane;

    // Whatever fades has got there after a jump in time
    static constexpr std::chrono::duration<float> max_step{0.5f};
    const auto step = view.time - last_time_.value_or(view.time - 2.0f * max_step);
    const bool is_jump = step < step.zero() || step > max_step;
    uniforms_.time_step = is_jump ? 1e6f : step.count();
    last_time_ = view.time;
    uniforms_.time = view.time.count();
    uniforms_.light_mode = !view.picture.lights    ? light_mode::baked
                           : !view.picture.shadows ? light_mode::unshadowed
                                                   : light_mode::shadowed;
    uniforms_.surface_glow = view.picture.surface_glow;

    uniform_buffer_.schedule_upload(std::span<const frame_uniforms>{&uniforms_, 1});
}

} // namespace gdemo
