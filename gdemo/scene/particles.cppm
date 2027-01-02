// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:particles;

import :device;
import :level;
import :level_effects;
import :level_shaders;
import :mechanism;
import :noise;
import :render_graph;
import :scene_view;
import :shader;

namespace gdemo
{

/// @brief What shaders/particles.comp makes of a particle, in std430.
struct particle {
    std::array<float, 12> data; // Only shaders read it
};

/// @brief Push constants of shaders/particle_sort.comp.
struct sort_constants {
    enum class step : std::uint32_t { sort_local, merge_local, flip, halve } kind;
    std::uint32_t block;
};

/// @brief How many particles one workgroup of shaders/particle_sort.comp sorts.
static constexpr std::uint32_t sort_part = 256;

/// @brief Simulates and draws smoke, flames, sparks and bubbles, all on the GPU.
class particles
{
public:
    particles(const device& dev, render_graph& graph,
              std::vector<level_effects::emitter> emitters, std::vector<std::string> triggers);

    // Stages refer to it
    particles(particles&&) = delete;
    particles& operator=(particles&&) = delete;

    /// @brief Adds the stages that draw the particles into a picture of the level.
    /// @param picture Its depth is what hides the particles
    /// @return The color with the particles
    [[nodiscard]] image_version add_stages(render_graph& graph, const scene_view& view,
                                           const scene_images& picture);

    void enable(bool flag) noexcept { is_enabled_ = flag; }

    /// @brief Starts the bursts that wait for one of the signals.
    void update(std::span<const signal> signals);

private:
    shader particles_comp_;
    shader particle_sort_comp_;
    shader particles_vert_;
    shader particles_frag_;
    node_handle<buffer_resource> emitter_buffer_;
    node_handle<buffer_resource> slot_buffer_;
    node_handle<texture_resource> noise_;

    std::vector<level_effects::emitter> emitters_;
    std::vector<std::string> triggers_; // One for each emitter
    std::optional<motion_time> last_signal_; // That was looked at
    // The emitter of each particle, and padding, because only powers of two can be sorted
    std::vector<std::uint32_t> slot_emitters_;
    bool is_enabled_ = true;
};

static constexpr std::uint32_t noise_size = 256;

particles::particles(const device& dev, render_graph& graph,
                     std::vector<level_effects::emitter> emitters,
                     std::vector<std::string> triggers)
    : particles_comp_(dev, vk::ShaderStageFlagBits::eCompute, "particles.comp",
                      shaders::particles_comp())
    , particle_sort_comp_(dev, vk::ShaderStageFlagBits::eCompute, "particle_sort.comp",
                          shaders::particle_sort_comp())
    , particles_vert_(dev, vk::ShaderStageFlagBits::eVertex, "particles.vert",
                      shaders::particles_vert())
    , particles_frag_(dev, vk::ShaderStageFlagBits::eFragment, "particles.frag",
                      shaders::particles_frag())
    , emitter_buffer_(graph.add<buffer_resource>("particle emitters",
                                                 vk::BufferUsageFlagBits::eStorageBuffer))
    , slot_buffer_(
          graph.add<buffer_resource>("particle slots", vk::BufferUsageFlagBits::eStorageBuffer))
    , noise_(graph.add<texture_resource>("noise", vk::Format::eR8G8Unorm,
                                         vk::Extent2D{noise_size, noise_size}))
    , emitters_(std::move(emitters))
    , triggers_(std::move(triggers))
{
    for (const auto [i, e] : std::views::enumerate(emitters_)) {
        slot_emitters_.append_range(
            std::views::repeat(static_cast<std::uint32_t>(i), e.slot_count));
    }
    if (!slot_emitters_.empty()) {
        static constexpr std::uint32_t no_emitter = ~0u;
        slot_emitters_.resize(
            std::max(std::bit_ceil(slot_emitters_.size()), std::size_t{sort_part}), no_emitter);
    }
    emitter_buffer_->schedule_upload(std::span<const level_effects::emitter>{emitters_});
    slot_buffer_->schedule_upload(std::span<const std::uint32_t>{slot_emitters_});
    noise_->schedule_upload(cloud_noise(noise_size));
}

void particles::update(std::span<const signal> signals)
{
    const auto seen = last_signal_;
    bool has_changed = false;
    for (const signal& s : signals) {
        if (s.name.empty() || s.last <= seen) {
            continue;
        }
        last_signal_ = std::max(last_signal_, s.last);
        const auto time = static_cast<float>(s.last->count());
        for (auto&& [e, trigger] : std::views::zip(emitters_, triggers_)) {
            // Particles of the last burst would vanish if it started over too early
            const bool is_done = time > e.burst_begin + e.burst_length + e.max_life;
            if (trigger == s.name && is_done) {
                e.burst_begin = time;
                has_changed = true;
            }
        }
    }
    if (has_changed) {
        emitter_buffer_->schedule_upload(std::span<const level_effects::emitter>{emitters_});
    }
}

/// @brief Sorts the whole list with shaders/particle_sort.comp.
/// @param count A power of two, and at least sort_part
static void record_sort(const compute_pass& pass, const vk::raii::CommandBuffer& cmd_buf,
                        std::uint32_t count)
{
    using enum sort_constants::step;
    const auto dispatch = [&](sort_constants constants) {
        if (constants.kind != sort_local) {
            // After the previous step
            static constexpr vk::MemoryBarrier2 barrier{
                vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderWrite,
                vk::PipelineStageFlagBits2::eComputeShader,
                vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite};
            cmd_buf.pipelineBarrier2(vk::DependencyInfo{{}, 1, &barrier});
        }
        cmd_buf.pushConstants<sort_constants>(*pass.layout, vk::ShaderStageFlagBits::eCompute, 0,
                                              constants);
        cmd_buf.dispatch(count / sort_part, 1, 1);
    };

    dispatch({sort_local, sort_part});
    for (std::uint32_t block = 2 * sort_part; block <= count; block *= 2) {
        dispatch({flip, block});
        for (std::uint32_t half = block / 2; half > sort_part; half /= 2) {
            dispatch({halve, half});
        }
        dispatch({merge_local, sort_part});
    }
}

image_version particles::add_stages(render_graph& graph, const scene_view& view,
                                    const scene_images& picture)
{
    const auto count = static_cast<std::uint32_t>(slot_emitters_.size());
    if (count == 0) {
        return picture.color;
    }
    const auto set_up = [&](auto& stage) {
        stage->time_as("particles");
        stage->set_condition(view.when([this] { return is_enabled_; }));
        stage->read(view.uniforms);
        stage->bind_buffer(view.uniforms, 0);
    };
    const auto add_buffer = [&](std::string_view name, vk::BufferUsageFlags usage) {
        return graph.add<buffer_resource>(std::format("{}: {}", view.name, name),
                                           vk::BufferUsageFlagBits::eStorageBuffer | usage);
    };

    auto particles = add_buffer("particles", {});
    particles->reserve<particle>(count);
    auto order = add_buffer("particle order", {});
    order->reserve<std::array<std::uint32_t, 2>>(count);

    // The shader counts the vertices
    static constexpr vk::DrawIndirectCommand nothing{0, 1, 0, 0};
    auto command = add_buffer("particle draw command", vk::BufferUsageFlagBits::eIndirectBuffer);
    command->upload_every_frame(std::span<const vk::DrawIndirectCommand>{&nothing, 1});

    auto simulate = graph.add<compute_stage>(std::format("{}: simulate particles", view.name));
    set_up(simulate);
    simulate->set_shader(particles_comp_);
    simulate->read(emitter_buffer_);
    simulate->bind_buffer(emitter_buffer_, 1);
    simulate->read(slot_buffer_);
    simulate->bind_buffer(slot_buffer_, 2);
    simulate->bind_buffer(particles, 3);
    simulate->bind_buffer(order, 4);
    simulate->bind_buffer(command, 5);
    simulate->set_on_record([count](const compute_pass&, const vk::raii::CommandBuffer& cmd_buf) {
        cmd_buf.dispatch((count + 63) / 64, 1, 1);
    });
    const buffer_version simulated = simulate->write(particles);
    const buffer_version counted = simulate->write(command);

    auto sort = graph.add<compute_stage>(std::format("{}: sort particles", view.name));
    set_up(sort);
    sort->set_shader(particle_sort_comp_);
    sort->bind_buffer(order, 1);
    sort->add_push_constant_range(
        {vk::ShaderStageFlagBits::eCompute, 0, sizeof(sort_constants)});
    sort->set_on_record(
        [count](const compute_pass& pass, const vk::raii::CommandBuffer& cmd_buf) {
            record_sort(pass, cmd_buf, count);
        });
    const buffer_version sorted = sort->write(simulate->write(order));

    auto draw = graph.add<graphics_stage>(std::format("{}: particles", view.name));
    set_up(draw);
    draw->add_shader(particles_vert_);
    draw->add_shader(particles_frag_);
    draw->read(simulated);
    draw->bind_buffer(particles, 1);
    draw->read(sorted);
    draw->bind_buffer(order, 2);
    draw->bind_texture(noise_, 3);
    draw->bind_texture(picture.depth, 4);
    draw->read(counted);
    // Premultiplied, so one pipeline draws smoke, which hides things, and flames, which don't
    draw->set_blend_attachment({
        true,
        vk::BlendFactor::eOne,
        vk::BlendFactor::eOneMinusSrcAlpha,
        vk::BlendOp::eAdd,
        vk::BlendFactor::eZero,
        vk::BlendFactor::eOne,
        vk::BlendOp::eAdd,
    });
    draw->set_on_record(
        [&graph, command = buffer_version{command}](const graphics_pass&,
                                                    const vk::raii::CommandBuffer& cmd_buf) {
            cmd_buf.drawIndirect(graph.buffer(command), 0, 1, sizeof(vk::DrawIndirectCommand));
        });
    return draw->write(picture.color, load_op::load);
}

} // namespace gdemo
