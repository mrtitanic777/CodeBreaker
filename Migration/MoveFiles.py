"""Migration/MoveFiles.py: stage 2's mover. Moves files (or whole folders) of the migrated tree from one area to another
and rewrites every #include and build reference that named them, so the tree builds the same after the move.

    python Migration/MoveFiles.py plan.json [--dry-run]

plan.json is a list of {"from": "<area>/<path>", "to": "<area>/<path>"} (a folder ends in "/"), area-relative as the
code includes them (`build/x86asm/x86asm.hpp`); Migration/Map.json says which component's src/ each area is in.

What it does, in order:
  1. reads every source file of every component's src/ and resolves each `#include "..."` as the compiler would (next to
     the file first, then from the src/ roots);
  2. `git mv`s each file to its new place;
  3. rewrites each include whose target moved, or that no longer resolves from the includer's new place, to the
     target's new root-relative path (`#include "toolchain/x86asm/x86asm.hpp"`);
  4. rewrites the area-relative names and the component paths in Migration/Build.cmake and in the CMake files under the
     components' src/ (unity lists, engine folders, explicit sources).
Angle-bracket includes are left alone. Run a configure and a build after it: a moved .cpp joins its new area's library.
"""
import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE_EXT = {".cpp", ".hpp", ".h", ".cc", ".hh", ".inc", ".c", ".ipp", ".tcc", ".rc", ".def"}
INCLUDE = re.compile(r'^(\s*#\s*include\s+")([^"]+)(")', re.M)


def area_roots() -> dict:
    the_map = json.loads((ROOT / "Migration" / "Map.json").read_text(encoding="utf-8"))
    roots = {}
    for c in the_map["components"]:
        for a in c["areas"]:
            roots[a] = ROOT / c["group"] / c["name"] / "src"
    return roots


def norm(p: str) -> str:
    return os.path.normpath(p).replace("\\", "/")


def physical(roots: dict, rel: str) -> Path:
    return roots[rel.split("/")[0]] / rel


def all_files(roots: dict) -> dict:
    """area-relative path -> physical path, for every file under every area's folder."""
    out = {}
    for a, r in roots.items():
        base = r / a
        if base.is_dir():
            for p in base.rglob("*"):
                if p.is_file():
                    out[str(p.relative_to(r)).replace("\\", "/")] = p
    return out


def expand(plan: list, files: dict) -> dict:
    moves = {}
    for step in plan:
        src, dst = step["from"].rstrip("/"), step["to"].rstrip("/")
        if src in files:
            moves[src] = dst
            continue
        prefix = src + "/"
        inside = [f for f in files if f.startswith(prefix)]
        if not inside:
            raise SystemExit(f"nothing at {step['from']}")
        for f in inside:
            moves[f] = dst + "/" + f[len(prefix):]
    for src, dst in moves.items():
        if dst in files and dst not in moves:
            raise SystemExit(f"{dst} exists already (moving {src})")
    return moves


def resolve(includer: str, text: str, files: set) -> str | None:
    near = norm(str(Path(includer).parent / text))
    if near in files:
        return near
    t = norm(text)
    return t if t in files else None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("plan")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    roots = area_roots()
    files = all_files(roots)
    plan = json.loads(Path(args.plan).read_text(encoding="utf-8"))
    moves = expand(plan, files)
    old_set = set(files)
    new_set = (old_set - set(moves)) | set(moves.values())

    # 1. every source file's includes, resolved in the old tree
    rewrites = {}   # new area-relative path of the includer -> its new text
    for rel, p in files.items():
        if p.suffix.lower() not in SOURCE_EXT:
            continue
        try:
            text = p.read_bytes().decode("utf-8")   # (bytes: line ends stay as they are)
        except UnicodeDecodeError:
            continue
        new_rel = moves.get(rel, rel)
        changed = False

        def fix(m):
            nonlocal changed
            target = resolve(rel, m.group(2), old_set)
            if target is None:
                return m.group(0)
            target_new = moves.get(target, target)
            if resolve(new_rel, m.group(2), new_set) == target_new:
                return m.group(0)
            changed = True
            return m.group(1) + target_new + m.group(3)

        text2 = INCLUDE.sub(fix, text)
        if changed:
            rewrites[new_rel] = text2

    # 4 (computed now). build files: area-relative names and component paths
    build_files = [ROOT / "Migration" / "Build.cmake"] + [p for r in set(roots.values()) for p in r.rglob("*")
                                                           if p.is_file() and (p.name == "CMakeLists.txt" or p.suffix == ".cmake")]
    folder_moves = {}
    for step in plan:
        src, dst = step["from"].rstrip("/"), step["to"].rstrip("/")
        folder_moves[src] = dst
    build_rewrites = {}
    for bf in build_files:
        text = bf.read_bytes().decode("utf-8")
        text2 = text
        for src, dst in sorted(folder_moves.items(), key=lambda kv: -len(kv[0])):
            old_phys = str(physical(roots, src).relative_to(ROOT)).replace("\\", "/")
            new_phys = str(physical(roots, dst).relative_to(ROOT)).replace("\\", "/")
            text2 = text2.replace(old_phys, new_phys)
            text2 = re.sub(r'(?<![\w/.-])' + re.escape(src) + r'(?=[/\s")]|$)', dst, text2, flags=re.M)
        if text2 != text:
            build_rewrites[bf] = text2

    print(f"{len(moves)} files move, {len(rewrites)} files get new includes, {len(build_rewrites)} build files change")
    if args.dry_run:
        for s, d in list(moves.items())[:40]:
            print(f"  {s} -> {d}")
        for r in list(rewrites):
            print(f"  includes: {r}")
        for b in build_rewrites:
            print(f"  build: {b.relative_to(ROOT)}")
        return 0

    # 2. move
    for src, dst in moves.items():
        a, b = physical(roots, src), physical(roots, dst)
        b.parent.mkdir(parents=True, exist_ok=True)
        r = subprocess.run(["git", "mv", str(a), str(b)], cwd=ROOT, capture_output=True, text=True)
        if r.returncode != 0:   # (a file git does not hold: moved as a file)
            a.rename(b)
    for src in moves:   # empty folders left behind
        d = physical(roots, src).parent
        while d.is_dir() and not any(d.iterdir()) and d not in roots.values():
            d.rmdir()
            d = d.parent
    # 3. includes
    for rel, text in rewrites.items():
        physical(roots, rel).write_text(text, encoding="utf-8", newline="")
    # 4. build files (a build file that moved is rewritten at its new place)
    for bf, text in build_rewrites.items():
        if not bf.exists():
            for src, dst in moves.items():
                if physical(roots, src) == bf:
                    bf = physical(roots, dst)
        bf.write_text(text, encoding="utf-8", newline="")
    return 0


if __name__ == "__main__":
    sys.exit(main())
