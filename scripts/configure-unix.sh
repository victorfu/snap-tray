# Shared by the macOS and Linux build and test scripts.
configure_build_dir() {
    local build_dir="$1"
    local build_name="$2"
    local build_type="$3"
    local cache_file="$build_dir/CMakeCache.txt"
    local buildsystem_file="$build_dir/Makefile"
    local require_tests="${4:-OFF}"
    local cached_testing=""
    local cached_ninja=""
    local ninja_path
    ninja_path="$(cmake "-Dbuild_dir=$build_dir" -Dprint_ninja_path=ON -P "$SCRIPT_DIR/select-ninja.cmake")" || return 1
    if [ -z "$ninja_path" ]; then
        echo "Ninja selection returned an empty path for $build_dir" >&2
        return 1
    fi
    local cached_type=""
    local cached_generator=""
    local cached_sysroot=""
    local desired_generator=""
    local desired_sdk=""
    local needs_reset=0
    local -a cmake_args=(-S . -B "$build_name" -DCMAKE_BUILD_TYPE="$build_type" "-DCMAKE_MAKE_PROGRAM:FILEPATH=$ninja_path")
    if [ "$require_tests" = ON ]; then
        cmake_args+=(-DBUILD_TESTING=ON)
    fi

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

    cached_ninja="$(sed -n 's/^CMAKE_MAKE_PROGRAM:[^=]*=//p' "$cache_file" | head -n 1)"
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

    if [ "$cached_type" != "$build_type" ] || [ "$cached_ninja" != "$ninja_path" ] ||
       { [ "$require_tests" = ON ] && [ "$cached_testing" != ON ]; }; then
        if [ "$cached_type" != "$build_type" ]; then
            echo "Changing build type from $cached_type to $build_type..."
        fi
        if [ "$require_tests" = ON ] && [ "$cached_testing" != ON ]; then
            echo "Enabling BUILD_TESTING for tests and developer tools..."
        fi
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

    local ninja_path
    ninja_path="$(sed -n 's/^CMAKE_MAKE_PROGRAM:[^=]*=//p' "$build_dir/CMakeCache.txt" | head -n 1)"
    if [ -z "$ninja_path" ]; then
        echo "Cannot repair Ninja metadata without CMAKE_MAKE_PROGRAM in $build_dir/CMakeCache.txt" >&2
        return 1
    fi
    if ! recompact_output="$("$ninja_path" -C "$build_dir" -t recompact 2>&1)"; then
        printf '%s\n' "$recompact_output"
        return 1
    fi

    if [[ "$recompact_output" == *"premature end of file; recovering"* ]]; then
        echo "Detected corrupted Ninja metadata; resetting incremental build state..."
        rm -f "$build_dir/.ninja_deps" "$build_dir/.ninja_log"
    fi
}
