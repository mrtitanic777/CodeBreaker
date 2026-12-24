#!/bin/sh
# tools/Scripts/src/prepush.sh -- the check git runs before a push (tools/Scripts/src/hooks/pre-push; install once with
# `git config core.hooksPath tools/Scripts/src/hooks`). It refuses a push whose commits would not build anywhere but here:
#
#   1. every `#include "..."` in a changed C or C++ file names a file the pushed commit holds. A header that exists here but
#      was never added (845f4100d: core/bytes_read.hpp) builds on this machine and stops every CI job.
#   2. no changed source holds a carriage return that does not end a line. MSVC reads it as a line break, clang and GCC do not
#      (b2b7155b0: `\return` in a comment became `eturn` as code).
#   3. the changed .cpp files compile, as far as this checkout can say: each one whose working copy is what is pushed is built
#      to its object, with at most 8 jobs, in the shared build/msvc folder, building again when another session's build holds a
#      file there (up to 20 tries, then the step is skipped). An object already current costs nothing, so a
#      push right after a build reuses that build. A failure counts only when an error names a file the push changes: another
#      session's unfinished edit in the shared tree is not this push's fault, and is reported as a warning.
#
# Reads git's pre-push lines on stdin: <local ref> <local sha> <remote ref> <remote sha>. Exit 0 lets the push go.
# CB_PREPUSH_NO_BUILD=1 skips step 3 (steps 1 and 2 take a second).

root=$(git rev-parse --show-toplevel) || exit 1
cd "$root" || exit 1
zero=0000000000000000000000000000000000000000
fail=0
note() { printf 'pre-push: %s\n' "$*" >&2; }

changed=""
while read -r lref lsha rref rsha; do
    [ "$lsha" = "$zero" ] && continue                       # a deleted ref: nothing to build
    if [ "$rsha" = "$zero" ]; then base=$(git merge-base "$lsha" origin/master 2>/dev/null) || base=""
    else base=$rsha; fi
    [ -z "$base" ] && continue
    sha=$lsha
    changed="$changed
$(git diff --name-only --diff-filter=AMR "$base" "$lsha")"
done
changed=$(printf '%s\n' "$changed" | sed '/^$/d' | sort -u)
[ -z "$changed" ] && exit 0
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
git ls-tree -r --name-only "$sha" > "$tmp/tracked"
git ls-files --others --exclude-standard > "$tmp/untracked"
: > "$tmp/includes"
sources=$(printf '%s\n' "$changed" | grep -E '\.(c|cc|cpp|cxx|h|hh|hpp|inc|inl)$')
tab=$(printf '\t')

printf '%s\n' "$sources" > "$tmp/sources"
# (one search of the pushed commit for all of them, not one for each file: a push of the whole tree is 10,000 sources)
only_changed() { LC_ALL=C awk -F '\t' 'FILENAME == ARGV[1] { want[$1] = 1; next } $1 in want' "$tmp/sources" -; }
# 1. the includes, as "<file><tab><include>" lines
git grep -E '^[[:space:]]*#[[:space:]]*include[[:space:]]*"[^"]*"' "$sha" |
    sed -n "s|^$sha:\([^:]*\):[^\"]*\"\([^\"]*\)\".*|\1$tab\2|p" | only_changed > "$tmp/includes"
# 2. a carriage return inside a line
git grep -lP '\r.' "$sha" | sed "s|^$sha:||" | only_changed > "$tmp/returns"
if [ -s "$tmp/returns" ]; then
    while read -r f; do note "$f holds a carriage return inside a line (clang and GCC do not read it as MSVC does)"; done < "$tmp/returns"
    fail=1
fi
# 1. an include resolves when a tracked path ends with it; one that only an untracked file here answers was never added
if [ -s "$tmp/includes" ]; then
    missing=$(LC_ALL=C awk -F '\t' '
        FILENAME == ARGV[1] { n = split($0, p, "/"); s = p[n]; tracked[s] = 1; for (i = n - 1; i >= 1; i--) { s = p[i] "/" s; tracked[s] = 1 } next }
        FILENAME == ARGV[2] { n = split($0, p, "/"); s = p[n]; here[s] = 1; for (i = n - 1; i >= 1; i--) { s = p[i] "/" s; here[s] = 1 } next }
        { inc = $2; if (inc ~ /^\// || inc ~ /\.\./) next; if (!(inc in tracked) && (inc in here)) print $1 " includes \"" inc "\"" }
    ' "$tmp/tracked" "$tmp/untracked" "$tmp/includes")
    if [ -n "$missing" ]; then
        printf '%s\n' "$missing" | while read -r line; do note "$line, which is here but not committed (git add it)"; done
        fail=1
    fi
fi
[ $fail = 0 ] || { note "refused: fix the above and push again"; exit 1; }

# 3. compile what the push changes
[ "$CB_PREPUSH_NO_BUILD" = 1 ] && exit 0
ninja_file=build/msvc/CMakeFiles/impl-Release.ninja
[ -f $ninja_file ] || { note "no build/msvc yet: the compile step is skipped"; exit 0; }
# "<source> <object>" for each object of the build, sources relative to the checkout (one area's tests alone, cb_tests_<area>, left out)
LC_ALL=C awk '/^build [^:]*\.obj: / { obj = $2; sub(/:$/, "", obj); src = $4; gsub(/\\/, "/", src); if (obj !~ /cb_tests_/) print src, obj }' $ninja_file |
    sed "s|^[^ ]*/$(basename "$root")/||" > "$tmp/objects"
object_of() { awk -v f="$1" '$1 == f { print $2; exit }' "$tmp/objects"; }
# a source that shares a unit with others is compiled in the .cxx that includes it
find build/msvc/migration/CMakeFiles -path '*/Unity/*.cxx' ! -path '*cb_tests_*' -exec grep -H '^#include "' {} + > "$tmp/units" 2>/dev/null
object_of_unit() {
    unit=$(grep -F "/$1\"" "$tmp/units" | head -1 | sed 's/\.cxx:.*/.cxx/')
    [ -n "$unit" ] && object_of "$unit"
}
objs=""
for f in $(printf '%s\n' "$sources" | grep -E '^(kernel|drivers|subsystems|sdk|shells)/.*\.(c|cc|cpp|cxx)$'); do
    git diff --quiet "$sha" -- "$f" 2>/dev/null || continue        # the working copy is not what is pushed
    obj=$(object_of "$f")
    [ -n "$obj" ] || obj=$(object_of_unit "$f")
    [ -n "$obj" ] && objs="$objs $obj"
done
[ -z "$objs" ] && exit 0
log=build/msvc/prepush.log
# Other sessions build in the same folder, so it is rarely idle: build only these objects (through cmake --build, which waits for
# the folder's lock: migration/build_lock.cmake), and when another build holds a file
# (LNK1104, C1083 on a compiler-generated file) build again -- ninja keeps what finished, so each try gets further.
tries=0
until cmd //c "call VcVars.cmd >nul && cmake --build build/msvc --config Release -j 8 -- -k 0 $objs" > "$log" 2>&1; do
    tries=$((tries + 1))
    grep -q "LNK1104\|cannot open compiler generated file\|Permission denied" "$log" || break
    [ $tries -ge 20 ] && { note "build/msvc stayed locked by another build through 20 tries: the compile step is skipped"; exit 0; }
    sleep 10
done
grep -q "FAILED" "$log" || exit 0
names=$changed
blamed=0
for n in $names; do
    grep -E "error|FAILED" "$log" | grep -qF "$(printf '%s' "$n" | sed 's|/|\\|g')" && blamed=1
    grep -E "error|FAILED" "$log" | grep -qF "$n" && blamed=1
done
if [ $blamed = 1 ]; then
    grep -E "error|FAILED" "$log" | head -20 >&2
    note "refused: a file this push changes does not compile (full log: $log)"
    exit 1
fi
note "warning: the build failed in files this push does not change (another session's edit?); see $log"
exit 0
