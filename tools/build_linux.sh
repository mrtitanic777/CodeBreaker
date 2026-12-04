#!/bin/bash
# tools/build_linux.sh -- CodeBreaker on Linux: Capstone 5.0.7 and Unicorn 2.1.4 built once into work/linux-deps/prefix (the
# distribution packages are other versions), then codebreaker, cb_tests and the decompiler engine's programs. See docs/guides/linux.md.
#
#   tools/build_linux.sh [build folder]        (default work/linux-build; CB_BUILD_JOBS sets the jobs, default 8)
#
# Needs git, cmake 3.20 or newer, ninja, a C++20 compiler (GCC 13 is the one tested) and OpenSSL's development files.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="${1:-$root/work/linux-build}"
jobs="${CB_BUILD_JOBS:-8}"
deps="$root/work/linux-deps"
prefix="$deps/prefix"

# one library: cloned at its tag, built shared, installed to the prefix (skipped when the prefix has it)
dependency() {
    local name="$1" url="$2" tag="$3" library="$4"
    shift 4
    if [ -e "$prefix/lib/$library" ]; then
        return
    fi
    echo "building $name $tag"
    rm -rf "$deps/$name-src" "$deps/$name-build"
    git clone -q --depth 1 --branch "$tag" "$url" "$deps/$name-src"
    cmake -S "$deps/$name-src" -B "$deps/$name-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON \
        -DCMAKE_INSTALL_PREFIX="$prefix" "$@"
    cmake --build "$deps/$name-build" -j "$jobs"
    cmake --install "$deps/$name-build"
    rm -rf "$deps/$name-src" "$deps/$name-build"   # (the prefix is what is kept)
}

mkdir -p "$deps"
dependency capstone https://github.com/capstone-engine/capstone.git 5.0.7 libcapstone.so.5 \
    -DCAPSTONE_BUILD_TESTS=OFF -DCAPSTONE_BUILD_CSTOOL=OFF
dependency unicorn https://github.com/unicorn-engine/unicorn.git 2.1.4 libunicorn.so.2 \
    -DUNICORN_BUILD_TESTS=OFF -DUNICORN_INSTALL=ON

cmake -S "$root/src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCB_LINUX_DEPS="$prefix/lib"
cmake --build "$build" -j "$jobs" --target codebreaker cb_tests decompiler pcodecheck
echo "built: $build/codebreaker"
