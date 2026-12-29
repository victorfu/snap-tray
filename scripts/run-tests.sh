#!/bin/bash
# Run all tests or selected modules, e.g. ./scripts/run-tests.sh PinWindow Qml

set -e
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-8}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="$PROJECT_DIR/build"

cd "$PROJECT_DIR"

source "$SCRIPT_DIR/configure-unix.sh"

# Cocoa focus, window stacking and ScreenCaptureKit need an awake display.
# The module runner below uses exec, so its PID stays the same until tests end.
if [[ "$OSTYPE" == darwin* && " $* " != *" --dry-run "* ]]; then
    /usr/bin/caffeinate -d -w "$$" &
fi

configure_build_dir "$BUILD_DIR" "$(basename "$BUILD_DIR")" "Debug" ON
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
