"""Migrate.py: moves CodeBreaker's src/ into CodeBreakerV2's layout, reusing every line (docs/MIGRATION.md, stage 1).

    python Migration/Migrate.py --from C:/.../CodeBreaker [--only formats,core] [--dry-run]

Re-runnable: each run copies the current src/ again, so the old tree can keep moving while this one is made to build.
What it does, per entry of Map.json:
  - copies src/<area>/ (the files git knows, as they are on disk) to <Group>/<Component>/src/<area>/, keeping every
    relative path, so `#include "core/fs.hpp"` and the like keep working;
  - writes the component's component.json (marked "migrated"), README.md and CMakeLists.txt;
  - applies the text rewrites of Map.json (paths that name the old layout);
  - copies src/third_party/ to ThirdParty/Bundled/, and the checkout's data folders (config, tests, samples);
  - writes Migration/Build.cmake: src/CMakeLists.txt with its paths pointed at the new places.
A folder this script owns (a component's src/<area>/) is replaced whole; nothing else in the repository is touched.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent


AREA_ROOT: dict = {}   # area -> its component folder, set in main()
PATCHES: dict = {}     # "core/testing.hpp" -> [(old, new)]: applied as the file is copied (Map.json "patches")
KEPT: set = set()      # the kept-outside files (kept_outside()), which a copy leaves where they are
COMMANDS = ("add_executable", "add_library", "set_source_files_properties", "add_subdirectory", "target_sources", "target_precompile_headers")


def relative_sources(text: str) -> str:
    """A source named relative to the old src/ on a CMake command that takes files is the file in its component."""
    areas_re = "|".join(sorted(AREA_ROOT, key=len, reverse=True))
    def line_fix(line: str) -> str:
        if not line.lstrip().startswith(COMMANDS):
            return line
        return re.sub(r'(?<=[\s("])((?:' + areas_re + r')/[A-Za-z0-9_./-]+)',
                      lambda m: "${CB_REPO}/" + AREA_ROOT[m.group(1).split("/")[0]] + "/src/" + m.group(1), line)
    return "\n".join(line_fix(line) for line in text.split("\n"))


def git_files(checkout: Path, prefix: str) -> list[str]:
    out = subprocess.run(["git", "-c", "core.quotepath=off", "ls-files", "-z", "--", prefix], cwd=checkout,
                         capture_output=True, check=True).stdout
    return [p for p in out.decode("utf-8").split("\0") if p]


def write_if_changed(target: Path, data: bytes) -> bool:
    """Writes only a file whose bytes differ, so an unchanged file keeps its time and the build does not redo it."""
    try:
        if target.read_bytes() == data:
            return False
    except OSError:
        target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    return True


def copy_tree(checkout: Path, prefix: str, dest: Path, rewrites: list[tuple[re.Pattern, str]], stats: dict) -> None:
    """The files git knows under `prefix`, from the working tree, to `dest`; a file in `dest` that is no longer there goes."""
    wanted = set()
    for rel in git_files(checkout, prefix):
        source = checkout / rel
        if not source.is_file():
            continue   # (deleted in the working tree)
        target = dest / Path(rel).relative_to(prefix)
        wanted.add(target)
        data = source.read_bytes()
        if rewrites and source.suffix in (".cpp", ".hpp", ".cc", ".hh", ".h", ".inc", ".cmake", ".txt"):
            try:
                text = data.decode("utf-8")
            except UnicodeDecodeError:
                text = None
            if text is not None:
                changed = text
                for pattern, replacement in rewrites:
                    changed = pattern.sub(replacement, changed)
                if source.suffix == ".cmake" or source.name == "CMakeLists.txt":
                    changed = relative_sources(changed)
                for old, new in PATCHES.get(rel[len("src/"):] if rel.startswith("src/") else rel, []):
                    if new in changed:
                        continue
                    crlf = old not in changed
                    o, n = (old.replace("\n", "\r\n"), new.replace("\n", "\r\n")) if crlf else (old, new)
                    if o not in changed:
                        raise SystemExit(f"patch of {rel} no longer applies: src/ changed there; fix Map.json")
                    changed = changed.replace(o, n, 1)
                if changed != text:
                    stats["rewritten"] += 1
                    data = changed.encode("utf-8")
        if write_if_changed(target, data):
            stats["written"] += 1
        stats["files"] += 1
    if dest.exists():
        for f in sorted(dest.rglob("*"), reverse=True):
            if f.is_file() and f not in wanted and f.name != "migrated_areas.inc" and f not in KEPT:
                f.unlink()
                stats["removed"] += 1
            elif f.is_dir() and not any(f.iterdir()):
                f.rmdir()


def readme(component: dict) -> str:
    areas = ", ".join(f"`src/{a}`" for a in component["areas"])
    return f"""# {component['name']}

## Purpose

{component['description']}

Migrated from CodeBreaker's {areas} as it was (docs/MIGRATION.md, stage 1): the code is the old code, in its old
folders under `src/`, built by `Migration/Build.cmake` as the static library `{component['target']}`. It leaves the
migrated state when it meets every rule of RULES.md (its own binary, a C ABI at its edges, the naming rules).

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

{", ".join(component.get('dependencies', [])) or "none"}
"""


def manifest(component: dict) -> dict:
    return {
        "name": component["name"],
        "kind": "lib" if component["layer"] != "shell" else "exe",
        "layer": component["layer"],
        "prefix": "",
        "description": component["description"],
        "dependencies": component.get("dependencies", []),
        "exports": [],
        "migrated": {"from": [f"src/{a}" for a in component["areas"]], "target": component["target"]},
        **({"thirdParty": component["thirdParty"]} if "thirdParty" in component else {}),
    }


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--from", dest="checkout", required=True, help="the CodeBreaker checkout (holds src/)")
    parser.add_argument("--only", default="", help="comma-separated areas to copy (default: all)")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    checkout = Path(args.checkout).resolve()
    the_map = json.loads((HERE / "Map.json").read_text(encoding="utf-8"))
    only = {a for a in args.only.split(",") if a}

    rewrites = [(re.compile(r["pattern"]), r["replacement"]) for r in the_map["rewrites"]]
    area_root = {}   # area -> the component folder (relative to the repository) whose src/ holds it
    for c in the_map["components"]:
        for a in c["areas"]:
            area_root[a] = f"{c['group']}/{c['name']}"
    AREA_ROOT.update(area_root)
    for patch in the_map.get("patches", []):
        PATCHES.setdefault(patch["file"], []).append((patch["old"], patch["new"]))
    kept_outside(checkout, area_root, {"written": 0}, copy=False)   # (the list first, so the copies leave those files alone)
    # every src/ folder must have a home
    folders = {p.split("/")[1] for p in git_files(checkout, "src") if p.count("/") >= 2}
    homeless = sorted(folders - set(area_root) - set(the_map["not_areas"]))
    if homeless:
        print("src/ folders with no component in Map.json:", ", ".join(homeless))
        return 1

    rewrites.append((re.compile(r"std::filesystem::path p = std::filesystem::path\(CB_SOURCE_DIR\) / fs::from_text\(relative\);"),
                     "std::filesystem::path p = migrated_area_path(relative);   // (Migration: the old src/ folders are in the components)"))
    rewrites.append((re.compile(r"\nstd::filesystem::path data_path\(std::string_view relative\) \{"),
                     "\n#include \"core/migrated_areas.inc\"\n\nstd::filesystem::path data_path(std::string_view relative) {"))
    areas_re = "|".join(sorted(area_root, key=len, reverse=True))
    rewrites.append((re.compile(r'"C:/co/src/(' + areas_re + r')/'),   # (tests' expected paths under a made-up checkout)
                     lambda m: '"C:/co/' + area_root[m.group(1)] + '/src/' + m.group(1) + '/'))
    rewrites.append((re.compile(r'\b(checkout_root\(\)|checkout_root|reference_checkout\(\)|checkout|root) / "src" / "(' + areas_re + r')"'),
                     lambda m: m.group(1) + ' / "' + area_root[m.group(2)].replace("/", '" / "') + '" / "src" / "' + m.group(2) + '"'))
    rewrites.append((re.compile(r'path\(CB_SOURCE_DIR\) / "(' + areas_re + r')"'),
                     lambda m: 'path(CB_SOURCE_DIR).parent_path() / "' + area_root[m.group(1)].replace("/", '" / "') + '" / "src" / "' + m.group(1) + '"'))
    stats = {"files": 0, "rewritten": 0, "written": 0, "removed": 0}
    for c in the_map["components"]:
        folder = ROOT / c["group"] / c["name"]
        print(f"{c['group']}/{c['name']}: {', '.join(c['areas'])}")
        if args.dry_run:
            continue
        for a in c["areas"]:
            if only and a not in only:
                continue
            copy_tree(checkout, f"src/{a}", folder / "src" / a, rewrites, stats)
        write_if_changed(folder / "CMakeLists.txt", (
            f"# {c['name']}: migrated from {', '.join('src/' + a for a in c['areas'])}; its target ({c['target']}) is made by\n"
            f"# Migration/Build.cmake until it meets the rules (docs/MIGRATION.md).\ncb_component()\n").encode("utf-8"))
    if not args.dry_run:
        write_area_table(area_root)
        write_dependencies(the_map)
        write_build(checkout, the_map, area_root)
    if not args.dry_run and not only:
        bundled = ROOT / "ThirdParty" / "Bundled"
        KEPT.update({bundled / "LICENSE.md", bundled / "VERSION"})   # (written below: the copy leaves them)
        copy_tree(checkout, "src/third_party", bundled, [], stats)
        licences = sorted(str(p.relative_to(bundled)).replace("\\", "/") for p in bundled.rglob("*")
                          if p.is_file() and re.match(r"(?i)(.*-)?(license|licence|copying)", p.name))
        write_if_changed(bundled / "LICENSE.md", (
            "# Licences of the bundled libraries\n\nThe old src/third_party, moved as it was (docs/MIGRATION.md); each library keeps its own\n"
            "licence, listed here. README.md says which library each file belongs to.\n\n" + "".join(f"- `{l}`\n" for l in licences)).encode("utf-8"))
        write_if_changed(bundled / "VERSION", b"the versions of each library: README.md\n")
        for data in the_map["data_folders"]:
            source, target = (data, data) if isinstance(data, str) else (data["from"], data["to"])
            copy_tree(checkout, source, ROOT / target, [], stats)
        for f in the_map["root_files"]:
            write_if_changed(HERE / f, (checkout / "src" / f).read_bytes())
        for folder in the_map.get("merged_folders", []):   # (into a folder this repository has too: only its files, none removed)
            for rel in git_files(checkout, folder):
                if rel.startswith("docs/sdk/reference/"):
                    continue   # (made from this repository's headers by the SDK's reference tool: never the old checkout's)
                if (checkout / rel).is_file() and write_if_changed(ROOT / rel, (checkout / rel).read_bytes()):
                    stats["written"] += 1
        for source, target in the_map.get("extra_files", []):
            write_if_changed(ROOT / target, (checkout / source).read_bytes())
    if not args.dry_run:
        kept_outside(checkout, area_root, stats)
    print(f"{stats['files']} files, {stats['written']} written (changed), {stats['removed']} removed, {stats['rewritten']} with rewrites")
    return 0


def kept_outside(checkout: Path, area_root: dict, stats: dict, copy: bool = True) -> None:
    """The files of Microsoft's that tests read and git never holds (tests/kept_outside.txt): copied where this machine has
    them, each named in .gitignore so it is never committed here either."""
    ignores = []
    for line in (checkout / "tests" / "kept_outside.txt").read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        rel = line.split("\t")[0]
        parts = rel.split("/")
        if parts[0] == "src" and len(parts) > 2 and parts[1] in area_root:
            target = f"{area_root[parts[1]]}/src/{'/'.join(parts[1:])}"
        else:
            target = rel
        ignores.append("/" + target)
        KEPT.add(ROOT / target)
        if copy and (checkout / rel).is_file() and write_if_changed(ROOT / target, (checkout / rel).read_bytes()):
            stats["written"] += 1
    if not copy:
        return
    gitignore = ROOT / ".gitignore"
    text = gitignore.read_text(encoding="utf-8")
    begin, end = "# --- kept outside (Migration/Migrate.py, from tests/kept_outside.txt): files of Microsoft's, never committed ---", "# --- end of kept outside ---"
    block = begin + "\n" + "\n".join(sorted(ignores)) + "\n" + end + "\n"
    if begin in text:
        text = text[:text.index(begin)] + block + text[text.index(end) + len(end) + 1:]
    else:
        text = text.rstrip("\n") + "\n\n" + block
    write_if_changed(gitignore, text.encode("utf-8"))


def write_area_table(area_root: dict) -> None:
    """core/migrated_areas.inc: where each old src/ folder is, for data_path (included inside cb::testing)."""
    rows = ",\n".join(f'    {{"{a}", "{r}/src"}}' for a, r in sorted(area_root.items()))
    text = ("// Written by Migration/Migrate.py: where each folder of the old src/ is now (Migration/Map.json). Included by\n"
            "// core/testing.cpp inside cb::testing; data_path names a test's file by its path under the old src/.\n"
            "inline std::filesystem::path migrated_area_path(std::string_view relative) {\n"
            "    static const std::pair<std::string_view, std::string_view> kAreas[] = {\n" + rows + "};\n"
            "    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();\n"
            "    const std::string_view head = relative.substr(0, relative.find_first_of(\"/\\\\\"));\n"
            "    for (const auto& [area, folder] : kAreas)\n"
            "        if (head == area) return repository / std::filesystem::path(folder) / fs::from_text(relative);\n"
            "    return std::filesystem::path(CB_SOURCE_DIR) / fs::from_text(relative);\n"
            "}\n\n"
            "std::vector<std::filesystem::path> migrated_source_roots() {\n"
            "    const std::filesystem::path repository = std::filesystem::path(CB_SOURCE_DIR).parent_path();\n"
            "    std::vector<std::filesystem::path> out;\n"
            "    for (const char* folder : {" + ", ".join(sorted({f'"{r}/src"' for r in area_root.values()})) + "})\n"
            "        out.push_back(repository / folder);\n"
            "    return out;\n"
            "}\n")
    write_if_changed(ROOT / "Kernel" / "Runtime" / "src" / "core" / "migrated_areas.inc", text.encode("utf-8"))


def write_dependencies(the_map: dict) -> None:
    """Each component's dependencies: the components whose folders its sources include (component.json)."""
    owner = {a: c for c in the_map["components"] for a in c["areas"]}
    for c in the_map["components"]:
        folder = ROOT / c["group"] / c["name"]
        used = set()
        for f in (folder / "src").rglob("*"):
            if f.suffix not in (".cpp", ".hpp", ".cc", ".hh", ".h", ".inc"):
                continue
            for m in re.finditer(r'#include "([a-z_0-9]+)/', f.read_text(encoding="utf-8", errors="replace")):
                o = owner.get(m.group(1))
                if o is not None and o is not c:
                    used.add(binary(o))
        c["dependencies"] = sorted(used)
        write_if_changed(folder / "component.json", (json.dumps(manifest(c), indent=2) + "\n").encode("utf-8"))
        write_if_changed(folder / "README.md", readme(c).encode("utf-8"))


def binary(c: dict) -> str:
    return c["name"] + (".exe" if c["layer"] == "shell" else ".lib")


def write_build(checkout: Path, the_map: dict, area_root: dict) -> None:
    """src/CMakeLists.txt, its paths pointed at the components: `${CMAKE_CURRENT_LIST_DIR}/<area>` is the area's folder."""
    text = (checkout / "src" / "CMakeLists.txt").read_text(encoding="utf-8")
    # (the project line and the minimum version belong to the repository's own CMakeLists.txt)
    text = re.sub(r"^cmake_minimum_required\([^)]*\)\s*$", "", text, flags=re.M)
    text = re.sub(r"^project\([^)]*\)\s*$", "", text, flags=re.M)
    text = re.sub(r"^set\(CMAKE_(RUNTIME|ARCHIVE)_OUTPUT_DIRECTORY[^)]*\)\s*$", "", text, flags=re.M)
    def area_path(m: re.Match) -> str:
        area = m.group(2)
        if area in area_root:
            return f"${{CB_REPO}}/{area_root[area]}/src/{area}"
        return m.group(0)
    text = text.replace("${CMAKE_CURRENT_FUNCTION_LIST_DIR}", "${CB_ROOT}").replace("${CMAKE_CURRENT_LIST_DIR}", "${CB_ROOT}")
    text = re.sub(r"(\$\{CB_ROOT\})/([a-z_0-9]+)", area_path, text)
    text = relative_sources(text)
    # the unity unit of a source hangs on its path under the old src/: the same path, so the same units
    text = text.replace('file(RELATIVE_PATH rel "${CB_ROOT}" "${src}")',
                        'string(REGEX REPLACE "^.*/(Kernel|Drivers|Subsystems|Sdk|Shells)/[^/]+/src/" "" rel "${src}")')
    # CB_SOURCE_DIR is the old src/ folder: its parent is the checkout (here the repository); data_path finds the areas
    text = text.replace('CB_SOURCE_DIR="${CB_NATIVE_ROOT}"', 'CB_SOURCE_DIR="${CB_REPO}/src"')
    for old, new in the_map["build_rewrites"]:
        text = text.replace(old, new)
    roots = sorted({f"${{CB_REPO}}/{r}/src" for r in area_root.values()})
    header = (
        "# Migration/Build.cmake: written by Migration/Migrate.py from CodeBreaker's src/CMakeLists.txt. Do not edit: change the\n"
        "# script or its Map.json. It builds the migrated components as the old tree did (the same targets, flags, unity\n"
        "# batches and engines); a component leaves it when it meets the rules (docs/MIGRATION.md).\n"
        "get_filename_component(CB_REPO \"${CMAKE_CURRENT_LIST_DIR}/..\" ABSOLUTE)\n"
        "set(CB_ROOT \"${CB_REPO}/Migration\")\n"
        f"set(CB_AREA_ROOTS\n  " + "\n  ".join(roots) + ")\n"
        + "".join(f"set(CB_AREA_{a} \"${{CB_REPO}}/{r}/src\")\n" for a, r in sorted(area_root.items()))
    )
    write_if_changed(HERE / "Build.cmake", (header + text).encode("utf-8"))
    lines = [f"add_subdirectory({c['group']}/{c['name']})" for c in the_map["components"]]
    write_if_changed(HERE / "Components.cmake", ("# Written by Migration/Migrate.py: the migrated components (Map.json).\n" + "\n".join(lines) + "\n").encode("utf-8"))


if __name__ == "__main__":
    sys.exit(main())
