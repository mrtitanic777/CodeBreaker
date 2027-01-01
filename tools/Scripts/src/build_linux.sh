#!/bin/bash
# tools/Scripts/src/build_linux.sh -- CodeBreaker on Linux: Unicorn 2.1.4 built once into work/linux-deps/prefix (the distribution's
# package is another version), then codebreaker, cb_tests and the decompiler engine's programs. See docs/guides/linux.md.
#
#   tools/Scripts/src/build_linux.sh [build folder]        (one under a folder named build; default build/linux; CB_BUILD_JOBS sets the jobs, default 8)
#
# Needs git, cmake 3.20 or newer, ninja, a C++20 compiler (GCC 13 is the one tested) and OpenSSL's development files; for the window, also
# pkg-config and the development files of X11, Cairo and Pango.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
build="${1:-$root/build/linux}"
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
dependency unicorn https://github.com/unicorn-engine/unicorn.git 2.1.4 libunicorn.so.2 \
    -DUNICORN_BUILD_TESTS=OFF -DUNICORN_INSTALL=ON

# What is built runs on other computers too (package_linux.sh): the C++ library is inside each program, a program finds its libraries in its
# own folder, and nothing needs a newer C library than 2.34 (linux/older_glibc.c)
mkdir -p "$build"
older="$build/older_glibc.o"
gcc -std=gnu11 -O2 -fPIC -fno-builtin -c "$root/tools/Scripts/src/linux/older_glibc.c" -o "$older"
alone="-static-libstdc++ -Wl,--gc-sections"   # (and leaves out what it never uses, as Windows' linker does)
apart="-ffunction-sections -fdata-sections"

cmake -S "$root" -B "$build" -G "Ninja Multi-Config" -DCB_MIGRATED=ON -DCB_LINUX_DEPS="$prefix/lib" -DCMAKE_CXX_STANDARD_LIBRARIES="$older" \
    -DCMAKE_C_FLAGS="$apart" -DCMAKE_CXX_FLAGS="$apart" \
    -DCMAKE_EXE_LINKER_FLAGS="$alone" -DCMAKE_SHARED_LINKER_FLAGS="$alone" -DCMAKE_MODULE_LINKER_FLAGS="$alone" \
    -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON -DCMAKE_INSTALL_RPATH="\$ORIGIN"
cmake --build "$build" --config Release -j "$jobs" --target codebreaker CodeBreaker.One.exe cb_tests decompiler pcodecheck
echo "built: $build/Migrated/bin/Release/codebreaker"
