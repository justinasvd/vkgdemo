# SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
# SPDX-FileCopyrightText: LLVM Project contributors
# SPDX-License-Identifier: BSL-1.0 AND Apache-2.0 WITH LLVM-exception
#
# The handling of NDEBUG is a modified excerpt of HandleLLVMOptions.cmake from LLVM.

# ThreadSanitizer
set(CMAKE_C_FLAGS_TSAN
    "-fsanitize=thread -g -O1"
    CACHE STRING "Flags used by the C compiler during ThreadSanitizer builds."
    FORCE)
set(CMAKE_CXX_FLAGS_TSAN
    "-fsanitize=thread -g -O1"
    CACHE STRING "Flags used by the C++ compiler during ThreadSanitizer builds."
    FORCE)

# AddressSanitizer
set(CMAKE_C_FLAGS_ASAN
    "-fsanitize=address -fno-optimize-sibling-calls -fsanitize-address-use-after-scope -fno-omit-frame-pointer -g -O1 -DLSAN_PRESENT"
    CACHE STRING "Flags used by the C compiler during AddressSanitizer builds."
    FORCE)
set(CMAKE_CXX_FLAGS_ASAN
    "-fsanitize=address -fno-optimize-sibling-calls -fsanitize-address-use-after-scope -fno-omit-frame-pointer -g -O1 -DLSAN_PRESENT"
    CACHE STRING "Flags used by the C++ compiler during AddressSanitizer builds."
    FORCE)

# LeakSanitizer
set(CMAKE_C_FLAGS_LSAN
    "-fsanitize=leak -fno-omit-frame-pointer -g -O1 -DLSAN_PRESENT"
    CACHE STRING "Flags used by the C compiler during LeakSanitizer builds."
    FORCE)
set(CMAKE_CXX_FLAGS_LSAN
    "-fsanitize=leak -fno-omit-frame-pointer -g -O1 -DLSAN_PRESENT"
    CACHE STRING "Flags used by the C++ compiler during LeakSanitizer builds."
    FORCE)

# On non-Debug builds cmake automatically defines NDEBUG, so we explicitly
# undefine it for RelWithDebInfo builds:
string(TOUPPER "${CMAKE_BUILD_TYPE}" uppercase_CMAKE_BUILD_TYPE)
if(uppercase_CMAKE_BUILD_TYPE STREQUAL "RELWITHDEBINFO")
  if(NOT MSVC)
    add_definitions(-D_DEBUG)
  endif()

  # NOTE: use `add_compile_options` rather than `add_definitions` since
  # `add_definitions` does not support generator expressions.
  add_compile_options($<$<OR:$<COMPILE_LANGUAGE:C>,$<COMPILE_LANGUAGE:CXX>>:-UNDEBUG>)

  # Also remove /D NDEBUG to avoid MSVC warnings about conflicting defines.
  foreach (flags_var_to_scrub
        CMAKE_CXX_FLAGS_RELWITHDEBINFO
        CMAKE_C_FLAGS_RELWITHDEBINFO)
    string (REGEX REPLACE "(^| )[/-]D *NDEBUG($| )" " "
            "${flags_var_to_scrub}" "${${flags_var_to_scrub}}")
  endforeach()
endif()
