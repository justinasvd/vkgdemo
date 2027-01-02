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

/// @brief How many mip levels it takes to get down to a single texel.
[[nodiscard]] constexpr std::uint32_t mip_level_count(vk::Extent2D extent) noexcept
{
    return static_cast<std::uint32_t>(std::bit_width(std::max(extent.width, extent.height)));
}

[[nodiscard]] constexpr vk::Extent2D mip_extent(vk::Extent2D extent, std::uint32_t level) noexcept
{
    return {std::max(extent.width >> level, 1u), std::max(extent.height >> level, 1u)};
}

/// @brief Device memory for images that take turns in it.
/// @details They have to go first.
export class [[nodiscard("shared_image_memory owns GPU memory and must not be discarded")]]
shared_image_memory
{
    struct deleter {
        VmaAllocator allocator;
        void operator()(VmaAllocation p) const noexcept { ::vmaFreeMemory(allocator, p); }
    };
    std::unique_ptr<VmaAllocation_T, deleter> allocation_;

public:
    shared_image_memory(const device& dev, const vk::MemoryRequirements& requirements,
                        api_c_str name = nullptr);

    [[nodiscard]] VmaAllocation allocation() const noexcept { return allocation_.get(); }
};

// An image in device memory, and a view of all of it.
export class [[nodiscard("gpu_image owns a GPU resource and must not be discarded")]] gpu_image
{
    VmaAllocator allocator_;
    VmaAllocation allocation_; // Null if the memory is shared

    vk::Image image_;
    vk::raii::ImageView image_view_;

public:
    using allocator_type = VmaAllocator;

    /// @param name Shown by debuggers; may be null
    /// @param shape All of it is covered by the view
    gpu_image(const device& dev, vk::Format format, vk::ImageUsageFlags usage,
              vk::SampleCountFlagBits sample_count, vk::Extent2D extent, api_c_str name = nullptr,
              const image_shape& shape = {});

    /// @brief Puts the image into memory that others use, too.
    /// @param offset Has to fit requirements()
    /// @param name Shown by debuggers; may be null
    gpu_image(const device& dev, vk::Format format, vk::ImageUsageFlags usage, vk::Extent2D extent,
              const shared_image_memory& memory, vk::DeviceSize offset, api_c_str name = nullptr,
              const image_shape& shape = {});

    /// @brief What shared memory has to provide for such an image.
    [[nodiscard]] static vk::MemoryRequirements requirements(const device& dev, vk::Format format,
                                                             vk::ImageUsageFlags usage,
                                                             vk::Extent2D extent,
                                                             const image_shape& shape = {});

    gpu_image(const gpu_image&) = delete;
    gpu_image& operator=(const gpu_image&) = delete;

    gpu_image(gpu_image&& rhs) noexcept;
    gpu_image& operator=(gpu_image&& rhs) noexcept;

    ~gpu_image() noexcept;

    [[nodiscard]] vk::Image image() const { return image_; }
    [[nodiscard]] vk::ImageView view() const { return image_view_; }
};

static void check(VkResult rc, const char* what)
{
    if (rc != VK_SUCCESS) {
        throw std::system_error{vk::make_error_code(std::bit_cast<vk::Result>(rc)), what};
    }
}

shared_image_memory::shared_image_memory(const device& dev,
                                         const vk::MemoryRequirements& requirements, api_c_str name)
{
    const VmaAllocationCreateInfo allocation_ci{
        .flags = VMA_ALLOCATION_CREATE_CAN_ALIAS_BIT,
        .usage = VMA_MEMORY_USAGE_GPU_ONLY,
    };
    VmaAllocation allocation{};
    check(::vmaAllocateMemory(dev.allocator(),
                              std::bit_cast<const VkMemoryRequirements*>(&requirements),
                              &allocation_ci, &allocation, nullptr),
          "vmaAllocateMemory");
    allocation_ = {allocation, deleter{dev.allocator()}};
    ::vmaSetAllocationName(dev.allocator(), allocation, name.c_str());
}

[[nodiscard]] static constexpr vk::ImageCreateInfo image_create_info(
    vk::Format format, vk::ImageUsageFlags usage, vk::SampleCountFlagBits sample_count,
    vk::Extent2D extent, const image_shape& shape) noexcept
{
    return {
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
}

/// @param[out] allocation The memory of the image
[[nodiscard]] static vk::Image create_image(VmaAllocator alloc, const vk::ImageCreateInfo& image_ci,
                                            api_c_str name, VmaAllocation& allocation)
{
    const VmaAllocationCreateInfo allocation_ci{
        .usage = VMA_MEMORY_USAGE_GPU_ONLY,
    };

    vk::Image im;
    check(::vmaCreateImage(alloc, std::bit_cast<const VkImageCreateInfo*>(&image_ci),
                           &allocation_ci, std::bit_cast<VkImage*>(&im), &allocation, nullptr),
          "vmaCreateImage");
    ::vmaSetAllocationName(alloc, allocation, name.c_str());
    return im;
}

[[nodiscard]] static vk::Image create_image(VmaAllocator alloc, const vk::ImageCreateInfo& image_ci,
                                            VmaAllocation memory, vk::DeviceSize offset)
{
    vk::Image im;
    check(::vmaCreateAliasingImage2(alloc, memory, offset,
                                    std::bit_cast<const VkImageCreateInfo*>(&image_ci),
                                    std::bit_cast<VkImage*>(&im)),
          "vmaCreateAliasingImage2");
    return im;
}

/// @param shape Of the view
[[nodiscard]] vk::raii::ImageView create_image_view(const device& dev, vk::Image image,
                                                    vk::Format format, api_c_str name,
                                                    const image_shape& shape,
                                                    std::uint32_t first_level = 0)
{
    const vk::ImageViewCreateInfo image_view_ci{
        vk::ImageViewCreateFlags{},
        image,
        shape.view_type,
        format,
        vk::ComponentMapping{},
        vk::ImageSubresourceRange{
            image_aspect(format),
            first_level,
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
    , image_(create_image(allocator_, image_create_info(format, usage, sample_count, extent, shape),
                          name, allocation_))
    , image_view_(create_image_view(dev, image_, format, name, shape))
{
}

gpu_image::gpu_image(const device& dev, vk::Format format, vk::ImageUsageFlags usage,
                     vk::Extent2D extent, const shared_image_memory& memory, vk::DeviceSize offset,
                     api_c_str name, const image_shape& shape)
    : allocator_(dev.allocator())
    , allocation_(nullptr)
    , image_(create_image(
          allocator_, image_create_info(format, usage, vk::SampleCountFlagBits::e1, extent, shape),
          memory.allocation(), offset))
    , image_view_(create_image_view(dev, image_, format, name, shape))
{
}

vk::MemoryRequirements gpu_image::requirements(const device& dev, vk::Format format,
                                               vk::ImageUsageFlags usage, vk::Extent2D extent,
                                               const image_shape& shape)
{
    const vk::ImageCreateInfo image_ci =
        image_create_info(format, usage, vk::SampleCountFlagBits::e1, extent, shape);
    return dev.handle()
        .getImageMemoryRequirements(vk::DeviceImageMemoryRequirements{&image_ci})
        .memoryRequirements;
}

gpu_image::gpu_image(gpu_image&& rhs) noexcept
    : allocator_(rhs.allocator_)
    , allocation_(std::exchange(rhs.allocation_, nullptr))
    , image_(std::exchange(rhs.image_, nullptr))
    , image_view_(std::exchange(rhs.image_view_, nullptr))
{
}

gpu_image& gpu_image::operator=(gpu_image&& rhs) noexcept
{
    std::swap(allocator_, rhs.allocator_);
    std::swap(allocation_, rhs.allocation_);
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
