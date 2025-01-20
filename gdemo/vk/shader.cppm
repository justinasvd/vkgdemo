// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:shader;

import :device;

namespace gdemo
{

// A SPIR-V module and its entry point.
export class [[nodiscard("shader owns a GPU resource and must not be discarded")]] shader
{
    std::string entry_point_;
    vk::ShaderStageFlagBits type_;
    vk::raii::ShaderModule shader_module_;

public:
    /// @param name Shown by debuggers
    /// @param code SPIR-V, aligned to 4 bytes
    shader(const device& dev, vk::ShaderStageFlagBits type, api_c_str name,
           std::span<const std::byte> code, std::string_view entry_point = "main");

    [[nodiscard]] const std::string& entry_point() const noexcept { return entry_point_; }
    [[nodiscard]] vk::ShaderStageFlagBits type() const noexcept { return type_; }
    [[nodiscard]] const vk::ShaderModule& handle() const noexcept { return *shader_module_; }
};

inline vk::ShaderModuleCreateInfo shader_module_info(std::span<const std::byte> code)
{
    if ((std::bit_cast<std::uintptr_t>(code.data()) % alignof(std::uint32_t)) != 0) {
        throw std::runtime_error{"SPIR-V code is not properly aligned"};
    }
    return vk::ShaderModuleCreateInfo{
        vk::ShaderModuleCreateFlags{},
        code.size(),
        std::bit_cast<const std::uint32_t*>(code.data()),
    };
}

shader::shader(const device& dev, vk::ShaderStageFlagBits type, api_c_str name,
               std::span<const std::byte> code, std::string_view entry_point)
    : entry_point_(entry_point)
    , type_(type)
    , shader_module_(dev.named(dev.handle().createShaderModule(shader_module_info(code)), name))
{
}

} // namespace gdemo
