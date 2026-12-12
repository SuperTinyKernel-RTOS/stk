# 
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
# 
#  Source: https://github.com/SuperTinyKernel-RTOS
# 
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
# 

set(TARGET_NAME test-generic)
project(${TARGET_NAME})
message(STATUS "- " ${TARGET_NAME})

# CppUTest for generic test library and coverage only
add_subdirectory(
    ${CMAKE_CURRENT_SOURCE_DIR}/../../deps/cpputest
    ${CMAKE_CURRENT_BINARY_DIR}/deps/cpputest
)

# Definitions
# Note: Exclude memory leak detection as we do not allocated memory dynamically in STK.
add_definitions(
    -D_STK_ASSERT_REDIRECT 
    -DCPPUTEST_MEM_LEAK_DETECTION_DISABLED 
    -DCPPUTEST_STD_CPP_LIB_DISABLED
    -D_STK_UNDER_TEST
    -DSTK_TICKLESS_IDLE=1
    -DSTK_TLS=1)

# Proect root dir
set(ROOT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)

# Includes
include_directories( 
    ${ROOT_DIR}/stk/include
    ${ROOT_DIR}/deps/cpputest/include
    ${ROOT_DIR}/test
    ${ROOT_DIR}/test/generic
)

# Sources
file(GLOB TEST_SRC_MAIN ${ROOT_DIR}/test/*.cpp)
file(GLOB TEST_SRC ${ROOT_DIR}/test/generic/*.cpp)
set(TEST_SRC ${TEST_SRC_MAIN} ${TEST_SRC_MAIN} ${TEST_SRC} ${TEST_SRC_STK})

# Deps
list(APPEND TARGET_DEPS cpputest)
list(APPEND TARGET_LIBS cpputest)

# Finalize
include(${ROOT_DIR}/build/cmake/MakeExecutable.cmake)

# Extra executables: memory tests only, built with non-default BlockMemoryPool/BytePool configurations.
# Only stktest_memory.cpp depends on these macros, so the rest of the suite is not rebuilt for them. In a coverage
# build the results of all executables are accumulated by lcov into a single report. Lines that exist only in a
# non-default configuration are not compiled (and therefore not reported) by the main executable at all.
option(TEST_GENERIC_MEMORY_VARIANTS "build test: Generic memory tests in additional pool configurations" OFF)

function(add_memory_test_variant SUFFIX)
    set(_name ${TARGET_NAME}-memory-${SUFFIX})
    add_executable(${_name} ${ROOT_DIR}/test/stktest.cpp ${ROOT_DIR}/test/generic/stktest_memory.cpp)
    target_compile_definitions(${_name} PRIVATE ${ARGN})
    add_dependencies(${_name} ${TARGET_DEPS})
    target_link_libraries(${_name} ${TARGET_LIBS})
    add_test(NAME ${_name} COMMAND ${_name})

    # note: only the compiler options function (it also adds --coverage to the link line), the linker one is bound to TARGET_BINARY
    if (ENABLE_COVERAGE AND GCC AND NOT CMAKE_CROSSCOMPILING)
        target_add_coverage_compiler_options(${_name})
    endif()
endfunction()

if (TEST_GENERIC_MEMORY_VARIANTS AND BUILD_TESTS)
    # BlockMemoryPool allocated bitmap: O(1) double-free detection (excludes the O(n) free-list walk of POOL_CHECKS from the build)
    add_memory_test_variant(bitmap STK_MEMORY_BLOCKPOOL_BITMAP=1)

    # Everything else that is off by default: diagnostics (O(n) double-free walk, block-start validation, fill patterns),
    # BytePool overrun guard word, BytePool next-fit search and debug names of the pools
    add_memory_test_variant(full
        STK_MEMORY_POOL_CHECKS=1
        STK_MEMORY_BYTEPOOL_GUARD=1
        STK_MEMORY_BYTEPOOL_NEXT_FIT=1
        STK_SYNC_DEBUG_NAMES=1)
endif()

# Extra executable: the whole generic suite built for AMP (STK_ARCH_CPU_COUNT > 1). The number of cores is a compile-time
# switch (Kernel::IsAmpMode()), therefore the AMP-only code (e.g. binding of a task to its hosting kernel, waking a task by the
# kernel which owns it) is not compiled in the main executable, and the single-core code (e.g. waking by this kernel) is not
# compiled in this one. In a coverage build the results of both are accumulated by lcov into a single report.
option(TEST_GENERIC_AMP "build test: Generic tests with multiple kernel instances (AMP, STK_ARCH_CPU_COUNT=2)" OFF)

if (TEST_GENERIC_AMP AND BUILD_TESTS)
    set(_amp_name ${TARGET_NAME}-amp)
    set(_amp_src ${TEST_SRC})
    list(REMOVE_DUPLICATES _amp_src)

    add_executable(${_amp_name} ${_amp_src})
    target_compile_definitions(${_amp_name} PRIVATE STK_ARCH_CPU_COUNT=2)
    add_dependencies(${_amp_name} ${TARGET_DEPS})
    target_link_libraries(${_amp_name} ${TARGET_LIBS})
    add_test(NAME ${_amp_name} COMMAND ${_amp_name})

    # note: only the compiler options function (it also adds --coverage to the link line), the linker one is bound to TARGET_BINARY
    if (ENABLE_COVERAGE AND GCC AND NOT CMAKE_CROSSCOMPILING)
        target_add_coverage_compiler_options(${_amp_name})
    endif()
endif()
