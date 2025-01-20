// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <spdlog/spdlog.h>

#if defined(LSAN_PRESENT)
#include <sanitizer/lsan_interface.h>
#endif

export module gdemo:window;

namespace gdemo
{

/// @brief Owns an SDL window.
export class [[nodiscard("window must be stored to manage the SDL3 resource")]] window
{
public:
    enum class creation_mode {
        windowed,
        fullscreen,
    };

private:
    struct sdl_window_deleter {
        static void operator()(SDL_Window* p) noexcept { SDL_DestroyWindow(p); }
    };

    std::unique_ptr<SDL_Window, sdl_window_deleter> window_;

public:
    /// @param title Must not be empty
    window(const std::string& title, unsigned int width, unsigned int height,
           creation_mode mode = creation_mode::windowed);

    void set_minimum_size(unsigned int width, unsigned int height);

    /// @brief Zero while the window is minimized on some platforms.
    [[nodiscard]] std::pair<unsigned int, unsigned int> size_in_pixels() const;

    void set_fullscreen(bool fullscreen);

    void show();

    SDL_Window* handle() const noexcept { return window_.get(); }

    [[nodiscard]] static std::span<const char* const> required_instance_extensions();
};

export [[noreturn]] void throw_sdl_error()
{
    throw std::runtime_error{SDL_GetError()}; // NOSONAR
}

window::window(const std::string& title, unsigned int width, unsigned int height,
               creation_mode mode)
{
    assert(!title.empty());

#if defined(LSAN_PRESENT)
    // SDL's own leaks are false positives to us
    const __lsan::ScopedDisabler lsan_disabler;
#endif

    Uint32 flags = SDL_WINDOW_VULKAN;

    const bool fullscreen = mode == creation_mode::fullscreen;

    if (!fullscreen) {
        flags |= SDL_WINDOW_RESIZABLE;
    }

    spdlog::trace("Creating {}x{} window: {}", width, height, title);

    window_.reset(SDL_CreateWindow(title.c_str(), width, height, flags));
    if (!window_ || !SDL_SetWindowFullscreen(window_.get(), fullscreen)) {
        throw_sdl_error();
    }
}

void window::set_minimum_size(unsigned int width, unsigned int height) // NOSONAR
{
    if (!SDL_SetWindowMinimumSize(window_.get(), width, height)) {
        throw_sdl_error();
    }
}

std::pair<unsigned int, unsigned int> window::size_in_pixels() const
{
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSizeInPixels(window_.get(), &width, &height)) {
        throw_sdl_error();
    }
    return {static_cast<unsigned int>(width), static_cast<unsigned int>(height)};
}

void window::set_fullscreen(bool fullscreen) // NOSONAR
{
    if (!SDL_SetWindowFullscreen(window_.get(), fullscreen)) {
        throw_sdl_error();
    }
}

void window::show() // NOSONAR
{
    if (!SDL_ShowWindow(window_.get())) {
        throw_sdl_error();
    }
}

std::span<const char* const> window::required_instance_extensions()
{
    unsigned int extension_count = 0u;
    auto ext = SDL_Vulkan_GetInstanceExtensions(&extension_count);
    if (!ext) {
        throw_sdl_error();
    }
    return std::span{ext, extension_count};
}

} // namespace gdemo
