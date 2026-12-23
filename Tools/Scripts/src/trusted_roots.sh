#!/bin/sh
# Writes the list of certificate authorities CodeBreaker's own TLS trusts (Kernel/Runtime/include/core/trusted_roots.inc) from a ca-bundle.crt: Mozilla's list as
# Git for Windows and curl ship it. Run it from the repository's root when a newer one is there:
#     sh Tools/Scripts/src/trusted_roots.sh "/c/Program Files/Git/mingw64/etc/ssl/certs/ca-bundle.crt"
set -e
bundle="$1"
[ -f "$bundle" ] || { echo "usage: trusted_roots.sh <ca-bundle.crt>" >&2; exit 2; }
out=Kernel/Runtime/include/core/trusted_roots.inc
{
    echo "// The authorities CodeBreaker's own TLS trusts (certificate.hpp): Mozilla's list for servers, from a ca-bundle.crt of $(date -r "$bundle" +%Y-%m-%d)."
    echo "// Mozilla Public License 2.0 (NOTICE). Written by Tools/Scripts/src/trusted_roots.sh: do not edit. One entry each, its certificate in base64."
    tr -d '\r' < "$bundle" | awk '
        /^# /  { name = substr($0, 3); next }
        /BEGIN CERTIFICATE/ { printf "// %s\n", name; inside = 1; next }
        /END CERTIFICATE/   { print "    ,"; inside = 0; next }
        inside { printf "    \"%s\"\n", $0 }'
} > "$out"
grep -c '^    ,' "$out"
