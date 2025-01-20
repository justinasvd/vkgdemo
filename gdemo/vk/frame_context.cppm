// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <vk_mem_alloc.h>

export module gdemo:frame_context;

import :device;
import :gpu_memory_buffer;

namespace gdemo
{

/// @brief What a frame records its commands to, and what these commands refer to.
/// @details There is one for each frame in flight. Recording on several threads would take a pool
/// for each of them.
export class [[nodiscard("frame_context owns GPU resources and must not be discarded")]]
frame_context
{
    vk::raii::CommandPool pool_;
    vk::raii::CommandBuffer commands_;
    vk::raii::Fence finished_; // Starts out as signalled, so that the first wait() returns
    vk::raii::Semaphore image_available_;

    VmaAllocator allocator_;

    // They live until the next recording, and aren't pooled, because VMA makes allocations cheap
    std::vector<gpu_memory_buffer> buffers_;

public:
    explicit frame_context(const device& dev);

    /// @brief Blocks until the GPU is done with what was submitted last, if anything.
    /// @exception std::system_error The device is lost
    void wait() const;

    /// @brief Starts recording, and drops what the previous recording kept alive.
    /// @details Comes after wait(). The commands must be submitted, or the next wait() never ends.
    void begin();

    /// @brief Ends the recording and submits it to the graphics queue.
    /// @param finished Signalled once everything has executed
    void submit(const device& dev, vk::Semaphore finished) const;

    [[nodiscard]] const vk::raii::CommandBuffer& commands() const noexcept { return commands_; }

    /// @brief Has to be signalled once the swapchain image may be drawn to.
    [[nodiscard]] vk::Semaphore image_available() const noexcept { return *image_available_; }

    /// @brief Copies `data` to host-visible memory that is valid until the next recording starts.
    /// @param name Shown by debuggers; may be null
    [[nodiscard]] vk::Buffer create_staging_buffer(std::span<const std::byte> data, api_c_str name)
    {
        return buffers_
            .emplace_back(allocator_, data, vk::BufferUsageFlagBits::eTransferSrc, name)
            .handle();
    }

    /// @brief Takes a buffer that has been replaced, but that frames in flight may still read.
    /// @details The next recording destroys it. By then the fence has signalled, and with it
    /// everything submitted earlier.
    void retire(gpu_memory_buffer&& buf) { buffers_.push_back(std::move(buf)); }
};

frame_context::frame_context(const device& dev)
    : pool_(dev.named(dev.handle().createCommandPool(vk::CommandPoolCreateInfo{
                          vk::CommandPoolCreateFlagBits::eResetCommandBuffer |
                              vk::CommandPoolCreateFlagBits::eTransient,
                          dev.graphics_queue_family_index(),
                      }),
                      "graphics pool"))
    , commands_(dev.named(std::move(dev.handle()
                                        .allocateCommandBuffers(vk::CommandBufferAllocateInfo{
                                            *pool_, vk::CommandBufferLevel::ePrimary, 1})
                                        .front()),
                          "render graph"))
    , finished_(dev.named(
          dev.handle().createFence(vk::FenceCreateInfo{vk::FenceCreateFlagBits::eSignaled}),
          "render graph"))
    , image_available_(dev.named(dev.handle().createSemaphore(vk::SemaphoreCreateInfo{}),
                                 "Swapchain image available"))
    , allocator_(dev.allocator())
{
}

void frame_context::wait() const
{
    while (finished_.getDevice().waitForFences(
               *finished_, true, std::numeric_limits<std::uint64_t>::max(),
               *finished_.getDispatcher()) == vk::Result::eTimeout) {
    }
}

void frame_context::begin()
{
    finished_.getDevice().resetFences(*finished_, *finished_.getDispatcher());
    commands_.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    buffers_.clear();
}

void frame_context::submit(const device& dev, vk::Semaphore finished) const
{
    commands_.end();

    // The swapchain image is only drawn to
    const vk::SemaphoreSubmitInfo wait_info{image_available(), 0,
                                            vk::PipelineStageFlagBits2::eColorAttachmentOutput};
    const vk::CommandBufferSubmitInfo commands_info{*commands_};
    const vk::SemaphoreSubmitInfo signal_info{finished, 0,
                                              vk::PipelineStageFlagBits2::eAllCommands};
    dev.graphics_queue().submit2(
        vk::SubmitInfo2{{}, 1, &wait_info, 1, &commands_info, 1, &signal_info}, *finished_);
}

} // namespace gdemo
