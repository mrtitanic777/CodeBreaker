#!/usr/bin/env bash
# tuned_engine.sh <build folder> <program>... -- the decompiler's engine (Core.dll) of a GCC build, optimized by a record of itself at work,
# with the same output. What it gains, and why the record is empty today: docs/development/speed.md. The build folder is one Build.cmd or CMake made; the
# programs are what it learns from, a dozen or more of the kinds that matter (16-bit, 32-bit, drivers, DOS).
#
# Three steps: Core.dll is built so that it writes down what runs, the programs are decompiled with it, and it is built again by that record. The
# last program is not learned from: its C from before and after must be the same, byte for byte, or the engine is put back as it was.
set -euo pipefail
[ $# -ge 3 ] || { echo "usage: tuned_engine.sh <build folder> <program> <program>..." >&2; exit 2; }
build=$(cd "$1" && pwd); shift
native() { if command -v cygpath >/dev/null; then cygpath -m "$1"; else echo "$1"; fi; }
cmake=$(sed -n 's/^CMAKE_COMMAND:INTERNAL=//p' "$build/CMakeCache.txt")
command -v cygpath >/dev/null && cmake=$(cygpath -u "$cmake")
work=$(mktemp -d); trap 'rm -rf "${work:?}"' EXIT
profile="$build/engine-profile"
bin="$build/Migrated/bin/Release"; [ -d "$bin" ] || bin="$build/Migrated/bin"
core="$build/bin/Release"; [ -d "$core" ] || core="$build/bin"
library=Core.dll; [ -f "$core/$library" ] || library=$(basename "$(ls "$core"/*Core.so 2>/dev/null | head -1)")
program="$bin/codebreaker"; [ -x "$program" ] || program="$bin/CodeBreaker"

make_core() {   # learn, use or nothing
  "$cmake" -S "$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$build/CMakeCache.txt")" -B "$(native "$build")" "-DCB_ENGINE_PROFILE=$1" "-DCB_ENGINE_PROFILE_FOLDER=$(native "$profile")" > "$work/build.log" 2>&1 &&
    "$cmake" --build "$(native "$build")" --config Release --target Core.dll >> "$work/build.log" 2>&1 || { tail -20 "$work/build.log" >&2; exit 1; }
  cp "$core/$library" "$bin/$library"
}
decompile() {   # <program> <where its C goes>: nothing saved from before
  mkdir -p "$work/w"
  CB_JOBS=1 CB_NO_CACHE=1 CB_WORK_FOLDER=$(native "$work/w") CB_KNOWLEDGE_DB=$(native "$work/kb.sqlite") "$program" decompile "$(native "$1")" --out "$(native "$2")" > "$work/said" 2>&1 || { cat "$work/said" >&2; exit 1; }
}

last=${!#}
make_core ""
decompile "$last" "$work/warm.c"    # (the tables of Windows' names are made here, once)
decompile "$last" "$work/before.c"
rm -rf "${profile:?}"; mkdir -p "$profile"
make_core learn
for p in "${@:1:$#-1}"; do decompile "$p" "$work/learned.c"; echo "learned from $(basename "$p")"; done
if [ -z "$(find "$profile" -name '*.gcda' -print -quit)" ]; then
  echo "nothing was written down of what ran: the engine is put back" >&2
  make_core ""
  exit 1
fi
make_core use
decompile "$last" "$work/after.c"
if ! cmp -s "$work/before.c" "$work/after.c"; then
  echo "the tuned engine answers otherwise than the plain one for $(basename "$last"): put back" >&2
  make_core ""
  exit 1
fi
echo "$bin/$library is tuned"
