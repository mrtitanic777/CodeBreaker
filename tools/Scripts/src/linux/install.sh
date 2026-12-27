#!/bin/sh
# install.sh -- puts CodeBreaker in your applications menu and the command `codebreaker` in ~/.local/bin. Nothing is copied: the program
# stays in this folder, and nothing outside your home folder changes. Run it again after moving the folder.
#
#   ./install.sh            add them
#   ./install.sh --remove   take them away again (this folder stays; delete it to remove CodeBreaker)
set -eu

here="$(cd "$(dirname "$0")" && pwd -P)"
share="${XDG_DATA_HOME:-$HOME/.local/share}"
menu="$share/applications/codebreaker.desktop"
icon="$share/icons/hicolor/scalable/apps/codebreaker.svg"
command="$HOME/.local/bin/codebreaker"

refresh() {
    if command -v update-desktop-database >/dev/null 2>&1; then update-desktop-database -q "$share/applications" || true; fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1; then gtk-update-icon-cache -q -t "$share/icons/hicolor" 2>/dev/null || true; fi
}

case "${1:-}" in
    "") ;;
    --remove)
        for file in "$menu" "$icon" "$command"; do
            if [ -f "$file" ] || [ -L "$file" ]; then unlink "$file"; fi
        done
        refresh
        echo "CodeBreaker is out of your menu. To remove it, delete $here"
        exit 0
        ;;
    *)
        echo "usage: ./install.sh [--remove]" >&2
        exit 2
        ;;
esac

if [ "$(uname -m)" != x86_64 ]; then
    echo "This CodeBreaker is for 64-bit Intel and AMD processors; this one is $(uname -m)." >&2
    exit 1
fi
chmod +x "$here/bin/"* 2>/dev/null || true   # (some unpackers forget which files are programs)
if ! "$here/bin/codebreaker" version >/dev/null; then
    echo "CodeBreaker does not start here. It needs glibc 2.34 or newer (Ubuntu 22.04, Debian 12, Fedora 36) and OpenSSL 3." >&2
    exit 1
fi
if [ -e "$command" ] && [ ! -L "$command" ]; then
    echo "$command is another program: move it away first." >&2
    exit 1
fi

mkdir -p "${menu%/*}" "${icon%/*}" "${command%/*}"
cp "$here/codebreaker.svg" "$icon"
# (in the Exec line a path is quoted, with \ before the characters that mean something there, and % doubled)
program="$(printf '%s' "$here/bin/codebreaker" | sed 's/[\\"`$]/\\\\&/g; s/%/%%/g')"
cat >"$menu" <<END
[Desktop Entry]
Type=Application
Name=CodeBreaker
GenericName=Decompiler
Comment=Turns software back into readable source code
Exec="$program" app %f
Icon=codebreaker
Terminal=false
Categories=Development;
Keywords=decompiler;disassembler;reverse engineering;source;
StartupWMClass=CodeBreaker
END
ln -sfn "$here/bin/codebreaker" "$command"
refresh

echo "CodeBreaker is in your applications menu."
case ":$PATH:" in
    *":$HOME/.local/bin:"*) echo "In a terminal: codebreaker --help" ;;
    *) echo "In a terminal: $command --help  (or just codebreaker, after you log in again)" ;;
esac
