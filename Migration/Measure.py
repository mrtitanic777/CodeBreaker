"""Migration/Measure.py: measure how fast the build and the tests are, so every claim about speed is a number.

    python Migration/Measure.py build [--dir build/msvc-migrated] [--top 15]
        The last build in the folder, read from ninja's own log (.ninja_log: each output's start and end, ms):
        wall time, CPU time of the compiles, the parallelism reached against the jobs asked for, the slowest units,
        time per target (cb_decompile, cb_tests ...) and per component, and the critical tail (what ran alone at the end).

    python Migration/Measure.py test [--shards 16] [--area a,b] [--filter text] [--exe path]
        Runs cb_tests split into shards (--shard K/N), all at once, and reports wall time, the sum of the shards' times,
        each shard's time (the slowest sets the wall), pass/fail counts, the failures, and the slowest tests (--times).
        This is also the fast way to run the tests.

    python Migration/Measure.py progress [--log build/migrated-build.log]
        A build that is running: steps done of all, the rate of the last minutes (from ninja's log), and when it ends.

    python Migration/Measure.py history [--last 20]
        Every measurement so far (build/measure-history.jsonl), oldest first: watch a change make things faster or slower.
"""
import argparse
import datetime
import json
import os
import re
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HISTORY = ROOT / "build" / "measure-history.jsonl"


def record(kind: str, data: dict) -> None:
    HISTORY.parent.mkdir(parents=True, exist_ok=True)
    row = {"kind": kind, "when": datetime.datetime.now().isoformat(timespec="seconds"), **data}
    with HISTORY.open("a", encoding="utf-8") as f:
        f.write(json.dumps(row) + "\n")


def fmt(ms: float) -> str:
    s = ms / 1000
    return f"{s:7.1f} s" if s < 120 else f"{s / 60:6.1f} min"


def last_build(log: Path) -> list:
    """The entries of the last build: ninja writes each as it finishes, so end times rise within one build; going back
    from the end, the first entry whose end is later than the one after it belongs to the build before."""
    rows = []
    for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) < 4:
            continue
        rows.append((int(parts[0]), int(parts[1]), parts[3]))
    out = []
    for start, end, path in reversed(rows):
        if out and end > out[-1][1] + 1000:
            break
        out.append((start, end, path))
    return list(reversed(out))


TARGET = re.compile(r"CMakeFiles/([^/]+?)\.dir/")
COMPONENT = re.compile(r"/(Kernel|Drivers|Subsystems|Sdk|Shells|Tools)/([^/]+)/")


def build(args) -> int:
    log = ROOT / args.dir / ".ninja_log"
    if not log.exists():
        print(f"no {log}")
        return 1
    rows = [r for r in last_build(log) if not r[2].endswith("cmake.verify_globs")]
    if not rows:
        print("no build in the log")
        return 1
    t0 = min(r[0] for r in rows)
    wall = max(r[1] for r in rows) - t0
    cpu = sum(r[1] - r[0] for r in rows)
    per_target, per_component = defaultdict(float), defaultdict(float)
    for start, end, path in rows:
        m = TARGET.search(path)
        per_target[m.group(1) if m else "(other)"] += end - start
        c = COMPONENT.search(path)
        per_component[f"{c.group(1)}/{c.group(2)}" if c else "(unity or other)"] += end - start
    # how many ran at once, sampled each second
    samples = []
    for t in range(t0, t0 + wall, 1000):
        samples.append(sum(1 for s, e, _ in rows if s <= t < e))
    busy = sum(samples) / max(1, len(samples))
    alone = 0
    for n in reversed(samples):
        if n > 2:
            break
        alone += 1
    print(f"last build in {args.dir}: {len(rows)} steps")
    print(f"  wall {fmt(wall)}   compile CPU {fmt(cpu)}   average running at once {busy:.1f}"
          f"   (jobs: {os.environ.get('CB_JOBS', '16')}; {os.cpu_count()} threads)")
    print(f"  tail: the last {alone} s ran 2 or fewer steps at once (links and the slowest units)")
    print(f"\n  slowest {args.top} steps:")
    for start, end, path in sorted(rows, key=lambda r: r[0] - r[1])[:args.top]:
        print(f"    {fmt(end - start)}  {path[-110:]}")
    print("\n  CPU per target:")
    for name, ms in sorted(per_target.items(), key=lambda kv: -kv[1])[:args.top]:
        print(f"    {fmt(ms)}  {100 * ms / cpu:5.1f}%  {name}")
    record("build", {"dir": args.dir, "steps": len(rows), "wall_s": round(wall / 1000, 1), "cpu_s": round(cpu / 1000, 1),
                     "parallel": round(busy, 2), "tail_s": alone,
                     "top_targets": {k: round(v / 1000, 1) for k, v in sorted(per_target.items(), key=lambda kv: -kv[1])[:10]}})
    return 0


def test(args) -> int:
    exe = Path(args.exe) if args.exe else ROOT / "build" / "msvc-migrated" / "Migrated" / "bin" / "Release" / "cb_tests.exe"
    out_dir = ROOT / "build" / "measure"
    out_dir.mkdir(parents=True, exist_ok=True)
    base = [str(exe), "--times"]
    if args.area:
        base += ["--area", args.area]
    if args.filter:
        base += ["--filter", args.filter]
    n = args.shards
    t0 = time.monotonic()
    procs = []
    for k in range(n):
        log = out_dir / f"shard{k}.log"
        f = log.open("w", encoding="utf-8")
        procs.append((subprocess.Popen(base + ["--shard", f"{k}/{n}"], cwd=ROOT, stdout=f, stderr=subprocess.STDOUT), f, log, time.monotonic()))
    times = []
    for p, f, log, started in procs:
        p.wait()
        f.close()
        times.append(time.monotonic() - started)
    wall = time.monotonic() - t0
    passed = failed = skipped = 0
    fails, slow, crashed = [], [], []
    for p, _, log, _ in procs:
        text = log.read_text(encoding="utf-8", errors="replace")
        if not re.search(r"^\d+ passed, \d+ failed", text, re.M):   # no summary: the shard died (crash, or refused its arguments)
            last = re.findall(r"^(?:PASS|FAIL|SKIP)\s+(\S+)", text, re.M)
            crashed.append(f"{log.name} (exit {p.returncode}) after {last[-1] if last else 'nothing'}")
        for m in re.finditer(r"^(\d+) passed, (\d+) failed[^,\n]*(?:, (\d+) skipped)?", text, re.M):
            passed += int(m.group(1)); failed += int(m.group(2)); skipped += int(m.group(3) or 0)
        fails += re.findall(r"^FAIL  (\S+)", text, re.M)
        slow += [(float(a), b) for a, b in re.findall(r"^SLOW\s+([\d.]+)\s+(\S+)", text, re.M)]
    print(f"cb_tests in {n} shards: wall {wall:.1f} s, shards' sum {sum(times):.1f} s, slowest shard {max(times):.1f} s, fastest {min(times):.1f} s")
    print(f"  {passed} passed, {failed} failed, {skipped} skipped   (logs: build/measure/shard*.log)")
    for name in fails:
        print(f"  FAIL {name}")
    for c in crashed:
        print(f"  CRASHED {c}")
    print(f"\n  slowest tests:")
    for secs, name in sorted(slow, reverse=True)[:args.top]:
        print(f"    {secs:7.2f} s  {name}")
    record("test", {"shards": n, "area": args.area, "filter": args.filter, "wall_s": round(wall, 1), "sum_s": round(sum(times), 1),
                    "slowest_shard_s": round(max(times), 1), "passed": passed, "failed": failed, "fails": fails[:50], "crashed": crashed})
    return 1 if failed or crashed else 0


def progress(args) -> int:
    text = (ROOT / args.log).read_text(encoding="utf-8", errors="replace") if (ROOT / args.log).exists() else ""
    steps = re.findall(r"^\[(\d+)/(\d+)\]", text, re.M)
    if not steps:
        print("no build output yet")
        return 0
    done, total = int(steps[-1][0]), int(steps[-1][1])
    rows = last_build(ROOT / args.dir / ".ninja_log")
    failed = len(re.findall(r"^FAILED:", text, re.M))
    if len(rows) < 5:
        print(f"{done}/{total} steps; too early for a rate")
        return 0
    t_end = max(r[1] for r in rows)
    t0 = min(r[0] for r in rows)
    recent = [r for r in rows if r[1] >= t_end - args.window * 1000]
    window = max(1.0, min(args.window, (t_end - t0) / 1000))
    rate = len(recent) / window                      # steps per second, lately
    left = total - done
    eta = left / rate if rate > 0 else float("inf")
    finish = datetime.datetime.now() + datetime.timedelta(seconds=eta)
    print(f"{done}/{total} steps ({100 * done / total:.0f}%), {failed} failed so far; running {fmt((t_end - t0))}")
    print(f"rate over the last {window:.0f} s: {rate * 60:.1f} steps/min; {left} left: about {eta / 60:.0f} min more, done near {finish:%I:%M %p}")
    print("(units differ in size, and the last steps are links that run alone: take it as a floor)")
    return 0


def history(args) -> int:
    if not HISTORY.exists():
        print("no measurements yet")
        return 0
    rows = [json.loads(l) for l in HISTORY.read_text(encoding="utf-8").splitlines() if l.strip()][-args.last:]
    for r in rows:
        if r["kind"] == "build":
            print(f'{r["when"]}  build  wall {r["wall_s"]:8.1f} s  cpu {r["cpu_s"]:9.1f} s  x{r["parallel"]:<5} steps {r["steps"]}')
        else:
            print(f'{r["when"]}  test   wall {r["wall_s"]:8.1f} s  sum {r["sum_s"]:9.1f} s  {r["shards"]} shards  '
                  f'{r["passed"]} passed {r["failed"]} failed  {r.get("area") or "all"}')
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build"); b.add_argument("--dir", default="build/msvc-migrated"); b.add_argument("--top", type=int, default=15)
    t = sub.add_parser("test"); t.add_argument("--shards", type=int, default=16); t.add_argument("--area", default="")
    t.add_argument("--filter", default=""); t.add_argument("--exe", default=""); t.add_argument("--top", type=int, default=15)
    p = sub.add_parser("progress"); p.add_argument("--log", default="build/migrated-build.log"); p.add_argument("--dir", default="build/msvc-migrated")
    p.add_argument("--window", type=int, default=300)
    h = sub.add_parser("history"); h.add_argument("--last", type=int, default=20)
    args = ap.parse_args()
    return {"build": build, "test": test, "progress": progress, "history": history}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
