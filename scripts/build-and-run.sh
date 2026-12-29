#!/bin/bash
# Build debug version and run SnapTray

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

# Run (Debug builds use SnapTray-Debug.app)
echo ""
echo "Launching SnapTray in foreground..."
if [[ "$OSTYPE" == darwin* ]]; then
    "$BUILD_DIR/bin/SnapTray-Debug.app/Contents/MacOS/SnapTray-Debug"
else
    "$BUILD_DIR/bin/SnapTray"
fi
