#!/bin/bash
# Run all tests or selected modules, e.g. ./scripts/run-tests.sh PinWindow Qml

set -e
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-4}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="$PROJECT_DIR/build"

cd "$PROJECT_DIR"

configure_build_dir() {
    local build_dir="$1"
    local build_name="$2"
    local build_type="$3"
    local cache_file="$build_dir/CMakeCache.txt"
    local buildsystem_file="$build_dir/Makefile"
    local cached_testing=""
    local cached_type=""
    local cached_generator=""
    local cached_sysroot=""
    local desired_generator=""
    local desired_sdk=""
    local needs_reset=0
    local -a cmake_args=(-S . -B "$build_name" -DCMAKE_BUILD_TYPE="$build_type" -DBUILD_TESTING=ON)

    if [[ "$OSTYPE" == darwin* ]]; then
        desired_generator="Ninja"
        desired_sdk="$(xcrun --sdk macosx --show-sdk-path)"
        buildsystem_file="$build_dir/build.ninja"
        cmake_args=(-G "$desired_generator" "${cmake_args[@]}" -DCMAKE_PREFIX_PATH="${QT_ROOT_DIR:-$(brew --prefix qt)}" -DCMAKE_OSX_SYSROOT="$desired_sdk")
    fi

    if [[ "$OSTYPE" == linux* ]]; then
        desired_generator="Ninja"
        buildsystem_file="$build_dir/build.ninja"
        cmake_args=(-G "$desired_generator" "${cmake_args[@]}")
        if [ -n "${QT_ROOT_DIR:-}" ]; then
            cmake_args+=("-DCMAKE_PREFIX_PATH=${QT_ROOT_DIR}")
        fi
    fi

    if [ ! -f "$cache_file" ]; then
        echo "Configuring project ($build_type)..."
        cmake "${cmake_args[@]}"
        return
    fi

    cached_testing="$(sed -n 's/^BUILD_TESTING:[^=]*=//p' "$cache_file" | head -n 1)"
    cached_type="$(sed -n 's/^CMAKE_BUILD_TYPE:STRING=//p' "$cache_file" | head -n 1)"
    cached_generator="$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$cache_file" | head -n 1)"
    cached_sysroot="$(sed -n 's/^CMAKE_OSX_SYSROOT:[^=]*=//p' "$cache_file" | head -n 1)"
    if { [ -n "$desired_generator" ] && [ "$cached_generator" != "$desired_generator" ]; } || \
       { [ -n "$desired_sdk" ] && [ "$cached_sysroot" != "$desired_sdk" ]; } || \
       [ ! -f "$buildsystem_file" ]; then
        needs_reset=1
    fi

    if [ "$needs_reset" -eq 1 ]; then
        echo "Resetting build directory for a fresh $build_type configure..."
        rm -rf "$build_dir"
        cmake "${cmake_args[@]}"
        return
    fi

    if [ "$cached_type" != "$build_type" ] || [ "$cached_testing" != ON ]; then
        echo "Reconfiguring project ($build_type)..."
        cmake "${cmake_args[@]}"
    fi
}

repair_ninja_metadata_if_needed() {
    local build_dir="$1"
    local buildsystem_file="$build_dir/build.ninja"
    local recompact_output=""

    if [ ! -f "$buildsystem_file" ] || [ ! -f "$build_dir/.ninja_deps" ] || [ ! -f "$build_dir/.ninja_log" ]; then
        return
    fi

    if ! recompact_output="$(ninja -C "$build_dir" -t recompact 2>&1)"; then
        printf '%s\n' "$recompact_output"
        return 1
    fi

    if [[ "$recompact_output" == *"premature end of file; recovering"* ]]; then
        echo "Detected corrupted Ninja metadata; resetting incremental build state..."
        rm -f "$build_dir/.ninja_deps" "$build_dir/.ninja_log"
    fi
}

# Cocoa focus, window stacking and ScreenCaptureKit need an awake display.
# The module runner below uses exec, so its PID stays the same until tests end.
if [[ "$OSTYPE" == darwin* && " $* " != *" --dry-run "* ]]; then
    /usr/bin/caffeinate -d -w "$$" &
fi

configure_build_dir "$BUILD_DIR" "$(basename "$BUILD_DIR")" "Debug"
repair_ninja_metadata_if_needed "$BUILD_DIR"

if (( $# )); then
    exec cmake "-DBUILD_DIR=$BUILD_DIR" -P "$SCRIPT_DIR/run-modules.cmake" -- "$@"
fi

# Build all targets (including tests)
echo "Building..."
cmake --build "$BUILD_DIR"


# Run tests
echo ""
echo "Running tests..."
cd "$BUILD_DIR"
# CTest 3.16 treats an empty suite as success.
if ! ctest -N | grep -Eq '^Total Tests: [1-9][0-9]*$'; then
    echo "No tests registered in $BUILD_DIR" >&2
    exit 1
fi
if [[ "$OSTYPE" == linux* ]] && [ -z "${DISPLAY:-}" ] && command -v xvfb-run >/dev/null 2>&1; then
    SNAPTRAY_TEST_X11_CLIPBOARD=1 XDG_SESSION_TYPE=x11 xvfb-run -a ctest --output-on-failure
else
    ctest --output-on-failure
fi
