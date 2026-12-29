#!/bin/bash
# Build debug version of SnapTray (without running)

set -e
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-8}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="$PROJECT_DIR/build"

cd "$PROJECT_DIR"

source "$SCRIPT_DIR/configure-unix.sh"

target=SnapTray
require_tests=OFF
if [[ "$#" == 1 && "$1" == --all ]]; then
    target=all
    require_tests=ON
elif [[ "$#" != 0 ]]; then
    echo "Usage: build.sh [--all]" >&2
    exit 2
fi

configure_build_dir "$BUILD_DIR" "$(basename "$BUILD_DIR")" "Debug" "$require_tests"
repair_ninja_metadata_if_needed "$BUILD_DIR"

echo "Building target: $target"
cmake --build "$BUILD_DIR" --target "$target"

echo ""
if [[ "$OSTYPE" == darwin* ]]; then
    echo "Build complete: $BUILD_DIR/bin/SnapTray-Debug.app"
else
    echo "Build complete: $BUILD_DIR/bin/SnapTray"
fi
