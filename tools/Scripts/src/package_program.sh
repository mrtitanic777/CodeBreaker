#!/bin/bash
# package_program.sh VERSION [build folder] -- CodeBreaker as one file for Linux, as people download it: build/release/CodeBreaker-linux-x64.
#
# Everything is in it: the files it reads (package/files.txt), the licenses (package/licenses.txt) and an example of settings.json, all from
# HEAD. The name stays the same from release to release: an older CodeBreaker finds the new one by it (app/update.cpp). Build first
# (build_linux.sh) and commit. package_program.cmd makes the Windows programs.
set -euo pipefail

if [ $# -lt 1 ]; then
    echo "usage: package_program.sh VERSION [build folder]" >&2
    exit 2
fi
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../.." && pwd)"
build="${2:-$root/build/linux}/Migrated"
tool="$build/bin/Release/codebreaker"
program="$build/one/Release/CodeBreaker"
out="$root/build/release/CodeBreaker-linux-x64"
fail() {
    echo "package_program: $*" >&2
    exit 1
}
[ -x "$tool" ] && [ -x "$program" ] || fail "the program is not built: run build_linux.sh"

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
take loose "$stage/files"
[ ! -e "$stage/files/CMakeLists.txt" ] || fail "the package holds the source"
"$tool" update --write-licenses "$stage/licenses" "$stage/files/LICENSES.txt"
[ -z "$(find "$stage" -name '*.key')" ] || fail "a .key file must not be in it"

mkdir -p "$root/build/release"
install -m 755 "$program" "$out"
strip --strip-unneeded "$out"
# what it asks of the computer: libraries every desktop has, and no C library newer than the guide says
needs="$(objdump -p "$out")"
newest="$(grep -oE 'GLIBC_[0-9.]+' <<<"$needs" | sort -uV | tail -1)"
[ "$(printf '%s\n' "$newest" GLIBC_2.34 | sort -V | tail -1)" = GLIBC_2.34 ] || fail "it needs $newest: see linux/older_glibc.c"
while read -r library; do
    case "$library" in
        libc.so.6 | libm.so.6 | libpthread.so.0 | libdl.so.2 | librt.so.1 | libgcc_s.so.1 | ld-linux-x86-64.so.2) ;;
        *) fail "it needs $library, which not every computer has" ;;
    esac
done < <(awk '$1 == "NEEDED" {print $2}' <<<"$needs")
"$tool" update --write-data "$stage/files" "$out"   # (last: strip would take it out)
chmod 755 "$out"   # (it was written anew, as a file like any other)

"$out" version | grep -F "$1" >/dev/null || fail "it is not version $1"
"$out" version --licenses | grep -F "Apache License" >/dev/null || fail "it does not show the licenses"
echo "packaged $out"
sha256sum "$out"
