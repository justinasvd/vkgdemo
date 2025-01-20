// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:api_c_str;

import std;

namespace gdemo
{

/// @brief A `const char*` parameter that doesn't accept temporary strings.
/// @details This prevents most dangling pointers, but not all of them.
export struct api_c_str {
    explicit(false) api_c_str(const char* s) noexcept
        : str_(s)
    {
    }
    explicit(false) api_c_str(const std::string& s) noexcept
        : str_(s.c_str())
    {
    }

    explicit(false) api_c_str(std::string&& s) noexcept = delete;

    const char* c_str() const noexcept { return str_; }

    explicit operator bool() const noexcept { return str_ != nullptr; }

private:
    const char* str_;
};

} // namespace gdemo
