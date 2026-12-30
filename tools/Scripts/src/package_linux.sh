#!/bin/bash
# package_linux.sh VERSION [build folder] -- the Linux download, build/release/CodeBreaker-VERSION-linux-x64.zip, no source code:
#
#     install.sh   puts CodeBreaker in the applications menu
#     bin/         codebreaker, the libraries it loads and the programs it starts; the files they read (package/files.txt, as in Windows' package)
#                  are built into its Core.so
#
# Build first (build_linux.sh) and commit: the package is made from HEAD and the built program. It deletes nothing: when there is a
# package of that version already, it stops. GitHub's Linux build makes one of every push (.github/workflows/build.yml).
set -euo pipefail

if [ $# -lt 1 ]; then
    echo "usage: package_linux.sh VERSION [build folder]" >&2
    exit 2
fi
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../.." && pwd)"
built="${2:-$root/build/linux}/Migrated/bin/Release"
name="CodeBreaker-$1-linux-x64"
release="$root/build/release"
out="$release/$name"
fail() {
    echo "package_linux: $*" >&2
    exit 1
}
[ -x "$built/codebreaker" ] || fail "the program is not built: run build_linux.sh"
[ ! -e "$out" ] && [ ! -e "$out.zip" ] || fail "$out or its .zip is there already: delete it first"

mkdir -p "$release"
take() {   # LIST FOLDER: the files package/LIST.txt names, as the commit has them
    local -a files
    mapfile -t files < <(tr -d '\r' <"$here/package/$1.txt")
    mkdir -p "$2"
    git -C "$root" archive --format=tar HEAD -- "${files[@]}" | tar -x -C "$2"
}
stage="$(mktemp -d)"
trap 'rm -rf "${stage:?}"' EXIT
take files "$stage/files"
take licenses "$stage/licenses"
take loose "$out"
[ ! -e "$stage/files/CMakeLists.txt" ] || fail "the package holds the source"
[ -z "$(find "$stage" -name '*.key')" ] || fail "a .key file must not be in the package"
"$built/codebreaker" update --write-licenses "$stage/licenses" "$out/LICENSES.txt"
cp "$here/package/README.txt" "$out/"

mkdir "$out/bin"
programs=(codebreaker Judge Worker cb_lane_worker.exe cb_observe_worker.exe decompiler pcodecheck libunicorn.so CodeBreaker.so Core.so Platform.so
    Formats.Archives.so Formats.Consoles.so Formats.Media.so Formats.Windows.so Formats.Xbox.so DotNet.so)
for file in "${programs[@]}"; do
    install -m 755 "$built/$file" "$out/bin/$file"
    strip --strip-unneeded "$out/bin/$file"
    # what it asks of the computer: libraries every desktop has, no C library newer than the guide says, and its own files beside it
    needs="$(objdump -p "$out/bin/$file")"
    newest="$(grep -oE 'GLIBC_[0-9.]+' <<<"$needs" | sort -uV | tail -1)"
    [ "$(printf '%s\n' "$newest" GLIBC_2.34 | sort -V | tail -1)" = GLIBC_2.34 ] || fail "$file needs $newest: see linux/older_glibc.c"
    while read -r library; do
        case "$library" in
            libc.so.6 | libm.so.6 | libpthread.so.0 | libdl.so.2 | librt.so.1 | libgcc_s.so.1 | ld-linux-x86-64.so.2) ;;
            *) [[ " ${programs[*]} " == *" $library "* ]] || fail "$file needs $library, which is not in the package" ;;
        esac
    done < <(awk '$1 == "NEEDED" {print $2}' <<<"$needs")
    if path="$(grep -E '^ +(RUNPATH|RPATH)' <<<"$needs")" && [[ "$path" != *' $ORIGIN' ]]; then fail "$file looks for its libraries in ${path##* }"; fi
done
"$built/codebreaker" update --write-data "$stage/files" "$out/bin/Core.so"   # (last: strip would take it out)
cp "$root"/thirdparty/Bundled/bin/*.txt "$out/bin/"   # (the libraries' licences)
cp "$root/NOTICE" "$out/bin/NOTICE.txt"
install -m 755 "$here/linux/install.sh" "$out/install.sh"
install -m 644 "$here/linux/codebreaker.svg" "$out/codebreaker.svg"

# no private key may be in the package, and the keys folder holds only its README
[ "$(ls -A "$out/keys")" = README.txt ] || fail "the keys folder holds more than its README"
[ -z "$(find "$out" -name '*.key')" ] || fail "a .key file must not be in the package"

# what an update needs to know of this version: its files and their SHA-256
"$built/codebreaker" update --write-list "$out"
# the packaged program starts and finds its own files; the work and build folders that makes are no part of the package
"$out/bin/codebreaker" version | grep -F "$1" >/dev/null || fail "the packaged program is not version $1"
"$out/bin/codebreaker" help >/dev/null || fail "the packaged program does not start"
(cd "$release" && zip -q -r -X "$name.zip" "$name" -x "$name/work/*" "$name/build/*")
echo "packaged $release/$name.zip"
(cd "$release" && sha256sum "$name.zip")
