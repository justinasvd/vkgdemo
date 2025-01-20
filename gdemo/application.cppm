// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <imgui.h>

#include <spdlog/spdlog.h>

export module gdemo:application;

import :renderer;
import :bsp_file;
import :level;
import :level_mesh;
import :camera;
import :fixed_timestep;
import :fly_controller;
import :frame_rate;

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

    [[nodiscard]] debug_ui& ui() noexcept { return renderer_.ui(); }

    /// @brief Turns the camera by a mouse movement in pixels, to the right and down.
    void look(float dx, float dy) noexcept;

    /// @brief Moves the world on to the present, and draws it.
    void render_frame(const move_input& input);

private:
    using clock = std::chrono::steady_clock;

    application(bsp::file file, const std::string& title, unsigned int width, unsigned int height,
                window::creation_mode mode, present_policy policy,
                std::optional<unsigned int> gpu_index)
        : renderer_(title, build_level_mesh(file), width, height, mode,
                    effective_policy(policy, mode == window::creation_mode::fullscreen), {},
                    gpu_index)
        , level_(build_level(std::move(file)))
        , model_transforms_(level_.models.size(), glm::mat4{1.0f})
        , controller_(level_.start)
        , present_policy_(policy)
        , is_fullscreen_(mode == window::creation_mode::fullscreen)
    {
    }

    /// @brief There is no vsync in full screen mode, whatever was asked for.
    [[nodiscard]] static constexpr present_policy effective_policy(present_policy policy,
                                                                   bool fullscreen) noexcept
    {
        return fullscreen ? present_policy::immediate : policy;
    }

    void show_frame_rate() const;

    static constexpr std::chrono::milliseconds tick{8};

    renderer renderer_;

    level level_;
    std::vector<glm::mat4> model_transforms_;
    fly_controller controller_;
    fixed_timestep timestep_{tick};
    clock::duration time_{0}; // In the world, which stands still during a pause
    clock::time_point last_frame_ = clock::now();
    frame_rate frame_rate_;

    present_policy present_policy_; // What was asked for
    bool is_fullscreen_ = false;
    bool is_paused_ = false;
};

void application::pause_rendering(bool flag) noexcept
{
    if (is_paused_ && !flag) {
        last_frame_ = clock::now(); // The pause wasn't a very long frame
    }
    is_paused_ = flag;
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

void application::look(float dx, float dy) noexcept
{
    static constexpr float radians_per_pixel = 0.003f;
    controller_.turn({.yaw = -dx * radians_per_pixel, .pitch = -dy * radians_per_pixel});
}

void application::render_frame(const move_input& input)
{
    if (is_paused_) {
        return;
    }

    const auto now = clock::now();
    const auto frame_time = now - std::exchange(last_frame_, now);
    frame_rate_.add_frame(frame_time);

    // Don't jump ahead after a long frame
    static constexpr clock::duration max_elapsed = std::chrono::milliseconds{100};
    const auto elapsed = std::min(frame_time, max_elapsed);

    time_ += elapsed;
    const float t = timestep_.advance(elapsed, [&](std::chrono::duration<float> dt) {
        controller_.step(input, dt);
    });
    ui().build([this] { show_frame_rate(); });
    renderer_.draw({.eye = {.viewpoint = controller_.interpolated(t)},
                    .time = time_,
                    .model_transforms = model_transforms_});
}

void application::show_frame_rate() const
{
    static constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;

    ImGui::SetNextWindowPos({10.0f, 10.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (ImGui::Begin("Frame rate", nullptr, flags)) {
        if (const auto frame_time = frame_rate_.frame_time()) {
            ImGui::Text("%.0f FPS", 1.0 / frame_time->count());
            ImGui::Text("%.2f ms", 1000.0 * frame_time->count());
        } else {
            ImGui::TextUnformatted("Measuring");
        }
    }
    ImGui::End();
}

application::~application()
{
    spdlog::trace("Bye. :-)");
}

} // namespace gdemo
