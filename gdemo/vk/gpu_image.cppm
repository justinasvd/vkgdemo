// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <vk_mem_alloc.h>

export module gdemo:gpu_image;

import :device;

namespace gdemo
{

/// @brief The aspects that views and barriers have to cover.
[[nodiscard]] constexpr vk::ImageAspectFlags image_aspect(vk::Format format) noexcept
{
    switch (format) {
    case vk::Format::eD16Unorm:
    case vk::Format::eX8D24UnormPack32:
    case vk::Format::eD32Sfloat:
        return vk::ImageAspectFlagBits::eDepth;
    case vk::Format::eS8Uint:
        return vk::ImageAspectFlagBits::eStencil;
    case vk::Format::eD16UnormS8Uint:
    case vk::Format::eD24UnormS8Uint:
    case vk::Format::eD32SfloatS8Uint:
        return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    default:
        return vk::ImageAspectFlagBits::eColor;
    }
}

/// @brief Everything beyond the first mip level of the first layer.
export struct image_shape {
    std::uint32_t mip_levels = 1;
    std::uint32_t layers = 1;
    vk::ImageViewType view_type = vk::ImageViewType::e2D;
};

// An image in device memory, and a view of all of it.
export class [[nodiscard("gpu_image owns a GPU resource and must not be discarded")]] gpu_image
{
    VmaAllocator allocator_;
    VmaAllocation allocation_;
    VmaAllocationInfo allocation_info_;

    vk::Image image_;
    vk::raii::ImageView image_view_;

public:
    using allocator_type = VmaAllocator;

    /// @param name Shown by debuggers; may be null
    /// @param shape All of it is covered by the view
    gpu_image(const device& dev, vk::Format format, vk::ImageUsageFlags usage,
              vk::SampleCountFlagBits sample_count, vk::Extent2D extent, api_c_str name = nullptr,
              const image_shape& shape = {});

    gpu_image(const gpu_image&) = delete;
    gpu_image& operator=(const gpu_image&) = delete;

    gpu_image(gpu_image&& rhs) noexcept;
    gpu_image& operator=(gpu_image&& rhs) noexcept;

    ~gpu_image() noexcept;

    [[nodiscard]] vk::Image image() const { return image_; }
    [[nodiscard]] vk::ImageView view() const { return image_view_; }
};

[[nodiscard]] static vk::Image create_image(VmaAllocator alloc, vk::Format format,
                                            vk::ImageUsageFlags usage,
                                            vk::SampleCountFlagBits sample_count,
                                            vk::Extent2D extent, api_c_str name,
                                            const image_shape& shape,
                                            VmaAllocation& allocation_, // These two are filled in
                                            VmaAllocationInfo& allocation_info_)
{
    const vk::ImageCreateInfo image_ci{
        vk::ImageCreateFlags{},
        vk::ImageType::e2D,
        format,
        vk::Extent3D{
            extent.width,
            extent.height,
            1,
        },
        shape.mip_levels,
        shape.layers,
        sample_count,
        vk::ImageTiling::eOptimal,
        usage,
    };

    const VmaAllocationCreateInfo allocation_ci{
        .usage = VMA_MEMORY_USAGE_GPU_ONLY,
    };

    vk::Image im;
    if (const auto rc = ::vmaCreateImage(alloc, std::bit_cast<const VkImageCreateInfo*>(&image_ci),
                                         &allocation_ci, std::bit_cast<VkImage*>(&im), &allocation_,
                                         &allocation_info_);
        rc != VK_SUCCESS) {
        throw std::system_error{vk::make_error_code(std::bit_cast<vk::Result>(rc)),
                                "vmaCreateImage"};
    }
    ::vmaSetAllocationName(alloc, allocation_, name.c_str());
    return im;
}

[[nodiscard]] vk::raii::ImageView create_image_view(const device& dev, vk::Image image,
                                                    vk::Format format, api_c_str name,
                                                    const image_shape& shape)
{
    const vk::ImageViewCreateInfo image_view_ci{
        vk::ImageViewCreateFlags{},
        image,
        shape.view_type,
        format,
        vk::ComponentMapping{},
        vk::ImageSubresourceRange{
            image_aspect(format),
            0,
            shape.mip_levels,
            0,
            shape.layers,
        },
    };

    return dev.named(dev.handle().createImageView(image_view_ci), name);
}

gpu_image::gpu_image(const device& dev, vk::Format format, vk::ImageUsageFlags usage,
                     vk::SampleCountFlagBits sample_count, vk::Extent2D extent, api_c_str name,
                     const image_shape& shape)
    : allocator_(dev.allocator())
    , image_(create_image(allocator_, format, usage, sample_count, extent, name, shape, allocation_,
                          allocation_info_))
    , image_view_(create_image_view(dev, image_, format, name, shape))
{
}

gpu_image::gpu_image(gpu_image&& rhs) noexcept
    : allocator_(rhs.allocator_)
    , allocation_(std::exchange(rhs.allocation_, nullptr))
    , allocation_info_(rhs.allocation_info_)
    , image_(std::exchange(rhs.image_, nullptr))
    , image_view_(std::exchange(rhs.image_view_, nullptr))
{
}

gpu_image& gpu_image::operator=(gpu_image&& rhs) noexcept
{
    std::swap(allocator_, rhs.allocator_);
    std::swap(allocation_, rhs.allocation_);
    std::swap(allocation_info_, rhs.allocation_info_);
    std::swap(image_, rhs.image_);
    std::swap(image_view_, rhs.image_view_);
    return *this;
}

gpu_image::~gpu_image() noexcept
{
    image_view_.clear();
    ::vmaDestroyImage(allocator_, image_, allocation_);
}

} // namespace gdemo
