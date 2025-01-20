// SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
// SPDX-License-Identifier: BSL-1.0

module;

#define VMA_IMPLEMENTATION

#if !defined(NDEBUG)
// Put guard bytes around allocations
#define VMA_DEBUG_MARGIN 16

// Check that nobody has overwritten them
#define VMA_DEBUG_DETECT_CORRUPTION 1
#endif // !defined(NDEBUG)

#if defined(__clang__)
#pragma clang diagnostic ignored "-Wnullability-completeness"
#endif

#include <vk_mem_alloc.h>

module gdemo:vk_mem_alloc; // no export
