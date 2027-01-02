// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

#if defined(LSAN_PRESENT)
#include <sanitizer/lsan_interface.h>
#endif

export module gdemo:swapchain;

import :window_surface;
import :device;

namespace gdemo
{

// What matters more when an image is presented.
export enum class present_policy {
    vsync,     // To wait for the vertical blank, so that the image never tears
    immediate, // Not to wait, as far as the surface allows, even if the image tears
};

// The swapchain, with a view and a semaphore for each image.
export class [[nodiscard("swapchain owns a GPU resource and must not be discarded")]] swapchain
{
private:
    std::string name_;
    vk::Format format_;
    vk::Extent2D extent_;

    vk::raii::SwapchainKHR swapchain_;

    std::vector<vk::Image> images_;
    std::vector<vk::raii::ImageView> views_;

    // Signalled when an image is rendered, waited for by its presentation. One per image and not
    // per frame in flight, because only re-acquiring the image proves that presentation is done
    // with it.
    std::vector<vk::raii::Semaphore> finished_;

public:
    // The size is in pixels, and gets clamped to what the surface supports.
    swapchain(const device& dev, const window_surface& surface, unsigned int width,
              unsigned int height, present_policy policy = present_policy::vsync);

    vk::Format format() const noexcept { return format_; }
    vk::Extent2D extent() const noexcept { return extent_; }

    const vk::SwapchainKHR& handle() const noexcept { return *swapchain_; }

    [[nodiscard]] std::uint32_t image_count() const noexcept
    {
        return static_cast<std::uint32_t>(images_.size());
    }
    [[nodiscard]] vk::Image image(std::uint32_t index) const { return images_[index]; }
    [[nodiscard]] vk::ImageView view(std::uint32_t index) const { return *views_[index]; }
    [[nodiscard]] const vk::Semaphore& render_finished(std::uint32_t index) const
    {
        return *finished_[index];
    }

    /// @param available Signalled once the image may be written to
    /// @param timeout In nanoseconds; forever by default
    /// @return The index of the next image, or nothing if the swapchain has to be recreated first.
    /// `available` is left unsignalled in that case.
    [[nodiscard]] std::optional<std::uint32_t> acquire_next_image_index(
        vk::Semaphore available, std::uint64_t timeout = std::numeric_limits<std::uint64_t>::max());

    // None of the old images may still be in use.
    void recreate(const device& dev, const window_surface& surface, unsigned int width,
                  unsigned int height, present_policy policy = present_policy::vsync);
};

swapchain::swapchain(const device& dev, const window_surface& surface, unsigned int width,
                     unsigned int height, present_policy policy)
    : name_{"Swapchain"}
    , format_{vk::Format::eUndefined}
    , extent_{width, height}
    , swapchain_{nullptr}
{
    recreate(dev, surface, width, height, policy);
}

// Shaders output linear color, so the format has to be sRGB.
[[nodiscard]] static vk::SurfaceFormatKHR choose_surface_format(const device& dev,
                                                                const window_surface& surface)
{
    static constexpr std::array<vk::SurfaceFormatKHR, 2> priority_list{
        vk::SurfaceFormatKHR{vk::Format::eR8G8B8A8Srgb, vk::ColorSpaceKHR::eSrgbNonlinear},
        vk::SurfaceFormatKHR{vk::Format::eB8G8R8A8Srgb, vk::ColorSpaceKHR::eSrgbNonlinear},
    };

    auto available_formats = dev.physical_device().getSurfaceFormatsKHR(surface.handle());

    // In the order of our list, not of the driver's
    auto it = std::ranges::find_first_of(priority_list, available_formats);
    if (it == priority_list.end()) {
        throw std::runtime_error{"Could not find a suitable surface format"};
    }

    return *it;
}

// Prefers low latency, as far as the policy allows.
[[nodiscard]] static vk::PresentModeKHR choose_present_mode(const device& dev,
                                                            const window_surface& surface,
                                                            present_policy policy)
{
    using enum vk::PresentModeKHR;
    static constexpr std::array no_tearing{eMailbox, eFifo};
    // eFifoRelaxed only waits if the frame is on time. It comes after eMailbox, which never does.
    static constexpr std::array no_waiting{eImmediate, eMailbox, eFifoRelaxed, eFifo};

    const auto available_modes = dev.physical_device().getSurfacePresentModesKHR(surface.handle());

    const std::span<const vk::PresentModeKHR> priorities =
        policy == present_policy::vsync ? std::span<const vk::PresentModeKHR>{no_tearing}
                                        : std::span<const vk::PresentModeKHR>{no_waiting};
    const auto it = std::ranges::find_first_of(priorities, available_modes);
    if (it == priorities.end()) {
        throw std::runtime_error{"Could not find a suitable present mode"};
    }

    return *it;
}

// Prefers an opaque window.
[[nodiscard]] static vk::CompositeAlphaFlagBitsKHR choose_composite_alpha(
    vk::CompositeAlphaFlagsKHR supported_composite_alpha)
{
    static constexpr std::array<vk::CompositeAlphaFlagBitsKHR, 4> composite_alpha_flags{
        vk::CompositeAlphaFlagBitsKHR::eOpaque,
        vk::CompositeAlphaFlagBitsKHR::ePreMultiplied,
        vk::CompositeAlphaFlagBitsKHR::ePostMultiplied,
        vk::CompositeAlphaFlagBitsKHR::eInherit,
    };

    auto it = std::ranges::find_if(composite_alpha_flags,
                                   [supported_composite_alpha](vk::CompositeAlphaFlagBitsKHR flag) {
                                       return static_cast<bool>(flag & supported_composite_alpha);
                                   });
    if (it == composite_alpha_flags.end()) {
        throw std::runtime_error{"Could not find a suitable composite alpha"};
    }

    return *it;
}

[[nodiscard]] static vk::Extent2D choose_image_extent(vk::Extent2D requested_extent,
                                                      vk::Extent2D min_extent,
                                                      vk::Extent2D max_extent) noexcept
{
    return vk::Extent2D{
        std::clamp(requested_extent.width, min_extent.width, max_extent.width),
        std::clamp(requested_extent.height, min_extent.height, max_extent.height),
    };
}

[[nodiscard]] static vk::raii::SwapchainKHR create_swapchain(
    const device& dev, const vk::SwapchainCreateInfoKHR& swapchain_ci, api_c_str name)
{
#if defined(LSAN_PRESENT)
    // Drivers cause false positives
    const __lsan::ScopedDisabler lsan_disabler;
#endif
    return dev.named(dev.handle().createSwapchainKHR(swapchain_ci), name);
}

void swapchain::recreate(const device& dev, const window_surface& surface, unsigned int width,
                         unsigned int height, present_policy policy)
{
    const auto caps = dev.physical_device().getSurfaceCapabilitiesKHR(surface.handle());
    if (!(caps.supportedUsageFlags & vk::ImageUsageFlagBits::eColorAttachment)) {
        throw std::runtime_error{"Swapchain surface does not support color attachment usage"};
    }

    const auto surface_format = choose_surface_format(dev, surface);
    const auto composite_alpha = choose_composite_alpha(caps.supportedCompositeAlpha);

    const auto expected_image_count = caps.minImageCount + 1;

    const vk::SwapchainCreateInfoKHR swapchain_ci{
        vk::SwapchainCreateFlagsKHR{},
        surface.handle(),
        std::min(expected_image_count,
                 caps.maxImageCount != 0 ? caps.maxImageCount : expected_image_count),
        surface_format.format,
        surface_format.colorSpace,
        choose_image_extent(vk::Extent2D{width, height}, caps.minImageExtent, caps.maxImageExtent),
        1,
        vk::ImageUsageFlagBits::eColorAttachment,
        vk::SharingMode::eExclusive,
        0u,
        nullptr,
        vk::SurfaceTransformFlagBitsKHR::eIdentity & caps.supportedTransforms
            ? vk::SurfaceTransformFlagBitsKHR::eIdentity
            : caps.currentTransform,
        composite_alpha,
        choose_present_mode(dev, surface, policy),
        true,
        *swapchain_,
    };

    spdlog::trace("Surface: format={}, color_space={}, present_mode={}",
                  vk::to_string(surface_format.format), vk::to_string(surface_format.colorSpace),
                  vk::to_string(swapchain_ci.presentMode));

    auto swp_new = create_swapchain(dev, swapchain_ci, name_);
    format_ = swapchain_ci.imageFormat;
    extent_ = swapchain_ci.imageExtent;
    views_.clear();
    swapchain_ = std::move(swp_new);
    images_ = swapchain_.getImages();

    views_.reserve(images_.size());
    for (const vk::Image image : images_) {
        views_.push_back(
            dev.named(dev.handle().createImageView(vk::ImageViewCreateInfo{
                          {},
                          image,
                          vk::ImageViewType::e2D,
                          format_,
                          {},
                          vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1},
                      }),
                      name_));
    }
    while (finished_.size() < images_.size()) {
        finished_.push_back(dev.named(dev.handle().createSemaphore(vk::SemaphoreCreateInfo{}),
                                      "Swapchain image rendered"));
    }
}

std::optional<std::uint32_t> swapchain::acquire_next_image_index(vk::Semaphore available,
                                                                 const std::uint64_t timeout)
{
    std::uint32_t image_index = 0;
    const auto rc = swapchain_.getDevice().acquireNextImageKHR(
        *swapchain_, timeout, available, nullptr, &image_index, *swapchain_.getDispatcher());
    switch (rc) {
    case vk::Result::eSuccess:
    case vk::Result::eSuboptimalKHR: // The image is acquired; presenting it reports this again
        return image_index;
    case vk::Result::eErrorOutOfDateKHR:
        return std::nullopt;
    default:
        throw std::system_error{vk::make_error_code(rc), "acquire_next_image_index"};
    }
}

} // namespace gdemo
