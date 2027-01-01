#!/bin/bash
# try_package.sh FOLDER -- in a fresh Linux (a container of GitHub's build): installs the package in FOLDER as a person would, converts a
# program and draws the window; then the same with CodeBreaker as one file, if it is there. FOLDER is a checkout with
# CodeBreaker-*-linux-x64.zip in it, and CodeBreaker-linux-x64.
set -euo pipefail

folder="${1:?usage: try_package.sh FOLDER}"
fail() {
    echo "try_package: $*" >&2
    exit 1
}
if command -v apt-get >/dev/null; then
    apt-get update -q >/dev/null
    DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends unzip openssl ca-certificates libpangocairo-1.0-0 fonts-dejavu-core desktop-file-utils >/dev/null
elif command -v dnf >/dev/null; then
    dnf install -y -q unzip openssl-libs ca-certificates pango dejavu-sans-fonts desktop-file-utils >/dev/null
elif command -v pacman >/dev/null; then
    pacman -Syu --noconfirm --quiet unzip openssl ca-certificates pango ttf-dejavu desktop-file-utils >/dev/null
fi
grep PRETTY_NAME /etc/os-release

home="$(mktemp -d)"
export HOME="$home" PATH="$home/.local/bin:$PATH"
unzip -q "$folder"/CodeBreaker-*-linux-x64.zip -d "$home"
cd "$home"/CodeBreaker-*-linux-x64
./install.sh
desktop-file-validate "$home/.local/share/applications/codebreaker.desktop"

cd "$home"
codebreaker version
# (GitHub's 403 or 429, too many questions from this address, is an answer too: it came over HTTPS)
codebreaker update --check >"$home/update.log" 2>&1 || grep -qE 'HTTP status (403|429)' "$home/update.log" || {
    cat "$home/update.log"
    fail "it cannot ask GitHub for a newer version (HTTPS, over the system's OpenSSL)"
}
cat "$home/update.log"
try() {   # PROGRAM FOLDER: converts a program and draws the window, in FOLDER
    mkdir -p "$2"
    cp "$folder/drivers/Formats/tests/testdata/language/mingw_cpp.exe" "$2/"   # (a conversion keeps its cache beside the program)
    "$1" convert "$2/mingw_cpp.exe" --out "$2/converted" >"$2/convert.log" 2>&1 || {
        cat "$2/convert.log"
        fail "the conversion failed"
    }
    find "$2/converted" -type f -size +0 | grep -E '\.(c|cpp)$' || fail "the conversion wrote no source"
    "$1" app --screenshot "$2/window.png"
    [ "$(stat -c %s "$2/window.png")" -gt 10000 ] || fail "the window was not drawn"
}
try codebreaker "$home/package"
"$home"/CodeBreaker-*-linux-x64/install.sh --remove
[ ! -e "$home/.local/bin/codebreaker" ] || fail "install.sh --remove left the command"
echo "the package works here"

[ -e "$folder/CodeBreaker-linux-x64" ] || exit 0
mkdir "$home/one"
install -m 755 "$folder/CodeBreaker-linux-x64" "$home/one/CodeBreaker"   # (a download may not be marked as a program)
"$home/one/CodeBreaker" version
"$home/one/CodeBreaker" version --licenses | grep -F "CodeBreaker Authors" >/dev/null || fail "the one file does not show its licenses"
try "$home/one/CodeBreaker" "$home/trial"
[ "$(ls -A "$home/one")" = CodeBreaker ] || fail "the one file left something beside it: $(ls -A "$home/one")"
echo "the one file works here"
