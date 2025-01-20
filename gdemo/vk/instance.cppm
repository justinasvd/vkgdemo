// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#include <spdlog/spdlog.h>

export module gdemo:instance;

import std;
import vulkan;

namespace gdemo
{
struct fmt_api_version {
    unsigned int version;
};
} // namespace gdemo

template <>
struct spdlog::fmt_lib::formatter<gdemo::fmt_api_version>
    : spdlog::fmt_lib::formatter<std::string_view> {
    auto format(gdemo::fmt_api_version v, auto& ctx) const
    {
        return spdlog::fmt_lib::format_to(ctx.out(), "{}.{}.{}", vk::apiVersionMajor(v.version),
                                          vk::apiVersionMinor(v.version),
                                          vk::apiVersionPatch(v.version));
    }
};

#if !defined(SPDLOG_USE_STD_FORMAT)
// Make it work with std::format as well
template <> struct std::formatter<gdemo::fmt_api_version> : std::formatter<std::string_view> {
    auto format(gdemo::fmt_api_version v, std::format_context& ctx) const
    {
        return spdlog::fmt_lib::formatter<gdemo::fmt_api_version>{}.format(v, ctx);
    }
};
#endif // SPDLOG_USE_STD_FORMAT

namespace gdemo
{

// The Vulkan instance. Debug builds log validation messages.
export class [[nodiscard("instance owns a GPU resource and must not be discarded")]] instance
{
public:
    static constexpr std::uint32_t required_api_version = vk::ApiVersion13;

    /// @param required_extensions Creation fails if any of these is missing
    /// @param optional_layers Dropped if unavailable
    /// @param optional_extensions Dropped if unavailable
    instance(const std::string& application_name, const std::string& engine_name,
             std::uint32_t application_version, std::uint32_t engine_version,
             std::span<const char* const> required_extensions,
             std::vector<const char*> optional_layers = {},
             std::vector<const char*> optional_extensions = {});

    [[nodiscard]] const vk::Instance& handle() const noexcept { return *instance_; }

    [[nodiscard]] auto dispatcher() const noexcept { return instance_.getDispatcher(); }

    // Takes ownership of `surface`.
    [[nodiscard]] vk::raii::SurfaceKHR wrap_surface(vk::SurfaceKHR surface) const
    {
        return vk::raii::SurfaceKHR{instance_, surface};
    }

    [[nodiscard]] std::vector<vk::raii::PhysicalDevice> enumerate_physical_devices() const
    {
        return instance_.enumeratePhysicalDevices();
    }

private:
    vk::raii::Context context_;
    vk::raii::Instance instance_;
#if !defined(NDEBUG)
    vk::raii::DebugUtilsMessengerEXT debug_messenger_;
#endif
};

template <typename T> struct property_name;

template <> struct property_name<vk::LayerProperties> {
    static std::string_view name() noexcept { return "layers"; }
    static std::string_view operator()(const vk::LayerProperties& prop) noexcept
    {
        return prop.layerName;
    }
};

template <> struct property_name<vk::ExtensionProperties> {
    static std::string_view name() noexcept { return "extensions"; }
    static std::string_view operator()(const vk::ExtensionProperties& prop) noexcept
    {
        return prop.extensionName;
    }
};

template <typename T>
inline void erase_unsupported(std::vector<const char*>& elem, const std::vector<T>& supported)
{
    using prop_name_t = property_name<T>;

    auto pnam = std::views::transform(supported, prop_name_t{});
    std::erase_if(elem, [pnam](std::string_view e) { return !std::ranges::contains(pnam, e); });
    if (!elem.empty()) {
        spdlog::trace("Enabled optional instance {}", prop_name_t::name());
        for (const char* e : elem) {
            spdlog::trace("   - {}", e);
        }
    }
}

[[nodiscard]] static vk::raii::Instance create_instance(
    const vk::raii::Context& ctx, //
    const std::string& application_name, const std::string& engine_name,
    const std::uint32_t application_version, const std::uint32_t engine_version,
    std::span<const char* const> required_extensions, std::vector<const char*> optional_layers,
    std::vector<const char*> optional_extensions)
{
    assert(!application_name.empty());
    assert(!engine_name.empty());

    spdlog::trace("Application: {} version: {}", application_name,
                  fmt_api_version{application_version});
    spdlog::trace("Engine: {} version: {}", engine_name, fmt_api_version{engine_version});

    const std::uint32_t available_api_version = ctx.enumerateInstanceVersion();
    spdlog::trace("Required Vulkan API version: {}. Available API version: {}",
                  fmt_api_version{instance::required_api_version},
                  fmt_api_version{available_api_version});

    if (available_api_version < instance::required_api_version) {
        throw std::runtime_error{std::format(
            "Your system does not support the required version of Vulkan API. Required version: "
            "{}. Available Vulkan API version on this machine: {}. Please update your graphics "
            "drivers!",
            fmt_api_version{instance::required_api_version},
            fmt_api_version{available_api_version})};
    }

    spdlog::trace("Required instance extensions");
    for (const char* e : required_extensions) {
        spdlog::trace("   - {}", e);
    }

    erase_unsupported(optional_layers, ctx.enumerateInstanceLayerProperties());
    erase_unsupported(optional_extensions, ctx.enumerateInstanceExtensionProperties());

    optional_extensions.insert(optional_extensions.end(), required_extensions.begin(),
                               required_extensions.end());

    const vk::ApplicationInfo app_info{application_name.c_str(), application_version,
                                       engine_name.c_str(), engine_version,
                                       instance::required_api_version};

    // Required by eEnumeratePortabilityKHR
    optional_extensions.push_back(vk::KHRPortabilityEnumerationExtensionName);

    return vk::raii::Instance{ctx, vk::InstanceCreateInfo{
                                       vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR,
                                       &app_info,
                                       static_cast<unsigned int>(optional_layers.size()),
                                       optional_layers.data(),
                                       static_cast<unsigned int>(optional_extensions.size()),
                                       optional_extensions.data()
                                   }};
}

static vk::Bool32 renderer_debug_callback(
    vk::DebugUtilsMessageSeverityFlagBitsEXT severity,
    vk::DebugUtilsMessageTypeFlagsEXT message_type,
    const vk::DebugUtilsMessengerCallbackDataEXT* callback_data, void* /*user_data*/)
{
    spdlog::level::level_enum lvl = spdlog::level::level_enum::trace;
    if (severity & vk::DebugUtilsMessageSeverityFlagBitsEXT::eError) {
        lvl = spdlog::level::level_enum::err;
    } else if (severity & vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning) {
        lvl = spdlog::level::level_enum::warn;
    } else if (severity & vk::DebugUtilsMessageSeverityFlagBitsEXT::eInfo) {
        lvl = spdlog::level::level_enum::info;
    }

    spdlog::log(lvl, callback_data->pMessage);

    return vk::False;
}

[[nodiscard]] static vk::raii::DebugUtilsMessengerEXT create_debug_callback(
    const vk::raii::Instance& inst)
{
    spdlog::trace("Creating Vulkan debug messenger");

    try {
        const vk::DebugUtilsMessengerCreateInfoEXT debug_ci{
            {},
            vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning |
                vk::DebugUtilsMessageSeverityFlagBitsEXT::eError,
            vk::DebugUtilsMessageTypeFlagBitsEXT::eGeneral |
                vk::DebugUtilsMessageTypeFlagBitsEXT::eValidation |
                vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance,
            &renderer_debug_callback,
        };
        return inst.createDebugUtilsMessengerEXT(debug_ci);
    } catch (const vk::SystemError& e) {
        spdlog::warn("Could not create Vulkan debug messenger: {}", e.what());
    }

    return vk::raii::DebugUtilsMessengerEXT{inst, nullptr};
}

instance::instance(const std::string& application_name, const std::string& engine_name,
                   const std::uint32_t application_version, const std::uint32_t engine_version,
                   std::span<const char* const> required_extensions,
                   std::vector<const char*> optional_layers,
                   std::vector<const char*> optional_extensions)
    : context_{}
    , instance_(create_instance(context_, //
                                application_name, engine_name, application_version, engine_version,
                                required_extensions, std::move(optional_layers),
                                std::move(optional_extensions)))
#if !defined(NDEBUG)
    , debug_messenger_(create_debug_callback(instance_))
#endif
{
}

} // namespace gdemo
