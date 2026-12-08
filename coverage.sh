#!/usr/bin/env bash

#
#  SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
#
#  Source: https://github.com/SuperTinyKernel-RTOS
#
#  Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
#  License: MIT License, see LICENSE for a full text.
#

# Example (assuming source directory stk is in home directory):
# ~/stk/coverage.sh -s ~/stk -b ~/stk-build -o ~/stk-coverage -f ~/stk-build/coverage.info
#
# Besides the main test executable (default configuration of the memory pools) the build contains extra ones with
# the memory tests only, built with non-default BlockMemoryPool/BytePool configurations (TEST_GENERIC_MEMORY_VARIANTS,
# see test/generic/CMakeLists.txt). All are run and their results are captured into a single coverage.info and
# a single HTML report, so code that exists only in one configuration (e.g. the BlockMemoryPool bitmap, BytePool
# guard) is reported together with the common code.

SRC_DIR=""
BUILD_DIR=""
OUTPUT_DIR=""
COVERAGE_FILE=""
SHOW_IN_WEBBROWSER=false

ShowHelp()
{
   echo "Generate STK Coverage HTML report with gcov/lcov."
   echo
   echo "Syntax: coverage [-h|s|b|o|f|w]"
   echo "options:"
   echo "h       Show help."
   echo "s DIR   Source directory."
   echo "b DIR   Build directory."
   echo "o DIR   Output directory (location of HTML report)."
   echo "f PATH  Fullpath to the coverage info file including the filename."
   echo "w       Open generated HTML report in the FireFox web browser."
   echo
}

CheckArgs()
{
    if [ -z "$SRC_DIR" ] ; then
        echo "Failed: no source directory provided!" && exit 1
    fi
    if [ -z "$BUILD_DIR" ] ; then
        echo "Failed: no build directory provided!" && exit 1
    fi
    if [ -z "$OUTPUT_DIR" ] ; then
        echo "Failed: no output directory provided!" && exit 1
    fi
    if [ -z "$COVERAGE_FILE" ] ; then
        echo "Failed: no coverage.info file and path provided!" && exit 1
    fi
}

while getopts ":hs:b:o:f:w" option; do
    case $option in
        h) ShowHelp && exit;;
        s) SRC_DIR=$OPTARG;;
        b) BUILD_DIR=$OPTARG;;
        o) OUTPUT_DIR=$OPTARG;;
        f) COVERAGE_FILE=$OPTARG;;
        w) SHOW_IN_WEBBROWSER=true;;
        \?) echo "Failed: invalid option! Option: $option" && exit 1;;
    esac
done

CheckArgs

COVERAGE_FILE_DRAFT="$COVERAGE_FILE.draft"

# lcov 2.x treats some gcc/gcov quirks (e.g. mismatched function end lines) as errors, lcov 1.x does not know
# the error categories, so the relaxation is applied for lcov 2.x and newer only
LCOV_OPTS=()
LCOV_MAJOR=$(lcov --version 2>/dev/null | sed -n 's/.*version \([0-9][0-9]*\).*/\1/p')
if [ -n "$LCOV_MAJOR" ] && [ "$LCOV_MAJOR" -ge 2 ] ; then
    LCOV_OPTS=(--ignore-errors mismatch,unused)
fi

# Configure
cmake -S "$SRC_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DBUILD_LIB=ON -DBUILD_TESTS=ON -DTEST_GENERIC=ON -DTEST_GENERIC_MEMORY_VARIANTS=ON -DTEST_GENERIC_AMP=ON -DENABLE_TLS=ON -DENABLE_COVERAGE=ON || exit 1

# Build
cmake --build "$BUILD_DIR" --config Release --parallel 4 || exit 1

# Cleanup
lcov --directory "$BUILD_DIR" --zerocounters

# Run tests (all executables, all memory pool configurations)
ctest --test-dir "$BUILD_DIR" -C Release --output-on-failure || exit 1

# Accumulate results
cmake --build "$BUILD_DIR" --target ExperimentalCoverage

# Capture results (counters of the code shared by the executables are summed up)
lcov --capture --follow --directory "$BUILD_DIR" --output-file "$COVERAGE_FILE_DRAFT" "${LCOV_OPTS[@]}" || exit 1

# Cleanup (we need only STK)
lcov --remove "$COVERAGE_FILE_DRAFT" "*/deps/*" "*/test/*" "/usr/*" --output-file "$COVERAGE_FILE" "${LCOV_OPTS[@]}" || exit 1

# Produce HTML
genhtml "$COVERAGE_FILE" --output-directory "$OUTPUT_DIR" || exit 1

# Open in browser
if $SHOW_IN_WEBBROWSER ; then
    xdg-open "$OUTPUT_DIR/index.html"
fi
