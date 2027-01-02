// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:renderer;

import :window;
import :window_surface;
import :instance;
import :device;
import :swapchain;
import :frame_context;
import :render_graph;
import :stage_time;

namespace gdemo
{

/// @brief Owns the window and the GPU, and runs the render graph once per frame.
/// @details It doesn't know what is drawn. Whoever does adds stages to graph(), starting from
/// back_buffer(), and calls compile() before the first draw().
export class [[nodiscard("renderer owns GPU resources and must outlive the render loop")]] renderer
{
public:
    static constexpr unsigned int renderer_version = vk::makeApiVersion(0, 0, 0, 1);

    static constexpr std::size_t frames_in_flight = 2;

    renderer(const std::string& title, unsigned int width, unsigned int height,
             window::creation_mode mode = window::creation_mode::windowed,
             present_policy policy = present_policy::vsync,
             const vk::PhysicalDeviceFeatures& required_features = {},
             std::optional<unsigned int> gpu_index = std::nullopt);
    ~renderer();

    // Stages and handles refer to the graph
    renderer(renderer&&) = delete;
    renderer& operator=(renderer&&) = delete;

    [[nodiscard]] const window& win() const noexcept { return window_; }
    [[nodiscard]] const instance& inst() const noexcept { return instance_; }
    [[nodiscard]] const device& dev() const noexcept { return device_; }

    [[nodiscard]] render_graph& graph() noexcept { return graph_; }

    /// @brief What the display shows at the end of a frame, before any stage has drawn on it.
    [[nodiscard]] const image_version& back_buffer() const noexcept { return back_buffer_; }

    /// @brief Creates the Vulkan objects for everything that has been added to the graph.
    void compile() { graph_.compile(device_, swapchain_); }

    void show() { window_.show(); }

    void set_mouse_captured(bool captured) noexcept { window_.set_mouse_captured(captured); }

    void resize(vk::Extent2D size);

    /// @brief Takes effect with the next frame.
    void set_present_policy(present_policy policy) noexcept;

    void set_fullscreen(bool fullscreen);

    /// @brief Renders the graph and presents the result, unless the window can't show any.
    /// @param update Called with the size of the picture once the frame is certain to be rendered,
    /// to schedule uploads and the like
    template <std::invocable<vk::Extent2D> Update> void draw(Update&& update)
    {
        if (const auto image_index = acquire_image()) {
            std::invoke(std::forward<Update>(update), swapchain_.extent());
            render(*image_index);
        }
    }

    /// @brief How long the GPU took for each stage of a recent frame. See render_graph.
    [[nodiscard]] std::span<const stage_time> stage_times() const noexcept { return stage_times_; }

private:
    /// @brief Waits until there is a frame_context to record to, and an image to draw on.
    /// @return Nothing if this frame has to be skipped
    [[nodiscard]] std::optional<std::uint32_t> acquire_image();

    void render(std::uint32_t image_index);

    /// @return ``false`` if the window has no area to draw on
    bool recreate_swapchain(unsigned int width, unsigned int height);

private:
    window window_;
    instance instance_;
    window_surface surface_;
    device device_;

    std::array<frame_context, frames_in_flight> frames_;
    std::size_t frame_index_ = 0;

    swapchain swapchain_;

    render_graph graph_;
    image_version back_buffer_;

    std::vector<stage_time> stage_times_;

    present_policy present_policy_;
    bool swapchain_stale_ = false; // Recreate it before the next frame
};

[[nodiscard]] static std::vector<const char*> optional_layers_extensions()
{
    const std::vector<const char*> ext{
#if !defined(NDEBUG)
        // Drivers don't check how the API is used, and mistakes tend to end in a crash
        "VK_LAYER_KHRONOS_validation",
#endif
    };
    return ext;
}

[[nodiscard]] static std::vector<const char*> optional_instance_extensions()
{
    const std::vector<const char*> ext{
#if !defined(NDEBUG)
        // For object names and validation messages
        vk::EXTDebugUtilsExtensionName,
#endif
    };
    return ext;
}

[[nodiscard]] static image_version add_back_buffer(render_graph& graph)
{
    auto& image =
        graph.add<image_resource>("back buffer", vk::ImageUsageFlagBits::eColorAttachment);
    image.bind_to_swapchain();
    return image;
}

static constexpr std::array<const char* const, 1> required_device_extensions = {
    vk::KHRSwapchainExtensionName,
};

renderer::renderer(const std::string& title, unsigned int width, unsigned int height,
                   window::creation_mode mode, present_policy policy,
                   const vk::PhysicalDeviceFeatures& required_features,
                   std::optional<unsigned int> gpu_index)
    : window_(title, width, height, mode)

    , instance_(title, title, renderer_version, renderer_version,
                window::required_instance_extensions(), optional_layers_extensions(),
                optional_instance_extensions())

    , surface_(window_, instance_)

    , device_(instance_, surface_, required_device_extensions, required_features, gpu_index)

    , frames_{frame_context{device_}, frame_context{device_}}

    , swapchain_(device_, surface_, width, height, policy)

    , back_buffer_(add_back_buffer(graph_))

    , present_policy_(policy)
{
    if (mode != window::creation_mode::fullscreen) {
        window_.set_minimum_size(width / 2, height / 2);
    }
}

renderer::~renderer()
{
    device_.handle().waitIdle();
}

void renderer::resize(vk::Extent2D size)
{
    recreate_swapchain(size.width, size.height);
}

void renderer::set_present_policy(present_policy policy) noexcept
{
    if (policy != present_policy_) {
        present_policy_ = policy;
        swapchain_stale_ = true;
    }
}

bool renderer::recreate_swapchain(unsigned int width, unsigned int height)
{
    if (width == 0 || height == 0) {
        swapchain_stale_ = true;
        return false;
    }

    device_.handle().waitIdle();

    spdlog::trace("Resize window: {}x{} vsync:{}", width, height,
                  present_policy_ == present_policy::vsync);

    swapchain_.recreate(device_, surface_, width, height, present_policy_);
    graph_.rebuild_swapchain_targets(device_, swapchain_);
    swapchain_stale_ = false;
    return true;
}

void renderer::set_fullscreen(bool fullscreen)
{
    device_.handle().waitIdle();
    window_.set_fullscreen(fullscreen);
}

std::optional<std::uint32_t> renderer::acquire_image()
{
    if (swapchain_stale_) {
        const auto [width, height] = window_.size_in_pixels();
        if (!recreate_swapchain(width, height)) {
            return std::nullopt;
        }
    }

    const frame_context& frame = frames_[frame_index_];
    frame.wait();
    stage_times_ = graph_.stage_times(frame);

    const auto image_index = swapchain_.acquire_next_image_index(frame.image_available());
    if (!image_index) {
        swapchain_stale_ = true;
    }
    return image_index;
}

void renderer::render(std::uint32_t image_index)
{
    frame_context& frame = frames_[frame_index_];
    frame.begin(); // Only now, because from here on the frame has to be submitted
    graph_.render(device_, image_index, frame);

    const vk::Semaphore& finished = swapchain_.render_finished(image_index);
    frame.submit(device_, finished);
    frame_index_ = (frame_index_ + 1) % frames_.size();

    const vk::PresentInfoKHR present_info{1, &finished, 1, &swapchain_.handle(), &image_index};
    switch (const vk::Result rc = device_.present(present_info)) {
    case vk::Result::eSuccess:
        break;
    case vk::Result::eSuboptimalKHR:
    case vk::Result::eErrorOutOfDateKHR:
        swapchain_stale_ = true;
        break;
    default:
        throw std::system_error{vk::make_error_code(rc), "present"};
    }
}

} // namespace gdemo
