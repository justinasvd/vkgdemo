// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <cassert>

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

    vk::raii::QueryPool timestamps_{nullptr};
    std::uint32_t timestamp_capacity_ = 0;
    std::uint32_t timestamp_count_ = 0;
    std::uint64_t timestamp_mask_;                  // Zero if the queue has no timestamps
    std::chrono::duration<double, std::nano> tick_; // What a timestamp counts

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
        return buffers_.emplace_back(allocator_, data, vk::BufferUsageFlagBits::eTransferSrc, name)
            .handle();
    }

    /// @brief Takes a buffer that has been replaced, but that frames in flight may still read.
    /// @details The next recording destroys it. By then the fence has signalled, and with it
    /// everything submitted earlier.
    void retire(gpu_memory_buffer&& buf) { buffers_.push_back(std::move(buf)); }

    /// @brief Makes room for the timestamps of this recording. Comes before the first one.
    void reserve_timestamps(const device& dev, std::uint32_t count);

    /// @brief Takes the time once the GPU is done with everything recorded so far.
    /// @details That includes the frames before this one, so the first timestamp is when this frame
    /// has the GPU for itself.
    void write_timestamp();

    /// @brief The time from each timestamp of the last recording to the next one.
    /// @details Comes after wait(), and before begin().
    /// @return Nothing if there was no recording yet, or if the GPU can't tell the time
    [[nodiscard]] std::vector<std::chrono::duration<double>> timestamp_intervals() const;
};

/// @brief The bits that count in the timestamps of the graphics queue.
[[nodiscard]] static std::uint64_t timestamp_mask(const device& dev)
{
    const std::uint32_t bits = dev.physical_device()
                                   .getQueueFamilyProperties()[dev.graphics_queue_family_index()]
                                   .timestampValidBits;
    return bits == 0 ? 0 : ~std::uint64_t{0} >> (64 - bits);
}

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
    , timestamp_mask_(timestamp_mask(dev))
    , tick_(dev.physical_device().getProperties().limits.timestampPeriod)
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
    timestamp_count_ = 0;
}

void frame_context::reserve_timestamps(const device& dev, std::uint32_t count)
{
    if (timestamp_mask_ == 0) {
        return;
    }
    if (timestamp_capacity_ < count) {
        // The GPU is done with the old ones since wait()
        timestamps_ = dev.named(dev.handle().createQueryPool(
                                    vk::QueryPoolCreateInfo{{}, vk::QueryType::eTimestamp, count}),
                                "timestamps");
        timestamp_capacity_ = count;
    }
    commands_.resetQueryPool(*timestamps_, 0, timestamp_capacity_);
}

void frame_context::write_timestamp()
{
    if (timestamp_mask_ != 0) {
        assert(timestamp_count_ < timestamp_capacity_);
        commands_.writeTimestamp2(vk::PipelineStageFlagBits2::eAllCommands, *timestamps_,
                                  timestamp_count_++);
    }
}

std::vector<std::chrono::duration<double>> frame_context::timestamp_intervals() const
{
    if (timestamp_count_ < 2) {
        return {};
    }
    const auto [rc, ticks] = timestamps_.getResults<std::uint64_t>(
        0, timestamp_count_, timestamp_count_ * sizeof(std::uint64_t), sizeof(std::uint64_t),
        vk::QueryResultFlagBits::e64);
    if (rc != vk::Result::eSuccess) {
        return {};
    }
    // The counter may wrap around
    return ticks | std::views::pairwise_transform([this](std::uint64_t from, std::uint64_t to) {
               return std::chrono::duration<double>{
                   static_cast<double>((to - from) & timestamp_mask_) * tick_};
           }) |
           std::ranges::to<std::vector>();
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
