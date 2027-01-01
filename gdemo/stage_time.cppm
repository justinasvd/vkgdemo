// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

export module gdemo:stage_time;

import std;

namespace gdemo
{

/// @brief How long the GPU was busy with a part of a frame.
export struct stage_time {
    std::string_view stage; // Refers to the name in the render graph
    std::chrono::duration<double> time;
};

} // namespace gdemo
