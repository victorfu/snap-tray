#!/bin/bash
# Build debug version of SnapTray (without running)

set -e
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-8}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="$PROJECT_DIR/build"

cd "$PROJECT_DIR"

source "$SCRIPT_DIR/configure-unix.sh"

configure_build_dir "$BUILD_DIR" "$(basename "$BUILD_DIR")" "Debug"
repair_ninja_metadata_if_needed "$BUILD_DIR"

# Build only the app target
echo "Building SnapTray target..."
cmake --build "$BUILD_DIR" --target SnapTray

echo ""
if [[ "$OSTYPE" == darwin* ]]; then
    echo "Build complete: $BUILD_DIR/bin/SnapTray-Debug.app"
else
    echo "Build complete: $BUILD_DIR/bin/SnapTray"
fi
