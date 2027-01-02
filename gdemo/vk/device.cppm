// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <vk_mem_alloc.h>

#include <spdlog/spdlog.h>

export module gdemo:device;

import :window_surface;
import :api_c_str;

namespace gdemo
{

// The GPU, the logical device on it, its queue, and its memory allocator.
export class [[nodiscard("device owns a GPU resource and must not be discarded")]] device
{
    vk::PhysicalDeviceFeatures enabled_features_;

    vk::raii::PhysicalDevice physical_device_;

    std::uint32_t graphics_queue_family_index_;

    vk::raii::Device device_;

    vk::raii::Queue graphics_queue_;

    struct vmaallocator_deleter {
        static void operator()(VmaAllocator p) noexcept { vmaDestroyAllocator(p); }
    };
    std::unique_ptr<VmaAllocator_T, vmaallocator_deleter> allocator_;

public:
    /// Picks a GPU that can draw on `surface` and supports Vulkan 1.3, arrays of textures that
    /// shaders can index freely, and what is required.
    /// @param gpu_index Index among the suitable GPUs; the best one by default
    /// @exception std::runtime_error No GPU is suitable
    /// @exception std::invalid_argument `gpu_index` is out of range
    device(const instance& inst, const window_surface& surface,
           std::span<const char* const> required_extensions,
           const vk::PhysicalDeviceFeatures& required_features = {},
           std::optional<unsigned int> gpu_index = std::nullopt);

    [[nodiscard]] const vk::raii::Device& handle() const noexcept { return device_; }

    [[nodiscard]] const vk::raii::PhysicalDevice& physical_device() const noexcept
    {
        return physical_device_;
    }

    [[nodiscard]] VmaAllocator allocator() const { return allocator_.get(); }

    // What was required, and optional features as far as the GPU supports them.
    [[nodiscard]] const vk::PhysicalDeviceFeatures& enabled_device_features() const noexcept
    {
        return enabled_features_;
    }

    [[nodiscard]] std::uint32_t graphics_queue_family_index() const noexcept
    {
        return graphics_queue_family_index_;
    }

    [[nodiscard]] const vk::raii::Queue& graphics_queue() const noexcept { return graphics_queue_; }

    // Names an object for validation messages and debuggers. Does nothing in release builds, or
    // without VK_EXT_debug_utils.
    void set_object_name(const void* object, vk::ObjectType object_type, api_c_str name) const;

    /// @return `obj`, which got a name. This is for objects that have just been created.
    template <typename T> [[nodiscard]] T named(T obj, api_c_str name) const
    {
        set_object_name(*obj, obj.objectType, name);
        return obj;
    }

    // The set lives for as long as the pool.
    [[nodiscard]] vk::DescriptorSet allocate_descriptor_set(vk::DescriptorPool pool,
                                                            vk::DescriptorSetLayout layout,
                                                            api_c_str name) const;

    vk::Result present(const vk::PresentInfoKHR& present_info) const;
};

// Higher is better.
constexpr unsigned int device_type_rating(vk::PhysicalDeviceType devtype) noexcept
{
    switch (devtype) {
    case vk::PhysicalDeviceType::eDiscreteGpu:
        return 2;
    case vk::PhysicalDeviceType::eIntegratedGpu:
        return 1;
    default:
        return 0;
    }
}

[[nodiscard]] inline bool is_extension_supported(
    std::span<const vk::ExtensionProperties> extensions, std::string_view extension_name) noexcept
{
    return std::ranges::contains(std::views::transform(extensions,
                                                       [](const vk::ExtensionProperties& prop) {
                                                           return std::string_view{
                                                               prop.extensionName};
                                                       }),
                                 extension_name);
}

inline constexpr std::uint32_t queue_family_npos = std::numeric_limits<std::uint32_t>::max();

// The graphics queue also presents, and runs compute shaders.
[[nodiscard]] static std::uint32_t select_graphics_queue_family(const vk::raii::PhysicalDevice& dev,
                                                                const window_surface& surface)
{
    for (std::uint32_t index = 0; const auto& prop : dev.getQueueFamilyProperties()) {
        if ((prop.queueFlags & vk::QueueFlagBits::eGraphics) &&
            (prop.queueFlags & vk::QueueFlagBits::eCompute) &&
            dev.getSurfaceSupportKHR(index, surface.handle())) {
            return index;
        }
        ++index;
    }
    return queue_family_npos;
}

// The comparison operators of vk::PhysicalDeviceFeatures are lexicographic, which doesn't tell
// whether each of the features is there.
[[nodiscard]] constexpr bool supports_features(const vk::PhysicalDeviceFeatures& supported,
                                               const vk::PhysicalDeviceFeatures& required) noexcept
{
    // The struct consists of nothing but flags
    using flags = std::array<vk::Bool32, sizeof(vk::PhysicalDeviceFeatures) / sizeof(vk::Bool32)>;
    return std::ranges::equal(std::bit_cast<flags>(supported), std::bit_cast<flags>(required),
                              [](vk::Bool32 has, vk::Bool32 needs) { return has || !needs; });
}

// For draw calls that use many textures. They are optional, but every GPU for the desktop has them.
[[nodiscard]] static vk::PhysicalDeviceVulkan12Features texture_array_features() noexcept
{
    vk::PhysicalDeviceVulkan12Features res;
    res.runtimeDescriptorArray = true;
    res.shaderSampledImageArrayNonUniformIndexing = true;
    return res;
}

[[nodiscard]] static bool supports_texture_arrays(const vk::raii::PhysicalDevice& dev)
{
    const auto features =
        dev.getFeatures2<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceVulkan12Features>()
            .get<vk::PhysicalDeviceVulkan12Features>();
    return features.runtimeDescriptorArray && features.shaderSampledImageArrayNonUniformIndexing;
}

/// Takes the one with the given index or else the highest rated GPU among the suitable ones.
/// @param[in,out] enabled_features In: what is required. Out: also the optional ones that it
/// supports.
[[nodiscard]] static vk::raii::PhysicalDevice select_physical_device(
    const instance& inst, const window_surface& surface,
    std::span<const char* const> required_extensions, std::optional<unsigned int> gpu_index,
    vk::PhysicalDeviceFeatures& enabled_features)
{
    auto physical_devices = inst.enumerate_physical_devices();
    std::erase_if(physical_devices, [&surface, required_extensions,
                                     &enabled_features](const vk::raii::PhysicalDevice& dev) {
        // Is too old, can't draw on this surface, or lacks a feature
        if (dev.getProperties().apiVersion < instance::required_api_version ||
            select_graphics_queue_family(dev, surface) == queue_family_npos ||
            !supports_features(dev.getFeatures(), enabled_features) ||
            !supports_texture_arrays(dev))
            return true;

        // Lacks an extension
        if (!required_extensions.empty()) {
            const auto prop = dev.enumerateDeviceExtensionProperties();
            for (std::string_view ext : required_extensions) {
                if (!is_extension_supported(prop, ext))
                    return true;
            }
        }
        return false;
    });

    if (physical_devices.empty()) {
        throw std::runtime_error{"No suitable physical devices found"};
    }

    auto pit = physical_devices.begin();
    if (gpu_index) {
        spdlog::trace("GPU index {} specified", *gpu_index);
        if (*gpu_index >= physical_devices.size()) {
            throw std::invalid_argument{"Invalid GPU index"};
        }
        std::advance(pit, *gpu_index);
    } else {
        pit =
            std::ranges::max_element(physical_devices, {}, [](const vk::raii::PhysicalDevice& dev) {
                const vk::DeviceSize type_rating =
                    device_type_rating(dev.getProperties().deviceType);

                // Only the largest heap counts. Integrated GPUs may flag shared system memory as
                // eDeviceLocal, and could beat a discrete one by the sum.
                const auto mem = dev.getMemoryProperties();
                vk::DeviceSize max_device_local = 0;
                for (std::uint32_t i = 0; i != mem.memoryHeapCount; ++i) {
                    const auto& heap = mem.memoryHeaps[i];
                    if (heap.flags & vk::MemoryHeapFlagBits::eDeviceLocal) {
                        max_device_local = std::max(max_device_local, heap.size);
                    }
                }

                // The type outweighs the memory, which is in MiB
                return (type_rating << 30) + (max_device_local >> 20);
            });
    }

    spdlog::debug("Selected graphics card: {}", std::string_view{pit->getProperties().deviceName});
    // Not everything that is supported, because some features have a cost even if nothing uses
    // them, such as robustBufferAccess
    enabled_features.samplerAnisotropy = pit->getFeatures().samplerAnisotropy;
    return *pit;
}

[[nodiscard]] static vk::raii::Device create_device(
    const vk::raii::PhysicalDevice& dev, std::span<const char* const> required_extensions,
    const vk::PhysicalDeviceFeatures& enabled_features, std::uint32_t graphics_queue_family_index)
{
    spdlog::trace("Graphics queue family index: {}", graphics_queue_family_index);

    static constexpr float queue_priority = 1.0f; // Irrelevant, as there is only one queue
    const vk::DeviceQueueCreateInfo queue_ci{
        {},
        graphics_queue_family_index,
        1,
        &queue_priority,
    };
    vk::PhysicalDeviceVulkan12Features features12 = texture_array_features();
    // Every device with Vulkan 1.3 has these
    vk::PhysicalDeviceVulkan13Features features13;
    features13.pNext = &features12;
    features13.synchronization2 = true;
    features13.dynamicRendering = true;
    features13.maintenance4 = true; // For the memory requirements of images that don't exist yet

    const vk::DeviceCreateInfo device_ci{
        {},
        1,
        &queue_ci,
        0,
        nullptr,
        static_cast<std::uint32_t>(required_extensions.size()),
        required_extensions.data(),
        &enabled_features,
        &features13,
    };

    spdlog::trace("Creating the device");
    return dev.createDevice(device_ci);
}

device::device(const instance& inst, const window_surface& surface,
               std::span<const char* const> required_extensions,
               const vk::PhysicalDeviceFeatures& required_features,
               std::optional<unsigned int> gpu_index)
    : enabled_features_(required_features)
    , physical_device_(
          select_physical_device(inst, surface, required_extensions, gpu_index, enabled_features_))
    , graphics_queue_family_index_(select_graphics_queue_family(physical_device_, surface))
    , device_(create_device(physical_device_, required_extensions, enabled_features_,
                            graphics_queue_family_index_))
    , graphics_queue_(device_.getQueue(graphics_queue_family_index_, 0))
{
    spdlog::trace("Creating Vulkan memory allocator");

    const VmaVulkanFunctions vma_vulkan_fn{
        .vkGetInstanceProcAddr = inst.dispatcher()->vkGetInstanceProcAddr,
        .vkGetDeviceProcAddr = device_.getDispatcher()->vkGetDeviceProcAddr,
    };
    const VmaAllocatorCreateInfo vma_allocator_ci{
        .physicalDevice = *physical_device_,
        .device = *device_,
        .pVulkanFunctions = &vma_vulkan_fn,
        .instance = inst.handle(),
        .vulkanApiVersion = instance::required_api_version,
    };

    VmaAllocator tmp{VK_NULL_HANDLE};
    const VkResult rc = vmaCreateAllocator(&vma_allocator_ci, &tmp);
    if (rc != VK_SUCCESS) {
        throw std::system_error{vk::make_error_code(std::bit_cast<vk::Result>(rc)),
                                "vmaCreateAllocator"};
    }
    allocator_.reset(tmp);
}

void device::set_object_name(const void* object, vk::ObjectType object_type, api_c_str name) const
{
#if !defined(NDEBUG)
    // Null without VK_EXT_debug_utils
    const auto set_name = device_.getDispatcher()->vkSetDebugUtilsObjectNameEXT;
    if (set_name == nullptr) {
        return;
    }

    assert(object);

    const vk::DebugUtilsObjectNameInfoEXT name_info{
        object_type,
        reinterpret_cast<std::uint64_t>(object),
        name.c_str(),
    };

    const VkResult rc =
        set_name(*device_, std::bit_cast<const VkDebugUtilsObjectNameInfoEXT*>(&name_info));
    if (rc != VK_SUCCESS) {
        throw std::system_error{vk::make_error_code(std::bit_cast<vk::Result>(rc)),
                                "vkSetDebugUtilsObjectNameEXT"};
    }
#endif
}

vk::DescriptorSet device::allocate_descriptor_set(vk::DescriptorPool pool,
                                                  vk::DescriptorSetLayout layout,
                                                  api_c_str name) const
{
    // A vk::raii::DescriptorSet would free itself, which takes a pool that allows it
    const vk::DescriptorSet ds =
        (*device_).allocateDescriptorSets({pool, 1, &layout}, *device_.getDispatcher()).front();
    set_object_name(ds, vk::ObjectType::eDescriptorSet, name);
    return ds;
}

vk::Result device::present(const vk::PresentInfoKHR& present_info) const
{
    // The raii overload throws on eErrorOutOfDateKHR, which callers have to handle
    return (*graphics_queue_).presentKHR(&present_info, *graphics_queue_.getDispatcher());
}

} // namespace gdemo
