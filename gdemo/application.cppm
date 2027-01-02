// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <imgui.h>

#include <spdlog/spdlog.h>

export module gdemo:application;

import :renderer;
import :debug_ui;
import :bsp_file;
import :level;
import :level_effects;
import :level_lights;
import :level_mesh;
import :level_scene;
import :machinery;
import :camera;
import :fixed_timestep;
import :fly_controller;
import :frame_rate;
import :physics;
import :pose;
import :stage_time;
import :walk_controller;

namespace gdemo
{

export class [[nodiscard("application must outlive event loop")]] application
{
public:
    explicit application(const std::string& title, const std::filesystem::path& level_path,
                         unsigned int width = 1280, unsigned int height = 720,
                         window::creation_mode mode = window::creation_mode::windowed,
                         present_policy policy = present_policy::vsync,
                         std::optional<unsigned int> gpu_index = std::nullopt)
        : application(bsp::load(level_path), title, width, height, mode, policy, gpu_index)
    {
    }

    ~application();

    void show() { renderer_.show(); }

    void pause_rendering(bool flag) noexcept;

    void resize(unsigned int width, unsigned int height);
    void toggle_fullscreen();

    /// @brief Switches between flying and walking. Flying goes on if there is no room to walk.
    void toggle_walking();

    /// @brief Pulls the lever, or whatever else the camera looks at from close by.
    void use();

    [[nodiscard]] debug_ui& ui() noexcept { return ui_; }

    /// @brief Turns the camera by a mouse movement in pixels, to the right and down.
    void look(float dx, float dy) noexcept;

    /// @brief Moves the world on to the present, and draws it.
    void render_frame(const move_input& input);

private:
    using clock = std::chrono::steady_clock;

    application(bsp::file file, const std::string& title, unsigned int width, unsigned int height,
                window::creation_mode mode, present_policy policy,
                std::optional<unsigned int> gpu_index)
        // Braces, because they evaluate the lights before the file is moved from. Parentheses leave
        // the order open.
        : application{build_level_lights(file),
                      std::move(file),
                      title,
                      width,
                      height,
                      mode,
                      policy,
                      gpu_index}
    {
    }

    application(level_lights lights, bsp::file file, const std::string& title, unsigned int width,
                unsigned int height, window::creation_mode mode, present_policy policy,
                std::optional<unsigned int> gpu_index)
        : renderer_(title, width, height, mode,
                    effective_policy(policy, mode == window::creation_mode::fullscreen),
                    level_scene::required_features(), gpu_index)
        , scene_(renderer_.dev(), renderer_.graph(), build_level_mesh(file, lights),
                 std::move(lights), build_level_effects(file))
        , ui_(renderer_.win(), renderer_.inst(), renderer_.dev(), renderer::frames_in_flight)
        , level_(build_level(std::move(file)))
        , model_transforms_(level_.models.size(), glm::mat4{1.0f})
        , physics_(level_)
        , machinery_(level_, physics_)
        , controller_(fly_controller{level_.start})
        , present_policy_(policy)
        , is_fullscreen_(mode == window::creation_mode::fullscreen)
    {
        render_graph& graph = renderer_.graph();
        std::ignore = ui_.add_stages(graph, scene_.add_stages(graph, renderer_.back_buffer()));
        renderer_.compile();
    }

    /// @brief There is no vsync in full screen mode, whatever was asked for.
    [[nodiscard]] static constexpr present_policy effective_policy(present_policy policy,
                                                                   bool fullscreen) noexcept
    {
        return fullscreen ? present_policy::immediate : policy;
    }

    static constexpr float ui_margin = 10.0f; // From the edges of the window

    /// @brief Moves the world on by one tick.
    void step(const move_input& input);

    [[nodiscard]] pose viewpoint() const
    {
        return std::visit([](const auto& c) { return c.interpolated(1.0f); }, controller_);
    }

    void show_frame_rate() const;
    void show_hint() const;
    void show_settings();

    static constexpr std::chrono::milliseconds tick{8};

    renderer renderer_; // The two below refer to it
    level_scene scene_;
    debug_ui ui_;

    level level_;
    std::vector<glm::mat4> model_transforms_;
    physics_world physics_;
    machinery machinery_; // Refers to level_ and physics_
    walk_settings walk_settings_;
    picture_settings picture_settings_;
    std::variant<fly_controller, walk_controller> controller_; // Refers to physics_
    fixed_timestep timestep_{tick};
    clock::duration time_{0};         // In the world, which stands still during a pause
    clock::duration stepped_time_{0}; // The part of it that the simulation has gone through
    clock::time_point last_frame_ = clock::now();
    frame_rate frame_rate_;

    present_policy present_policy_; // What was asked for
    bool is_fullscreen_ = false;
    bool is_paused_ = false;
    bool had_no_room_ = false; // The last time that walking was asked for
};

void application::pause_rendering(bool flag) noexcept
{
    if (is_paused_ && !flag) {
        last_frame_ = clock::now(); // The pause wasn't a very long frame
    }
    is_paused_ = flag;
    if (is_paused_) {
        renderer_.set_mouse_captured(false); // No frame is going to do it
    }
}

void application::resize(unsigned int width, unsigned int height)
{
    renderer_.resize({width, height});
}

void application::toggle_fullscreen()
{
    const bool toggle = !is_fullscreen_;
    renderer_.set_fullscreen(toggle);
    is_fullscreen_ = toggle;
    renderer_.set_present_policy(effective_policy(present_policy_, is_fullscreen_));
}

void application::toggle_walking()
{
    had_no_room_ = false;
    const pose viewpoint = this->viewpoint();
    if (std::holds_alternative<walk_controller>(controller_)) {
        controller_ = fly_controller{viewpoint};
    } else if (auto walker = walk_controller::create(physics_, viewpoint, walk_settings_)) {
        controller_ = *std::move(walker);
    } else {
        had_no_room_ = true;
    }
}

void application::use()
{
    if (is_paused_) {
        return;
    }
    if (const auto control = machinery_.find_control(viewpoint())) {
        machinery_.use(*control);
    }
}

void application::look(float dx, float dy) noexcept
{
    static constexpr float radians_per_pixel = 0.003f;
    const rotation_angles by{.yaw = -dx * radians_per_pixel, .pitch = -dy * radians_per_pixel};
    std::visit([&](auto& c) { c.turn(by); }, controller_);
}

void application::step(const move_input& input)
{
    const auto begin = std::exchange(stepped_time_, stepped_time_ + tick);
    for (const mover& m : level_.movers) {
        physics_.move_model(m.model, m.looped(begin), m.looped(stepped_time_), tick);
    }
    const auto* const walker = std::get_if<walk_controller>(&controller_);
    machinery_.step(std::visit([](const auto& c) { return c.where(); }, controller_),
                    walker != nullptr ? &walker->body() : nullptr, tick);
    std::visit([&](auto& c) { c.step(input, tick); }, controller_);
    physics_.step(tick);
}

void application::render_frame(const move_input& input)
{
    if (is_paused_) {
        return;
    }

    const auto now = clock::now();
    const auto frame_time = now - std::exchange(last_frame_, now);
    frame_rate_.add_frame(frame_time, renderer_.stage_times());

    // Don't jump ahead after a long frame
    static constexpr clock::duration max_elapsed = std::chrono::milliseconds{100};
    const auto elapsed = std::min(frame_time, max_elapsed);

    time_ += elapsed;
    const float t = timestep_.advance(elapsed, [&](auto) { step(input); });
    for (const mover& m : level_.movers) {
        model_transforms_[m.model] = to_matrix(m.looped(time_));
    }
    machinery_.place_models(t, model_transforms_);
    physics_.place_models(t, model_transforms_);
    ui_.build([this] {
        show_frame_rate();
        show_settings();
        show_hint();
    });
    renderer_.set_mouse_captured(ui_.is_dragging_outside()); // To look around without limits
    const frame_view view{
        .eye = {.viewpoint =
                    std::visit([t](const auto& c) { return c.interpolated(t); }, controller_)},
        .time = time_,
        .model_transforms = model_transforms_,
        .signals = machinery_.signals(),
        .picture = picture_settings_,
    };
    renderer_.draw([&](vk::Extent2D extent) { scene_.update(view, extent); });
}

void application::show_frame_rate() const
{
    static constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs;

    // Stays in the top right corner, whatever the size of the window
    const float right = ImGui::GetMainViewport()->Size.x - ui_margin;
    ImGui::SetNextWindowPos({right, ui_margin}, ImGuiCond_Always, {1.0f, 0.0f});
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 255, 0, 255));
    if (ImGui::Begin("Frame rate", nullptr, flags)) {
        const auto width = [](std::string_view text) {
            return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x;
        };
        const auto write = [](std::string_view text) {
            ImGui::TextUnformatted(text.data(), text.data() + text.size());
        };
        const auto stages = frame_rate_.stage_times();

        // Right-aligned, in a column that is wide enough for most values. The names of the stages
        // go to the left of it.
        float names = 0.0f;
        for (const stage_time& s : stages) {
            names = std::max(names, width(s.stage) + width("  "));
        }
        const float begin = ImGui::GetCursorPosX();
        const float end = begin + names + width("000.00 ms");
        const auto line = [&](std::string_view text) {
            ImGui::SetCursorPosX(end - width(text));
            write(text);
        };
        const auto gpu_line = [&](std::string_view name, std::chrono::duration<double> time) {
            write(name);
            ImGui::SameLine();
            line(std::format("{:.2f} ms", 1000.0 * time.count()));
        };
        if (const auto frame_time = frame_rate_.frame_time()) {
            line(std::format("{:.0f} FPS", 1.0 / frame_time->count()));
            line(std::format("{:.2f} ms", 1000.0 * frame_time->count()));
        } else {
            line("Measuring");
        }
        if (!stages.empty()) {
            ImGui::Separator();
            const auto times = stages | std::views::transform(&stage_time::time);
            gpu_line("GPU",
                     std::ranges::fold_left(times, std::chrono::duration<double>{}, std::plus{}));
            for (const stage_time& s : stages) {
                gpu_line(s.stage, s.time);
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
}

void application::show_hint() const
{
    if (!machinery_.find_control(viewpoint())) {
        return;
    }
    static constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs;
    const ImVec2 size = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos({0.5f * size.x, 0.75f * size.y}, ImGuiCond_Always, {0.5f, 0.5f});
    if (ImGui::Begin("Hint", nullptr, flags)) {
        ImGui::TextUnformatted("R: use");
    }
    ImGui::End();
}

void application::show_settings()
{
    ImGui::SetNextWindowPos({ui_margin, ui_margin}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowCollapsed(true, ImGuiCond_FirstUseEver);

    // What follows ### identifies the window, so the title can change
    const char* title = std::holds_alternative<walk_controller>(controller_) ? "Walking###movement"
                        : had_no_room_ ? "Flying (no room to walk)###movement"
                                       : "Flying###movement";
    if (ImGui::Begin(title, nullptr,
                     ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ImGui::PushItemWidth(10.0f * ImGui::GetFontSize()); // Leaves room for the other panel

        const auto slider = [](const char* label, float& value, float min, float max) {
            ImGui::SliderFloat(label, &value, min, max, "%.0f", ImGuiSliderFlags_AlwaysClamp);
        };
        walk_settings& s = walk_settings_;
        slider("Gravity", s.gravity, 0.0f, 2000.0f);
        slider("Jump speed", s.jump_speed, 0.0f, 1000.0f);
        slider("Step height", s.step_height, 0.0f, 64.0f);
        slider("Capsule radius", s.size.radius, 4.0f, 64.0f);
        slider("Capsule height", s.size.height, 16.0f, 256.0f);
        slider("Crouched height", s.crouched_height, 16.0f, 256.0f);
        slider("Walking speed", s.walk_speed, 0.0f, 1000.0f);
        slider("Running speed", s.run_speed, 0.0f, 2000.0f);
        slider("Crouching speed", s.crouch_speed, 0.0f, 1000.0f);
        if (ImGui::Button("Reset")) {
            s = {};
        }

        ImGui::SeparatorText("Picture");
        picture_settings& p = picture_settings_;
        ImGui::SliderFloat("Exposure", &p.exposure, -4.0f, 4.0f, "%+.1f EV",
                           ImGuiSliderFlags_AlwaysClamp);
        float percent = 100.0f * p.bloom;
        if (ImGui::SliderFloat("Bloom", &percent, 0.0f, 50.0f, "%.0f%%",
                               ImGuiSliderFlags_AlwaysClamp)) {
            p.bloom = percent / 100.0f;
        }
        percent = 100.0f * p.coronas;
        if (ImGui::SliderFloat("Coronas", &percent, 0.0f, 300.0f, "%.0f%%",
                               ImGuiSliderFlags_AlwaysClamp)) {
            p.coronas = percent / 100.0f;
        }
        percent = 100.0f * p.surface_glow;
        if (ImGui::SliderFloat("Surface glow", &percent, 0.0f, 100.0f, "%.0f%%",
                               ImGuiSliderFlags_AlwaysClamp)) {
            p.surface_glow = percent / 100.0f;
        }
        ImGui::Checkbox("Particles", &p.particles);
        ImGui::Checkbox("Lightning and lasers", &p.bolts);
        ImGui::Checkbox("Lights", &p.lights);
        ImGui::BeginDisabled(!p.lights);
        ImGui::Checkbox("Shadows", &p.shadows);
        ImGui::EndDisabled();
        ImGui::Checkbox("GPU culling", &p.culling);
        if (ImGui::Button("Reset##picture")) {
            p = {};
        }
        ImGui::PopItemWidth();
    }
    ImGui::End();
}

application::~application()
{
    spdlog::trace("Bye. :-)");
}

} // namespace gdemo
