"""Migration/Denest.py: stage 2's layout pass. Each migrated component's `src/<area>/...` (the old folder, nested
inside the component) becomes the shape RULES.md gives every component:

    <Group>/<Component>/include/<area>/...   every header (.hpp .h .hh .inc ...): `#include "<area>/x.hpp"` stays as it is
    <Group>/<Component>/src/...              the .cpp files and their data, flat (src/<area>/... when it holds two areas)
    <Group>/<Component>/src/<area>/<engine>/ an engine with its own CMakeLists.txt, kept whole (CB_ENGINE_DIRS)
    <Group>/<Component>/tests/...            the *_test.cpp files and testdata/ (tests/<area>/... with two areas)

    python Migration/Denest.py [--dry-run] [--only Component,...]

Every file moves with `git mv`; every `#include "..."` whose target no longer resolves from the includer's new place
is rewritten to the target's include-root path. Writes Migration/denest_map.json (old path -> new path, repository-
relative) for the build files and path strings that name files.
"""
import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = {".hpp", ".h", ".hh", ".inc", ".ipp", ".tcc", ".hxx", ".def"}
SOURCE = {".cpp", ".cc", ".c", ".cxx"}
CODE = HEADER | SOURCE | {".rc"}
INCLUDE = re.compile(r'^(\s*#\s*include\s+")([^"]+)(")', re.M)
ENGINES = ["decompile/engine", "exact/emu/dosexec", "l2/support", "translate/frontends/python/pyfront", "formats/xex",
           "app/memcap", "xbox360/runtime", "build/x86link", "build/x86cc", "build/owide", "build/replay"]


def norm(p: str) -> str:
    return os.path.normpath(p).replace("\\", "/")


def git_files() -> set:
    out = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, capture_output=True).stdout.decode("utf-8").split("\0")
    return {f for f in out if f}


def plan(the_map: dict, only: set, tracked: set) -> dict:
    """repository-relative old path -> new path, for every file of every migrated area."""
    moves = {}
    for c in the_map["components"]:
        if only and c["name"] not in only:
            continue
        comp = f'{c["group"]}/{c["name"]}'
        areas = c["areas"]
        multi = len(areas) > 1
        for area in areas:
            base = ROOT / comp / "src" / area
            if not base.is_dir():
                continue
            # a folder with its own CMakeLists.txt (an engine, built by its own rules) stays whole, as do CB_ENGINE_DIRS
            engines = set(ENGINES) | {f"{area}/{c.parent.relative_to(base).as_posix()}" for c in base.rglob("CMakeLists.txt") if c.parent != base}
            for p in base.rglob("*"):
                if not p.is_file():
                    continue
                rel = p.relative_to(base).as_posix()          # path inside the area
                old = f"{comp}/src/{area}/{rel}"
                full = f"{area}/{rel}"
                sub = f"{area}/" if multi else ""
                if any(full == e or full.startswith(e + "/") for e in engines):
                    continue                                    # engines stay whole at src/<area>/<engine>
                parts = rel.split("/")
                ext = p.suffix.lower()
                if "testdata" in parts or "test_data" in parts:
                    new = f"{comp}/tests/{sub}{rel}"
                elif ext in SOURCE and (p.stem.endswith("_test") or "_test_" in p.stem):
                    new = f"{comp}/tests/{sub}{rel}"
                elif ext in HEADER:
                    new = f"{comp}/include/{area}/{rel}"
                else:
                    new = f"{comp}/src/{sub}{rel}"
                if new != old:
                    moves[old] = new
    return moves


def include_roots(the_map: dict, layout: str) -> list:
    """The include roots, in the order the build gives them: before ('old') or after ('new') the pass."""
    roots = []
    for c in the_map["components"]:
        comp = f'{c["group"]}/{c["name"]}'
        if layout == "new":
            roots.append(f"{comp}/include")
        roots.append(f"{comp}/src")
    return roots


def resolve(includer: str, text: str, files: set, roots: list):
    near = norm(str(Path(includer).parent / text))
    if near in files:
        return near
    for r in roots:
        cand = norm(f"{r}/{text}")
        if cand in files:
            return cand
    return None


def include_text(target: str, includer: str, roots: list, files: set) -> str:
    """The shortest include text that resolves to target from includer: its path under the first root holding it."""
    for r in roots:
        if target.startswith(r + "/"):
            text = target[len(r) + 1:]
            if resolve(includer, text, files, roots) == target:
                return text
    rel = os.path.relpath(target, str(Path(includer).parent)).replace("\\", "/")
    return rel


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--only", default="")
    args = ap.parse_args()
    the_map = json.loads((ROOT / "Migration" / "Map.json").read_text(encoding="utf-8"))
    only = {s for s in args.only.split(",") if s}
    tracked = git_files()
    # every file under every component (tracked or not: the kept-outside test files move too)
    files = set()
    for c in the_map["components"]:
        comp = ROOT / c["group"] / c["name"]
        for p in comp.rglob("*"):
            if p.is_file():
                files.add(p.relative_to(ROOT).as_posix())
    moves = plan(the_map, only, tracked)
    clash = [n for n in moves.values() if n in files and n not in moves]
    seen, dup = set(), []
    for n in moves.values():
        if n in seen:
            dup.append(n)
        seen.add(n)
    if clash or dup:
        print("clashes:", (clash + dup)[:20])
        return 1
    old_roots, new_roots = include_roots(the_map, "old"), include_roots(the_map, "new")
    new_files = (files - set(moves)) | set(moves.values())
    rewrites, unresolved = {}, 0
    for old in files:
        if Path(old).suffix.lower() not in CODE:
            continue
        try:
            text = (ROOT / old).read_bytes().decode("utf-8")
        except UnicodeDecodeError:
            continue
        new = moves.get(old, old)
        changed = False

        def fix(m):
            nonlocal changed, unresolved
            target = resolve(old, m.group(2), files, old_roots)
            if target is None:
                return m.group(0)
            target_new = moves.get(target, target)
            if resolve(new, m.group(2), new_files, new_roots) == target_new:
                return m.group(0)
            changed = True
            return m.group(1) + include_text(target_new, new, new_roots, new_files) + m.group(3)

        text2 = INCLUDE.sub(fix, text)
        if changed:
            rewrites[new] = text2
    print(f"{len(moves)} files move, {len(rewrites)} files get new includes")
    (ROOT / "Migration" / "denest_map.json").write_text(json.dumps(moves, indent=0, sort_keys=True), encoding="utf-8")
    if args.dry_run:
        for o, n in list(moves.items())[:25]:
            print(f"  {o} -> {n}")
        return 0
    for old, new in moves.items():
        a, b = ROOT / old, ROOT / new
        b.parent.mkdir(parents=True, exist_ok=True)
        if old in tracked:
            r = subprocess.run(["git", "mv", old, new], cwd=ROOT, capture_output=True, text=True)
            if r.returncode != 0:
                print("git mv failed:", old, r.stderr.strip())
                return 1
        else:
            a.rename(b)
    for old in moves:
        d = (ROOT / old).parent
        while d.is_dir() and not any(d.iterdir()):
            d.rmdir()
            d = d.parent
    for new, text in rewrites.items():
        (ROOT / new).write_bytes(text.encode("utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
