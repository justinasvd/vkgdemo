// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <SDL3/SDL_vulkan.h>

#include <spdlog/spdlog.h>

export module gdemo:window_surface;

export import :window;
export import :instance;

namespace gdemo
{

// The part of a window that Vulkan can present to.
export class [[nodiscard("window_surface owns a GPU resource and must not be discarded")]]
window_surface
{
private:
    vk::raii::SurfaceKHR surface_;

public:
    window_surface(const window& win, const instance& inst);

    [[nodiscard]] vk::SurfaceKHR handle() const noexcept { return *surface_; }
};

[[nodiscard]] static vk::raii::SurfaceKHR create_window_surface(const window& win,
                                                                const instance& inst)
{
    spdlog::trace("Creating window surface");

    VkSurfaceKHR tmp = nullptr;
    if (!SDL_Vulkan_CreateSurface(win.handle(), inst.handle(), nullptr, &tmp)) {
        throw_sdl_error();
    }
    return inst.wrap_surface(tmp);
}

window_surface::window_surface(const window& win, const instance& inst)
    : surface_(create_window_surface(win, inst))
{
}

} // namespace gdemo
