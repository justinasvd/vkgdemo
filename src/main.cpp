// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

#include <boost/program_options.hpp>

#include <spdlog/cfg/env.h> // For spdlog::cfg::load_env_levels
#include <spdlog/spdlog.h>

#define SDL_MAIN_USE_CALLBACKS
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_main.h>

import std;
import gdemo;

SDL_AppResult SDL_AppInit(void** appstate, int argc, char* argv[])
try {
    namespace po = boost::program_options;

    // From the environment variable SPDLOG_LEVEL
    spdlog::cfg::load_env_levels();

    std::filesystem::path level;
    unsigned int width;
    unsigned int height;
    std::optional<unsigned int> gpu_index;

    // clang-format off
    po::options_description desc{"vkgdemo options"};
    desc.add_options()
        ("help,?", "Produce this help message")
        ("level,l", po::value<std::filesystem::path>(&level), "Path to a Genesis3D file")
        ("width,w", po::value<unsigned int>(&width)->default_value(1280), "Set rendering window width")
        ("height,h", po::value<unsigned int>(&height)->default_value(720), "Set rendering window height")
        ("gpu,g", po::value<unsigned int>(), "GPU index, among the suitable ones")
        ("full-screen,f", "Full screen mode")
        ("no-vsync", "Disable V-sync");
    // clang-format on

    po::variables_map vm;
    po::store(po::parse_command_line(argc, argv, desc), vm);
    po::notify(vm);

    if (vm.contains("help") || !vm.contains("level")) {
        std::cout << desc << '\n';
        return SDL_APP_SUCCESS;
    }

    if (vm.contains("gpu"))
        gpu_index = vm["gpu"].as<unsigned int>();

    using creation_mode = gdemo::window::creation_mode;
    const auto win_mode =
        vm.contains("full-screen") ? creation_mode::fullscreen : creation_mode::windowed;
    const auto policy =
        vm.contains("no-vsync") ? gdemo::present_policy::immediate : gdemo::present_policy::vsync;

    auto app = std::make_unique<gdemo::application>("vkgdemo", level, width, height, win_mode,
                                                    policy, gpu_index);

    spdlog::trace("Running application");
    app->show();

    *appstate = app.release();
    return SDL_APP_CONTINUE;
} catch (const std::exception& e) {
    spdlog::error(e.what());
    return SDL_APP_FAILURE;
}

[[nodiscard]] static gdemo::move_input read_move_input()
{
    const bool* keys = SDL_GetKeyboardState(nullptr);
    const auto axis = [keys](SDL_Scancode positive, SDL_Scancode negative) {
        return static_cast<float>(keys[positive] - keys[negative]);
    };
    return {
        .forward = axis(SDL_SCANCODE_W, SDL_SCANCODE_S),
        .right = axis(SDL_SCANCODE_D, SDL_SCANCODE_A),
        .up = axis(SDL_SCANCODE_SPACE, SDL_SCANCODE_LCTRL),
        .roll = axis(SDL_SCANCODE_E, SDL_SCANCODE_Q),
        .fast = keys[SDL_SCANCODE_LSHIFT],
        .jump = keys[SDL_SCANCODE_SPACE],
        .crouch = keys[SDL_SCANCODE_LCTRL],
    };
}

SDL_AppResult SDL_AppIterate(void* appstate)
try {
    auto app = std::bit_cast<gdemo::application*>(appstate);

    app->render_frame(app->ui().wants_keyboard() ? gdemo::move_input{} : read_move_input());
    return SDL_APP_CONTINUE;
} catch (const std::exception& e) {
    spdlog::error(e.what());
    return SDL_APP_FAILURE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event)
try {
    auto app = std::bit_cast<gdemo::application*>(appstate);

    app->ui().process_event(*event);

    switch (event->type) {
    case SDL_EVENT_WINDOW_MINIMIZED:
        spdlog::trace("Minimize window");
        app->pause_rendering(true);
        // Otherwise SDL keeps calling SDL_AppIterate, which has nothing to do
        SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "waitevent");
        break;

    case SDL_EVENT_WINDOW_RESTORED:
        spdlog::trace("Restore window");
        app->pause_rendering(false);
        SDL_ResetHint(SDL_HINT_MAIN_CALLBACK_RATE);
        break;

    case SDL_EVENT_WINDOW_RESIZED:
        app->resize(event->window.data1, event->window.data2);
        break;

    case SDL_EVENT_KEY_DOWN:
        // Here and not in SDL_AppIterate, so that it happens once per key press
        if (event->key.repeat) {
            break;
        }
        switch (event->key.scancode) {
        case SDL_SCANCODE_ESCAPE:
            // While typing, it cancels the input
            if (!app->ui().wants_keyboard()) {
                return SDL_APP_SUCCESS;
            }
            break;
        case SDL_SCANCODE_F1:
            app->ui().toggle();
            break;
        case SDL_SCANCODE_F:
            if (!app->ui().wants_keyboard()) {
                app->toggle_walking();
            }
            break;
        case SDL_SCANCODE_R:
            if (!app->ui().wants_keyboard()) {
                app->use();
            }
            break;
        case SDL_SCANCODE_F12:
            app->toggle_fullscreen();
            break;
        default:
            break;
        }
        break;

    case SDL_EVENT_MOUSE_MOTION:
        if (app->ui().is_dragging_outside()) {
            app->look(event->motion.xrel, event->motion.yrel);
        }
        break;

    case SDL_EVENT_QUIT:
        return SDL_APP_SUCCESS;

    default:
        break;
    }

    return SDL_APP_CONTINUE;
} catch (const std::exception& e) {
    // SDL is written in C, so nothing may get through to it
    spdlog::error(e.what());
    return SDL_APP_FAILURE;
}

void SDL_AppQuit(void* appstate, SDL_AppResult result)
{
    delete std::bit_cast<gdemo::application*>(appstate);
}
