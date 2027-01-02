// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:level_view;

import :gpu_image;
import :level_geometry;
import :level_mesh;
import :render_graph;
import :scene_view;

import glm;

namespace gdemo
{

/// @brief Push constants of shaders/culling.glsl.
struct culling_constants {
    glm::vec4 area{-1.0f, -1.0f, 1.0f, 1.0f};
    std::uint32_t opaque_face_count = 0;
    std::uint32_t opaque_draw_count = 0;
    std::uint32_t translucent_count = 0;
};

/// @brief Draws the surfaces of a level for one camera, apart from those that it can't see.
/// @details The GPU finds out which ones these are, in two passes. The early one draws what was
/// visible in the last frame. The depth of that hides most of the rest, and the late pass draws
/// what it doesn't hide. So nothing is ever missing, however fast the camera moves.
class level_view
{
public:
    /// @param name Goes into the names of the resources
    /// @param geometry Must outlive the view
    level_view(std::string_view name, render_graph& graph, const level_geometry& geometry);

    // Stages refer to it
    level_view(level_view&&) = delete;
    level_view& operator=(level_view&&) = delete;

    /// @brief Adds the stages that draw the level.
    /// @param view Its name is also that of the drawing stages
    /// @param load What to do with the images at first
    /// @param front Which way the triangles turn that face the camera
    [[nodiscard]] scene_images add_stages(render_graph& graph, const scene_view& view,
                                          const surface_lights& lights, const scene_images& target,
                                          load_op load,
                                          vk::FrontFace front = vk::FrontFace::eClockwise);

    /// @brief What to draw in a frame.
    struct options {
        vk::Extent2D extent;                         // Of the picture
        vk::Rect2D area;                             // The part of it that matters
        std::optional<std::uint32_t> skipped_mirror; // Its faces are left out
        bool culling = true;                         // Otherwise everything is drawn
    };

    /// @brief Moves on to the next frame. Comes after level_geometry::update().
    void update(glm::vec3 eye, const options& opts);

private:
    /// @brief Draw calls, and the indices that culling has picked for the opaque ones.
    struct pass_buffers {
        buffer_resource& commands;
        buffer_resource& indices;
        std::vector<vk::DrawIndexedIndirectCommand> command_data; // Before culling
    };
    [[nodiscard]] static pass_buffers add_buffers(render_graph& graph, std::string_view name,
                                                  const level_geometry& geometry);

    /// @brief Adds the stage that fills a level whose texels hold the farthest depth of their area.
    [[nodiscard]] image_version add_depth_pyramid(render_graph& graph, const scene_view& view,
                                                  const image_version& depth);

    /// @brief Starts the setup of a stage that culls.
    [[nodiscard]] compute_stage& add_culling(render_graph& graph, std::string name,
                                             const shader& comp, const scene_view& view,
                                             const pass_buffers& buffers);

    void draw_opaque(const render_graph& graph, const vk::raii::CommandBuffer& cmd_buf,
                     const pass_buffers& buffers) const;
    void draw_translucent(const render_graph& graph, const vk::raii::CommandBuffer& cmd_buf) const;

    /// @brief Translucent faces that one call draws, because they need the same state.
    struct command_run {
        std::uint32_t first = 0; // Index of a command
        std::uint32_t count = 0;
        bool writes_depth = true;
    };

    const level_geometry& geometry_;
    pass_buffers early_;
    pass_buffers late_; // With the translucent faces
    buffer_resource& visibility_;

    options options_{};
    culling_constants constants_;
    std::vector<command_run> runs_;
    std::vector<std::pair<float, std::uint32_t>> translucent_; // By their distance
};

level_view::pass_buffers level_view::add_buffers(render_graph& graph, std::string_view name,
                                                 const level_geometry& geometry)
{
    using enum vk::BufferUsageFlagBits;
    pass_buffers res{
        .commands = graph.add<buffer_resource>(std::format("{} draw commands", name),
                                               eIndirectBuffer | eStorageBuffer),
        .indices = graph.add<buffer_resource>(std::format("{} indices", name),
                                              eIndexBuffer | eStorageBuffer),
        .command_data = {},
    };
    res.commands.reserve<vk::DrawIndexedIndirectCommand>(geometry.draws().size());
    res.indices.reserve<std::uint32_t>(geometry.mesh().indices.size());
    return res;
}

level_view::level_view(std::string_view name, render_graph& graph, const level_geometry& geometry)
    : geometry_(geometry)
    , early_(add_buffers(graph, std::format("{}: early", name), geometry))
    , late_(add_buffers(graph, std::format("{}: late", name), geometry))
    , visibility_(graph.add<buffer_resource>(std::format("{}: visible faces", name),
                                             vk::BufferUsageFlagBits::eStorageBuffer))
{
    const level_mesh& mesh = geometry.mesh();
    visibility_.reserve<std::uint32_t>(mesh.faces.size()); // At first, nothing is
    // Every translucent batch is a single face
    constants_.opaque_face_count =
        static_cast<std::uint32_t>(mesh.faces.size() - mesh.translucent.size());
    constants_.opaque_draw_count = static_cast<std::uint32_t>(mesh.opaque.size());
}

image_version level_view::add_depth_pyramid(render_graph& graph, const scene_view& view,
                                            const image_version& depth)
{
    auto& pyramid = graph.add<image_resource>(std::format("{}: depth pyramid", view.name),
                                              vk::ImageUsageFlagBits::eStorage |
                                                  vk::ImageUsageFlagBits::eSampled);
    pyramid.format(vk::Format::eR32Sfloat);
    pyramid.halve(1);
    pyramid.add_mip_levels();

    auto& stage = graph.add<compute_stage>(std::format("{}: depth pyramid", view.name));
    stage.time_as("culling");
    stage.set_shader(geometry_.depth_pyramid_shader());
    stage.bind_texture(depth, 0);
    stage.bind_storage_image(pyramid, 1);
    stage.add_push_constant_range({vk::ShaderStageFlagBits::eCompute, 0, sizeof(std::uint32_t)});
    stage.set_on_record([&graph, &pyramid](const compute_pass& pass,
                                           const vk::raii::CommandBuffer& cmd_buf) {
        const vk::Extent2D extent = graph.extent(pyramid);
        for (std::uint32_t level = 0; level != mip_level_count(extent); ++level) {
            if (level != 0) {
                // Each level is made from the one before
                static constexpr vk::MemoryBarrier2 barrier{
                    vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderWrite,
                    vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderRead};
                cmd_buf.pipelineBarrier2(vk::DependencyInfo{{}, 1, &barrier});
            }
            cmd_buf.pushConstants<std::uint32_t>(*pass.layout, vk::ShaderStageFlagBits::eCompute, 0,
                                                 level);
            const auto [width, height] = mip_extent(extent, level);
            cmd_buf.dispatch((width + 7) / 8, (height + 7) / 8, 1);
        }
    });
    return stage.write(pyramid, load_op::discard);
}

compute_stage& level_view::add_culling(render_graph& graph, std::string name, const shader& comp,
                                       const scene_view& view, const pass_buffers& buffers)
{
    auto& stage = graph.add<compute_stage>(name);
    stage.time_as("culling");
    stage.set_shader(comp);
    stage.set_condition([this] { return options_.culling; });
    stage.read(view.uniforms);
    stage.bind_buffer(view.uniforms, 0);
    geometry_.set_up_culling(stage);
    stage.bind_buffer(buffers.commands, 5);
    stage.bind_buffer(buffers.indices, 6);
    stage.bind_buffer(visibility_, 7);
    stage.add_push_constant_range(
        {vk::ShaderStageFlagBits::eCompute, 0, sizeof(culling_constants)});
    return stage;
}

/// @brief Calls shaders/culling.glsl for `count` faces.
static void record_culling(const compute_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                           const culling_constants& constants, std::uint32_t count)
{
    cmd_buf.pushConstants<culling_constants>(*pass.layout, vk::ShaderStageFlagBits::eCompute, 0,
                                             constants);
    cmd_buf.dispatch((count + 63) / 64, 1, 1);
}

scene_images level_view::add_stages(render_graph& graph, const scene_view& view,
                                    const surface_lights& lights, const scene_images& target,
                                    load_op load, vk::FrontFace front)
{
    const auto is_culled = [this] { return options_.culling; };
    const auto add_drawing = [&](std::string name, const buffer_version& commands,
                                 const buffer_version& indices) -> graphics_stage& {
        auto& stage = graph.add<graphics_stage>(name);
        geometry_.set_up(stage, view.uniforms, lights);
        stage.time_as(std::string{view.name});
        stage.set_front_face(front);
        stage.read(commands);
        stage.read(indices, is_culled);
        return stage;
    };

    auto& cull_early = add_culling(graph, std::format("{}: cull early", view.name),
                                   geometry_.cull_early_shader(), view, early_);
    cull_early.set_on_record(
        [this](const compute_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
            record_culling(pass, cmd_buf, constants_, constants_.opaque_face_count);
        });
    const buffer_version drawn_early = cull_early.write(visibility_);

    auto& early = add_drawing(std::format("{}: early", view.name),
                              cull_early.write(early_.commands), cull_early.write(early_.indices));
    early.set_on_record(
        [this, &graph](const graphics_pass&, const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.setScissor(0, options_.area);
            draw_opaque(graph, cmd_buf, early_);
        });
    scene_images picture{.color = early.write(target.color, load),
                         .depth = early.write(target.depth, load)};

    const image_version pyramid = add_depth_pyramid(graph, view, picture.depth);
    auto& cull_late = add_culling(graph, std::format("{}: cull late", view.name),
                                  geometry_.cull_late_shader(), view, late_);
    cull_late.bind_texture(pyramid, 8);
    cull_late.set_on_record(
        [this](const compute_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
            record_culling(pass, cmd_buf, constants_,
                           constants_.opaque_face_count + constants_.translucent_count);
        });
    std::ignore = cull_late.write(drawn_early); // For the next frame

    auto& late = add_drawing(std::format("{}: late", view.name), cull_late.write(late_.commands),
                             cull_late.write(late_.indices));
    late.set_on_record(
        [this, &graph](const graphics_pass&, const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.setScissor(0, options_.area);
            if (options_.culling) {
                draw_opaque(graph, cmd_buf, late_);
            }
            draw_translucent(graph, cmd_buf);
        });
    return {.color = late.write(picture.color, load_op::load),
            .depth = late.write(picture.depth, load_op::load)};
}

/// @return The draw call for a batch of the mesh
/// @param draw Index into level_geometry::draws()
[[nodiscard]] static vk::DrawIndexedIndirectCommand to_command(const level_mesh::batch& batch,
                                                               std::size_t draw) noexcept
{
    return {batch.index_count, 1, batch.first_index, 0, static_cast<std::uint32_t>(draw)};
}

void level_view::update(glm::vec3 eye, const options& opts)
{
    options_ = opts;
    const level_mesh& mesh = geometry_.mesh();
    const auto opaque =
        std::views::enumerate(mesh.opaque) | std::views::transform([&](const auto& entry) {
            const auto& [i, batch] = entry;
            auto command = to_command(batch, i);
            if (opts.culling) {
                command.indexCount = 0; // The shaders count the ones that they pick
            }
            return command;
        });
    early_.command_data.assign_range(opaque);
    late_.command_data.assign_range(opaque); // Only used for culling

    // Blending needs the farthest ones first
    translucent_.clear();
    for (const auto [i, batch] : std::views::enumerate(mesh.translucent)) {
        if (!opts.skipped_mirror || batch.mirror != opts.skipped_mirror) {
            const glm::vec4 center{batch.center, 1.0f};
            const glm::vec3 d = glm::vec3{geometry_.model_transform(batch.model) * center} - eye;
            translucent_.emplace_back(glm::dot(d, d), static_cast<std::uint32_t>(i));
        }
    }
    std::ranges::sort(translucent_, [](const auto& lhs, const auto& rhs) {
        return std::tie(rhs.first, lhs.second) < std::tie(lhs.first, rhs.second);
    });

    runs_.clear();
    for (const std::uint32_t i : std::views::values(translucent_)) {
        // They are sorted, so depth is only there for the effects, which come later. What is behind
        // glass or in water should show.
        const level_mesh::batch& batch = mesh.translucent[i];
        const bool writes_depth = !batch.see_through;
        if (runs_.empty() || runs_.back().writes_depth != writes_depth) {
            runs_.push_back({.first = static_cast<std::uint32_t>(late_.command_data.size()),
                             .writes_depth = writes_depth});
        }
        ++runs_.back().count;
        late_.command_data.push_back(to_command(batch, mesh.opaque.size() + i));
    }

    for (pass_buffers* buffers : {&early_, &late_}) {
        buffers->commands.schedule_upload(
            std::span<const vk::DrawIndexedIndirectCommand>{buffers->command_data});
    }

    const glm::vec2 size{static_cast<float>(opts.extent.width),
                         static_cast<float>(opts.extent.height)};
    const glm::vec2 first{static_cast<float>(opts.area.offset.x),
                          static_cast<float>(opts.area.offset.y)};
    const glm::vec2 last = first + glm::vec2{static_cast<float>(opts.area.extent.width),
                                             static_cast<float>(opts.area.extent.height)};
    constants_.area = {2.0f * first / size - 1.0f, 2.0f * last / size - 1.0f};
    constants_.translucent_count = static_cast<std::uint32_t>(translucent_.size());
}

static constexpr std::uint32_t command_stride = sizeof(vk::DrawIndexedIndirectCommand);

void level_view::draw_opaque(const render_graph& graph, const vk::raii::CommandBuffer& cmd_buf,
                             const pass_buffers& buffers) const
{
    const auto& indices = options_.culling ? buffers.indices : geometry_.index_buffer();
    cmd_buf.bindIndexBuffer(graph.buffer(indices), 0, vk::IndexType::eUint32);
    cmd_buf.drawIndexedIndirect(graph.buffer(buffers.commands), 0, constants_.opaque_draw_count,
                                command_stride);
}

void level_view::draw_translucent(const render_graph& graph,
                                  const vk::raii::CommandBuffer& cmd_buf) const
{
    cmd_buf.bindIndexBuffer(graph.buffer(geometry_.index_buffer()), 0, vk::IndexType::eUint32);
    for (const command_run& run : runs_) {
        cmd_buf.setDepthWriteEnable(run.writes_depth);
        cmd_buf.drawIndexedIndirect(graph.buffer(late_.commands),
                                    vk::DeviceSize{run.first} * command_stride, run.count,
                                    command_stride);
    }
}

} // namespace gdemo
