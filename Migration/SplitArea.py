"""Stage 2: split one migrated component into driver folders (Migration/SplitFormats.py made general). A plan names the
home component, its area, and the families: each family a new component of the same area whose headers keep their
names (<area>/<x>.hpp), so no #include changes; the home keeps what is left. It moves with git mv, then teaches
Build.cmake, Map.json and core/migrated_areas.inc the new folders.
  python Migration/SplitArea.py <plan.json>"""
import json, subprocess, sys
from pathlib import Path
R = Path(__file__).resolve().parent.parent
plan = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
home, area, families = R / plan["home"], plan["area"], plan["families"]
group = Path(plan["home"]).parent.as_posix()
def git(*a): subprocess.run(["git", *a], cwd=R, check=True, stdout=subprocess.DEVNULL)
moved = {}
for comp, fam in families.items():
    new = R / group / comp
    for stem in fam["stems"].split():
        hits = 0
        for side, rel in (("include", Path(area)), ("src", Path()), ("tests", Path()), ("tests", Path("include") / area)):
            base = home / side / rel
            if "*" in stem:   # a pattern, which may name a subfolder ("backends/go*")
                cands = sorted(base.glob(stem)) if base.exists() else []
            else:
                cands = [base / stem] + [base / f"{stem}{e}" for e in (".hpp", ".h", ".inc", ".cpp")] + [base / f"{stem}_test.cpp"]
            for cand in cands:
                if cand.exists():
                    dst = new / side / rel / cand.relative_to(base); dst.parent.mkdir(parents=True, exist_ok=True)
                    git("mv", str(cand.relative_to(R)), str(dst.relative_to(R))); hits += 1
                    moved[cand.relative_to(R).as_posix()] = dst.relative_to(R).as_posix()
        if not hits: sys.exit(f"{stem}: nothing to move")
    home_json = json.loads((home / "component.json").read_text(encoding="utf-8"))
    (new / "component.json").write_text(json.dumps({**home_json, "name": comp, "description": fam["description"],
        "migrated": {**home_json.get("migrated", {}), "split_from": plan["home"]}}, indent=2) + "\n", encoding="utf-8")
    (new / "README.md").write_text(f"# {comp}\n\n{fam['description']}\n\nSplit from {plan['home']} by Migration/SplitArea.py. Its headers keep "
                                   f"their names (`{area}/<x>.hpp`); it is built into cb_{area} with {plan['home']} until the drivers become DLLs.\n", encoding="utf-8")
    git("add", str((new / "component.json").relative_to(R)), str((new / "README.md").relative_to(R)))
comps = list(families)
# Build.cmake
p = R / "Migration" / "Build.cmake"; s = p.read_bytes().decode("utf-8"); nl = "\r\n" if "\r\n" in s else "\n"
def rep(a, b):
    global s
    if s.count(a) != 1: sys.exit(f"Build.cmake: {a!r} found {s.count(a)} times")
    s = s.replace(a, b)
H = "${CB_REPO}/" + plan["home"]
rep(f"  {H}/include{nl}", f"  {H}/include{nl}" + "".join(f"  ${{CB_REPO}}/{group}/{c}/include{nl}" for c in comps))
rep(f"  {H}/src{nl}", f"  {H}/src{nl}" + "".join(f"  ${{CB_REPO}}/{group}/{c}/src{nl}" for c in comps))
rep(f'set(CB_SRC_{area} "{H}/src")', f'set(CB_SRC_{area} "{H}/src"' + "".join(f' "${{CB_REPO}}/{group}/{c}/src"' for c in comps) + ")   # (and its driver folders: Migration/SplitArea.py)")
rep(f'set(CB_TESTS_{area} "{H}/tests")', f'set(CB_TESTS_{area} "{H}/tests"' + "".join(f' "${{CB_REPO}}/{group}/{c}/tests"' for c in comps) + ")")
hn = Path(plan["home"]).name
rep(f'set(CB_ONE_AREA_{hn} "{area}")', f'set(CB_ONE_AREA_{hn} "{area}")' + "".join(f'{nl}set(CB_ONE_AREA_{c} "{area}")' for c in comps))
p.write_bytes(s.encode("utf-8"))
# Map.json
p = R / "Migration" / "Map.json"; m = json.loads(p.read_text(encoding="utf-8"))
i = [k for k, c in enumerate(m["components"]) if c["name"] == hn][0]
for c in reversed(comps): m["components"].insert(i + 1, {**m["components"][i], "name": c, "split_from": plan["home"]})
p.write_text(json.dumps(m, indent=2) + "\n", encoding="utf-8")
# core/migrated_areas.inc
p = R / "Kernel/Runtime/include/core/migrated_areas.inc"; s = p.read_bytes().decode("utf-8")
row = f'    {{"{area}", "{plan["home"]}", false}},\n'
rep(row, row + "".join(f'    {{"{area}", "{group}/{c}", false}},\n' for c in comps))
rep(f'"{plan["home"]}", "', f'"{plan["home"]}", ' + "".join(f'"{group}/{c}", ' for c in comps) + '"')
p.write_bytes(s.encode("utf-8"))
(R / "Migration" / f"split_{area}_map.json").write_text(json.dumps(moved, indent=1) + "\n", encoding="utf-8")
print(len(moved), "moved into", ", ".join(comps))
