// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <vk_mem_alloc.h>

#include <spdlog/spdlog.h>

#include <cassert>

export module gdemo:gpu_memory_buffer;

export import :api_c_str;

import vulkan;

namespace gdemo
{

// Who can access the memory of a buffer.
export enum class memory_domain {
    device, // Fast for the GPU, and out of reach of the CPU
    upload, // Written by the CPU, and read by the GPU
};

// A buffer, which stays mapped for as long as it lives if it is in memory_domain::upload.
export class [[nodiscard("gpu_memory_buffer owns a GPU resource and must not be discarded")]]
gpu_memory_buffer
{
private:
    VmaAllocator allocator_;
    vk::Buffer buffer_;

    VmaAllocation allocation_;
    VmaAllocationInfo allocation_info_;

public:
    using allocator_type = VmaAllocator;

    /// Leaves the contents uninitialized.
    /// @param name Shown by debuggers; may be null
    gpu_memory_buffer(allocator_type alloc, vk::DeviceSize size, vk::BufferUsageFlags buffer_usage,
                      memory_domain domain, api_c_str name = nullptr);

    // Makes a buffer in memory_domain::upload that holds a copy of `data`.
    gpu_memory_buffer(allocator_type alloc, std::span<const std::byte> data,
                      vk::BufferUsageFlags buffer_usage, api_c_str name = nullptr);

    gpu_memory_buffer(const gpu_memory_buffer&) = delete;
    gpu_memory_buffer& operator=(const gpu_memory_buffer&) = delete;

    gpu_memory_buffer(gpu_memory_buffer&& rhs) noexcept;
    gpu_memory_buffer& operator=(gpu_memory_buffer&& rhs) noexcept;

    ~gpu_memory_buffer() noexcept;

    [[nodiscard]] const char* name() const noexcept { return allocation_info_.pName; }

    [[nodiscard]] const vk::Buffer& handle() const noexcept { return buffer_; }

    // Overwrites the start of the buffer, which must be in memory_domain::upload. `data` must fit.
    void update(std::span<const std::byte> data)
    {
        if (allocation_info_.pMappedData == nullptr) {
            throw std::logic_error{"Only buffers in memory_domain::upload can be updated"};
        }
        assert(data.size() <= allocation_info_.size);
        std::memcpy(allocation_info_.pMappedData, data.data(), data.size());
    }

    template <typename T> void update(std::span<const T> data) { update(std::as_bytes(data)); }
};

gpu_memory_buffer::gpu_memory_buffer(allocator_type alloc, vk::DeviceSize size,
                                     vk::BufferUsageFlags buffer_usage, memory_domain domain,
                                     api_c_str name)
    : allocator_((assert(alloc), alloc))
{
    spdlog::trace("Creating GPU memory buffer of size {} for {}", size,
                  name ? name.c_str() : "<unknown>");

    const vk::BufferCreateInfo buffer_ci{vk::BufferCreateFlags{}, size, buffer_usage};

    const VmaAllocationCreateInfo allocation_ci{
        .flags = domain == memory_domain::upload ? VMA_ALLOCATION_CREATE_MAPPED_BIT
                                                 : VmaAllocationCreateFlags{},
        .usage = domain == memory_domain::upload ? VMA_MEMORY_USAGE_CPU_ONLY // Host coherent
                                                 : VMA_MEMORY_USAGE_GPU_ONLY,
    };

    const VkResult rc = ::vmaCreateBuffer(
        allocator_, std::bit_cast<const VkBufferCreateInfo*>(&buffer_ci), &allocation_ci,
        std::bit_cast<VkBuffer*>(&buffer_), &allocation_, &allocation_info_);
    if (rc != VK_SUCCESS) {
        throw std::system_error{vk::make_error_code(std::bit_cast<vk::Result>(rc)),
                                "vmaCreateBuffer"};
    }
    ::vmaSetAllocationName(alloc, allocation_, name.c_str());
}

gpu_memory_buffer::gpu_memory_buffer(allocator_type alloc, std::span<const std::byte> data,
                                     vk::BufferUsageFlags buffer_usage, api_c_str name)
    : gpu_memory_buffer(alloc, data.size(), buffer_usage, memory_domain::upload, name)
{
    update(data);
}

gpu_memory_buffer::gpu_memory_buffer(gpu_memory_buffer&& rhs) noexcept
    : allocator_(rhs.allocator_)
    , buffer_(std::exchange(rhs.buffer_, nullptr))
    , allocation_(std::exchange(rhs.allocation_, nullptr))
    , allocation_info_(rhs.allocation_info_)
{
}

gpu_memory_buffer& gpu_memory_buffer::operator=(gpu_memory_buffer&& rhs) noexcept
{
    std::swap(allocator_, rhs.allocator_);
    std::swap(buffer_, rhs.buffer_);
    std::swap(allocation_, rhs.allocation_);
    std::swap(allocation_info_, rhs.allocation_info_);
    return *this;
}

gpu_memory_buffer::~gpu_memory_buffer() noexcept
{
    ::vmaDestroyBuffer(allocator_, buffer_, allocation_);
}

} // namespace gdemo
