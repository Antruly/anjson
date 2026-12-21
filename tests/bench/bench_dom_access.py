#!/usr/bin/env python3
"""DOM access benchmark: anjson C ABI vs yyjson 0.13.0 on evidence corpora.

Inputs come from tests/bench/evidence/manifest.json: the 12 standard +
representative third-party corpora (stress fixtures are opt-in).  Each corpus
is SHA-256/size verified against the manifest before benchmarking.

Same C harness (tests/bench/cabi/dom_access_bench.c) is compiled twice:
  * anjson: -DUSE_ANJSON, linked against build/libanjson.so
  * yyjson: linked with yyjson.c from the reference sources

Workloads per corpus (same path/access sets and checksums for both):
  ptr : anjson_ptr_get vs yyjson_ptr_getn over a fixed 20-50 path set
        (nested/array/escaped-key/miss paths)
  obj : full-document traversal counting/hashing every object entry via
        anjson_obj_iter vs yyjson_obj_iter
  arr : full-document traversal counting/hashing every array element via
        anjson_arr_iter vs yyjson_arr_iter
  acc : typed access mix (doc_root + obj_get/arr_get chain + typed getters),
        repeated on the same fixed fields (object/array lookup caches warm)

Protocol: pinned to one CPU with taskset when available, per-corpus warmup,
3 alternating passes x 15 rounds (default), reporting min/median/p10/p90 ns
per unit and anjson/yyjson ratios. Raw per-round samples, host load, corpus
and library/compiler hashes are written to results/ JSON and CSV.
"""
import argparse
import csv
import hashlib
import json
import os
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
CABI = ROOT / "tests" / "bench" / "cabi"
MANIFEST = ROOT / "tests" / "bench" / "evidence" / "manifest.json"
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
sys.path.insert(0, str(ROOT / "tests" / "bench"))
import bench_dom_parity as bdp  # noqa: E402
import bench_corpora as bc  # noqa: E402

TARGET = 0.769
CSV_FIELDS = ["corpus", "category", "mode", "backend", "pass", "round",
              "elapsed_ns", "units", "ns_per_unit", "checksum"]


def load_avg():
    try:
        a, b, c = os.getloadavg()
        return [round(a, 2), round(b, 2), round(c, 2)]
    except OSError:
        return None


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def cmd_first_line(cmd):
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=20)
        return r.stdout.decode("utf-8", "replace").strip().splitlines()[0]
    except Exception:  # noqa: BLE001
        return None


def pick_quiet_cpu():
    """Pick an idle P-core (avoiding busy SMT siblings) when the host exposes
    Linux cpufreq/topology; fall back to bench_corpora.pick_cpu()."""
    taskset = shutil.which("taskset")
    if not taskset or not Path("/proc/stat").is_file():
        return bdp.pick_cpu()
    try:
        cpus = sorted(os.sched_getaffinity(0))

        def read_stat():
            out = {}
            for ln in open("/proc/stat"):
                if ln.startswith("cpu") and ln[3].isdigit():
                    parts = ln.split()
                    out[int(parts[0][3:])] = list(map(int, parts[1:]))
            return out

        def read_freqs():
            freqs = {}
            for c in cpus:
                fp = Path(f"/sys/devices/system/cpu/cpu{c}/cpufreq/cpuinfo_max_freq")
                try:
                    freqs[c] = int(fp.read_text().strip())
                except OSError:
                    pass
            return freqs

        def siblings(c):
            fp = Path(f"/sys/devices/system/cpu/cpu{c}/topology/thread_siblings_list")
            try:
                spec = fp.read_text().strip()
            except OSError:
                return [c]
            out = []
            for part in spec.split(","):
                if "-" in part:
                    a, b = part.split("-")
                    out.extend(range(int(a), int(b) + 1))
                elif part.isdigit():
                    out.append(int(part))
            return out or [c]

        a = read_stat()
        time.sleep(0.15)
        b = read_stat()
        util = {}
        for c in cpus:
            if c in a and c in b:
                d = [y - x for x, y in zip(b[c], a[c])]
                idle = d[3] + (d[4] if len(d) > 4 else 0)
                tot = sum(d)
                util[c] = 1.0 - (idle / tot if tot > 0 else 0.0)
        freqs = read_freqs()
        maxf = max(freqs.values()) if freqs else None
        cands = cpus
        if maxf is not None and any(v == maxf for v in freqs.values()):
            # Prefer full-speed P-cores; keep slower cores as fallback only.
            pcs = [c for c in cpus if freqs.get(c) == maxf]
            if pcs:
                cands = pcs
        def score(c):
            u = util.get(c, 0.0)
            sib = [x for x in siblings(c) if x != c and x in util]
            if sib:
                u = max(u, max(util[x] for x in sib))
            return (u, c)
        best = min(cands, key=score)
        return (taskset, str(best))
    except Exception:  # noqa: BLE001
        return bdp.pick_cpu()


def run_capture(cmd, env=None):
    return subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, env=env or ENV)


def compile_cmd(cmd):
    r = run_capture(cmd)
    if r.returncode != 0:
        print("compile failed:", " ".join(map(str, cmd)))
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        raise SystemExit(1)


def percentile(sorted_vals, p):
    n = len(sorted_vals)
    if n == 0:
        return 0.0
    if n == 1:
        return sorted_vals[0]
    pos = (n - 1) * (p / 100.0)
    lo = int(pos)
    hi = min(lo + 1, n - 1)
    frac = pos - lo
    return sorted_vals[lo] * (1.0 - frac) + sorted_vals[hi] * frac


def ptr_escape(token: bytes) -> bytes:
    return token.replace(b"~", b"~0").replace(b"/", b"~1")


def gen_paths(obj, limit=44):
    paths = []
    seen = set()

    def add(p):
        if p not in seen and len(paths) < limit:
            seen.add(p)
            paths.append(p)
            return True
        return False

    def walk(v, prefix, depth):
        if len(paths) >= limit or depth > 10:
            return
        if isinstance(v, dict):
            for k, val in v.items():
                kb = k.encode("utf-8") if isinstance(k, str) else str(k).encode()
                p = prefix + b"/" + ptr_escape(kb)
                if len(p) > 160:
                    continue
                add(p)
                if len(paths) >= limit:
                    return
                walk(val, p, depth + 1)
        elif isinstance(v, list):
            if not v:
                return
            idxs = []
            for i in (0, 1, len(v) // 2, len(v) - 1):
                if 0 <= i < len(v) and i not in idxs:
                    idxs.append(i)
            for i in idxs:
                p = prefix + b"/" + str(i).encode()
                add(p)
                if len(paths) >= limit:
                    return
                walk(v[i], p, depth + 1)

    walk(obj, b"", 0)
    return paths


def corpus_misses(cid):
    miss2 = {
        "twitter": b"/statuses/999999/id",
        "citm": b"/events/999999/name",
        "canada": b"/features/999999/properties/name",
        "34k": b"/items/999999/id",
        "5m": b"/items/999999/id",
    }.get(cid, b"/0/__missing__")
    return [b"/__missing__", b"/__missing__/nested", miss2,
            b"/__missing~1key", b"/__missing~0key"]


HOT_ACCESS = {
    "twitter": ["statuses", 50, "user", "screen_name"],
    "citm": ["events", "138586341", "name"],
    "canada": ["features", 0, "geometry", "coordinates", 479, 0, 1],
    "34k": ["items", 123, "meta", "note"],
    "5m": ["items", 123, "meta", "note"],
}


def hot_ops(cid, obj):
    steps = HOT_ACCESS.get(cid)
    if not steps:
        return None
    cur = obj
    out_steps = []
    for st in steps:
        if isinstance(cur, dict) and isinstance(st, str) and st in cur:
            kb = st.encode("utf-8")
            out_steps.append("o" + kb.hex())
            cur = cur[st]
        elif isinstance(cur, list) and isinstance(st, int) and 0 <= st < len(cur):
            out_steps.append("a" + str(st))
            cur = cur[st]
        else:
            return None
    if isinstance(cur, bool):
        kind = "b"
    elif cur is None:
        kind = "t"
    elif isinstance(cur, int):
        kind = "i" if cur < 0 else "u"
    elif isinstance(cur, float):
        kind = "d"
    elif isinstance(cur, str):
        kind = "s"
    else:
        return None
    return [(kind, out_steps)] * 4


def gen_ops(obj, max_unique=6):
    found = []

    def leaf_kind(v):
        if isinstance(v, bool):
            return "b"
        if v is None:
            return "t"
        if isinstance(v, int):
            return "i" if v < 0 else "u"
        if isinstance(v, float):
            return "d"
        if isinstance(v, str):
            return "s"
        return None

    def walk(v, steps, depth):
        if len(found) >= max_unique or depth > 8:
            return
        if isinstance(v, dict):
            for k, val in v.items():
                kb = k.encode("utf-8") if isinstance(k, str) else str(k).encode()
                if not kb or len(kb) > 96:
                    continue
                step = "o" + kb.hex()
                if isinstance(val, (dict, list)):
                    walk(val, steps + [step], depth + 1)
                else:
                    kind = leaf_kind(val)
                    if kind:
                        found.append((kind, steps + [step]))
                if len(found) >= max_unique:
                    return
        elif isinstance(v, list):
            if not v:
                return
            idxs = []
            for i in (0, len(v) // 2, len(v) - 1):
                if 0 <= i < len(v) and i not in idxs:
                    idxs.append(i)
            for i in idxs:
                val = v[i]
                step = "a" + str(i)
                if isinstance(val, (dict, list)):
                    walk(val, steps + [step], depth + 1)
                else:
                    kind = leaf_kind(val)
                    if kind:
                        found.append((kind, steps + [step]))
                if len(found) >= max_unique:
                    return

    walk(obj, [], 0)
    if not found:
        return [("t", [])]
    ops = list(found)
    ops.append(found[0])
    ops.append(found[0])
    return ops


def count_nodes(v, cap=200000):
    n = 1
    stack = [v]
    while stack:
        x = stack.pop()
        if isinstance(x, dict):
            for y in x.values():
                n += 1
                if n >= cap:
                    return n
                if isinstance(y, (dict, list)):
                    stack.append(y)
        elif isinstance(x, list):
            for y in x:
                n += 1
                if n >= cap:
                    return n
                if isinstance(y, (dict, list)):
                    stack.append(y)
    return n


def check_lib():
    lib = BUILD / "libanjson.so"
    if not lib.is_file():
        compile_cmd([str(ANLANGC), "build", "--shared",
                     str(ROOT / "src" / "capi.anl"), "-o", str(lib)])
    return lib


def compile_bins(tmp, yy_src):
    clang = os.environ.get("ANLANG_CLANG", "clang")
    anl_exe = tmp / "dom_bench_anjson"
    compile_cmd([
        clang, "-std=c11", "-O3", "-march=native", "-DUSE_ANJSON",
        f"-I{ROOT / 'include'}", str(CABI / "dom_access_bench.c"),
        "-L", str(BUILD), "-lanjson", f"-Wl,-rpath,{BUILD}", "-lm",
        "-o", str(anl_exe),
    ])
    yy_exe = tmp / "dom_bench_yyjson"
    compile_cmd([
        clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
        str(CABI / "dom_access_bench.c"), str(yy_src / "yyjson.c"),
        "-lm", "-o", str(yy_exe),
    ])
    return anl_exe, yy_exe, clang


def parse_output(stdout, rounds):
    lines = [ln for ln in stdout.decode("utf-8", "replace").splitlines() if ln.strip()]
    if len(lines) != 4 * rounds:
        raise SystemExit(f"unexpected bench output lines {len(lines)} != {4*rounds}: {lines[:8]}")
    out = {}
    for ln in lines:
        mode, ns, chk = ln.split()
        out.setdefault(mode, []).append((int(ns), int(chk)))
    return out


def load_specs(tmp, args):
    manifest = json.loads(MANIFEST.read_text())
    corpora_dir = bc.find_corpora_dir()
    wanted = set(args.ids.split(",")) if args.ids else None
    specs = []
    for item in manifest["corpora"]:
        cid = item["id"]
        if wanted and cid not in wanted:
            continue
        if not wanted:
            if item.get("category") not in ("standard", "representative"):
                continue
            if not item.get("representative", True):
                continue
        if item.get("category") == "stress" or item.get("file") is None:
            if not args.include_stress and not wanted:
                continue
            path = tmp / f"doc_{cid}.json"
            if cid == "34k":
                path.write_bytes(bdp.make_doc_34k())
            elif cid == "5m":
                path.write_bytes(bdp.make_doc_5mb())
            else:
                continue
        else:
            path = corpora_dir / item["file"]
            if not path.is_file():
                raise SystemExit(
                    f"missing corpus {path}; run tests/bench/fetch_corpora.py")
            if sha256_file(path) != item["sha256"]:
                raise SystemExit(f"sha256 mismatch for corpus {cid} ({path})")
            if path.stat().st_size != item["bytes"]:
                raise SystemExit(f"size mismatch for corpus {cid} ({path})")
        specs.append((cid, path, item))
    if not specs:
        raise SystemExit("no corpora selected")
    return specs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--rounds", type=int, default=15)
    ap.add_argument("--ids", default="", help="comma-separated manifest corpus ids")
    ap.add_argument("--include-stress", action="store_true",
                    help="also run generated 34k/5m stress fixtures")
    ap.add_argument("--json-out", default=str(ROOT / "results" / "dom_access_evidence.json"))
    ap.add_argument("--csv-out", default=str(ROOT / "results" / "dom_access_evidence_samples.csv"))
    ap.add_argument("--ptr-scale", type=float, default=1.0)
    ap.add_argument("--acc-scale", type=float, default=1.0)
    args = ap.parse_args()
    args.passes = max(3, args.passes)
    args.rounds = max(1, args.rounds)

    load_start = load_avg()
    pin = pick_quiet_cpu()
    print(f"pinned CPU: {pin[1] if pin else 'unpinned'}")
    if load_start:
        print(f"host load average at start: {load_start}")
    yy_src = bdp.find_yyjson_src() or bc.find_yyjson_src()
    if not yy_src:
        print("yyjson source not found; benchmark skipped")
        return 1
    lib = check_lib()
    tmp = Path(tempfile.mkdtemp(prefix="anljsondomaccess-"))
    anl_exe, yy_exe, clang = compile_bins(tmp, yy_src)
    specs = load_specs(tmp, args)

    try:
        clang_version = subprocess.run([clang, "--version"], stdout=subprocess.PIPE,
                                       stderr=subprocess.STDOUT).stdout.decode(
                                           "utf-8", "replace").splitlines()[0]
    except Exception:  # noqa: BLE001
        clang_version = None
    try:
        anlangc_version = subprocess.run([str(ANLANGC), "--version"],
                                         stdout=subprocess.PIPE,
                                         stderr=subprocess.STDOUT).stdout.decode(
                                             "utf-8", "replace").strip().splitlines()[0]
    except Exception:  # noqa: BLE001
        anlangc_version = None
    try:
        git_head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=str(ROOT),
                                  stdout=subprocess.PIPE).stdout.decode().strip()
    except Exception:  # noqa: BLE001
        git_head = None

    results = {
        "method": {
            "manifest": str(MANIFEST.relative_to(ROOT)),
            "pinned_cpu": pin[1] if pin else None,
            "passes": args.passes,
            "rounds_per_pass": args.rounds,
            "order": "alternating anjson/yyjson per pass (odd passes reversed)",
            "c_flags": "-std=c11 -O3 -march=native",
            "libanjson": "anlangc build --shared src/capi.anl (default profile)",
            "target_ratio": TARGET,
            "load_avg_start": load_start,
            "load_avg_end": None,
            "yyjson_src": str(yy_src),
            "sha256": {
                "libanjson.so": sha256_file(lib),
                "include/anjson.h": sha256_file(ROOT / "include" / "anjson.h"),
                "src/capi.anl": sha256_file(ROOT / "src" / "capi.anl"),
                "src/anjson.anl": sha256_file(ROOT / "src" / "anjson.anl"),
                "yyjson.c": sha256_file(yy_src / "yyjson.c"),
                "yyjson.h": sha256_file(yy_src / "yyjson.h"),
            },
            "compilers": {
                "clang": clang_version,
                "anlangc_version": anlangc_version,
                "anlangc_sha256": sha256_file(ANLANGC) if ANLANGC.is_file() else None,
            },
            "git_head": git_head,
            "platform": platform.platform(),
            "cpu_count": os.cpu_count(),
        },
        "inputs": {},
        "results": {},
        "derived": {},
    }
    csv_rows = []

    for cid, cpath, meta in specs:
        raw = cpath.read_bytes()
        obj = json.loads(raw.decode("utf-8"))
        hits = gen_paths(obj, limit=44)
        misses = corpus_misses(cid)
        paths = hits + misses
        if len(paths) > 50:
            paths = paths[:45] + misses
        if len(paths) < 20:
            raise SystemExit(f"corpus {cid}: only {len(paths)} paths, expected 20-50")
        escaped_hits = sum(1 for p in hits if b"~0" in p or b"~1" in p)
        paths_file = tmp / f"paths_{cid}.hex"
        paths_file.write_text("\n".join(p.hex() for p in paths) + "\n", encoding="ascii")
        ops = hot_ops(cid, obj) or gen_ops(obj)
        ops_file = tmp / f"ops_{cid}.txt"
        ops_file.write_text("\n".join(
            " ".join([k] + steps) for k, steps in ops) + "\n", encoding="ascii")
        nodes = count_nodes(obj, cap=200000)
        base = max(1, int(meta.get("bench", {}).get("iters", 1)))
        warm = max(1, int(meta.get("bench", {}).get("warmup", 2)))
        ptr_iters = max(500, int(100000 / max(1, len(paths)) * args.ptr_scale))
        iter_iters = base
        acc_iters = max(1000, int(15000 * args.acc_scale))
        if cid == "5m":
            iter_iters = max(2, base)
        iters = {"ptr": ptr_iters, "obj": iter_iters, "arr": iter_iters,
                 "acc": acc_iters}
        results["inputs"][cid] = {
            "file": meta.get("file") or f"generated:{cid}",
            "category": meta.get("category", "generated"),
            "representative": bool(meta.get("representative", True)),
            "sha256": sha256_file(cpath),
            "bytes": len(raw), "manifest_iters": base, "warmup": warm,
            "paths": len(paths), "path_hits": len(hits),
            "path_misses": len(misses), "escaped_key_hits": escaped_hits,
            "paths_hex": [p.hex() for p in paths],
            "ops": len(ops), "ops_spec": [" ".join([k] + steps) for k, steps in ops],
            "est_nodes": nodes, "iters": iters,
        }
        print(f"corpus {cid} [{meta.get('category')}]: {len(raw)} bytes, "
              f"{len(paths)} paths ({escaped_hits} escaped-key hits), {len(ops)} ops, "
              f"iters={iters}, warm={warm}")

        samples = {"anjson": {m: [] for m in ("ptr", "obj", "arr", "acc")},
                   "yyjson": {m: [] for m in ("ptr", "obj", "arr", "acc")}}
        checks = {"anjson": {}, "yyjson": {}}
        for p in range(args.passes):
            order = [("anjson", anl_exe), ("yyjson", yy_exe)]
            if p % 2 == 1:
                order.reverse()
            for key, exe in order:
                cmd = [str(exe), str(cpath), str(paths_file), str(ops_file),
                       str(ptr_iters), str(iter_iters), str(acc_iters), str(warm),
                       str(args.rounds)]
                if pin:
                    cmd = [pin[0], "-c", pin[1]] + cmd
                r = run_capture(cmd)
                if r.returncode != 0:
                    print(r.stderr.decode("utf-8", "replace")[:3000])
                    raise SystemExit(f"bench run failed {cid}/{key}")
                out = parse_output(r.stdout, args.rounds)
                for mode in ("ptr", "obj", "arr", "acc"):
                    vals = out[mode]
                    sums = {c for _, c in vals}
                    if len(sums) != 1:
                        raise SystemExit(f"unstable checksum {cid}/{key}/{mode}: {sums}")
                    cs = next(iter(sums))
                    if mode in checks[key] and checks[key][mode] != cs:
                        raise SystemExit(f"checksum changed {cid}/{key}/{mode}")
                    checks[key][mode] = cs
                    units = iters[mode] * (len(paths) if mode == "ptr" else 1)
                    for ri, (ns, _) in enumerate(vals):
                        samples[key][mode].append((p, ri, ns))
                        csv_rows.append({
                            "corpus": cid, "category": meta.get("category", "gen"),
                            "mode": mode, "backend": key, "pass": p,
                            "round": ri, "elapsed_ns": ns, "units": units,
                            "ns_per_unit": f"{ns / units:.6f}", "checksum": cs,
                        })
            for mode in ("ptr", "obj", "arr", "acc"):
                if mode in checks["anjson"] and mode in checks["yyjson"]:
                    if checks["anjson"][mode] != checks["yyjson"][mode]:
                        raise SystemExit(
                            f"checksum mismatch {cid}/{mode}: "
                            f"anjson={checks['anjson'][mode]} yyjson={checks['yyjson'][mode]}")
        for mode in ("ptr", "obj", "arr", "acc"):
            if checks["anjson"][mode] != checks["yyjson"][mode]:
                raise SystemExit(f"final checksum mismatch {cid}/{mode}")
            units = iters[mode] * (len(paths) if mode == "ptr" else 1)
            entry = {"units_per_round": units, "checksum": checks["anjson"][mode]}
            stats = {}
            for key in ("anjson", "yyjson"):
                vals = sorted(ns / units for _, _, ns in samples[key][mode])
                stats[key] = {
                    "min_ns": vals[0],
                    "median_ns": statistics.median(vals),
                    "p10_ns": percentile(vals, 10),
                    "p90_ns": percentile(vals, 90),
                    "samples": len(vals),
                }
                entry[key] = stats[key]
                entry[key]["rounds_ns_raw"] = [ns for _, _, ns in samples[key][mode]]
            for stat in ("min", "median", "p10", "p90"):
                entry[f"{stat}_ratio"] = (stats["anjson"][f"{stat}_ns"] /
                                          stats["yyjson"][f"{stat}_ns"])
            entry["pass_min"] = entry["min_ratio"] <= TARGET
            entry["pass_median"] = entry["median_ratio"] <= TARGET
            results["results"].setdefault(cid, {})[mode] = entry

    results["method"]["load_avg_end"] = load_avg()

    print("\n== DOM access benchmark (ns per unit; lower is faster) ==")
    print(f"{'corpus':<22} {'mode':<4} {'anjson min/med/p10/p90':>32} "
          f"{'yyjson min/med/p10/p90':>32} {'ratio min/med':>15} {'pass':>6}")
    for cid, _, _ in specs:
        for mode in ("ptr", "obj", "arr", "acc"):
            e = results["results"][cid][mode]
            a, y = e["anjson"], e["yyjson"]
            ok = (e["min_ratio"] <= TARGET and e["median_ratio"] <= TARGET)
            print(f"{cid:<22} {mode:<4} "
                  f"{a['min_ns']:7.2f}/{a['median_ns']:7.2f}/{a['p10_ns']:7.2f}/{a['p90_ns']:7.2f} "
                  f"{y['min_ns']:7.2f}/{y['median_ns']:7.2f}/{y['p10_ns']:7.2f}/{y['p90_ns']:7.2f} "
                  f"{e['min_ratio']:6.3f}/{e['median_ratio']:<6.3f} "
                  f"{'PASS' if ok else 'FAIL':>6}")
    worst = max((e["median_ratio"], cid, mode)
                for cid in results["results"]
                for mode, e in results["results"][cid].items())
    worst_min = max((e["min_ratio"], cid, mode)
                    for cid in results["results"]
                    for mode, e in results["results"][cid].items())
    all_pass = all(e["median_ratio"] <= TARGET and e["min_ratio"] <= TARGET
                   for cid in results["results"]
                   for e in results["results"][cid].values())
    failed = [(cid, mode, round(e["min_ratio"], 3), round(e["median_ratio"], 3))
              for cid in results["results"]
              for mode, e in results["results"][cid].items()
              if not (e["min_ratio"] <= TARGET and e["median_ratio"] <= TARGET)]
    print(f"\nworst median ratio: {worst[0]:.3f}x at {worst[1]}/{worst[2]} "
          f"(target <= {TARGET}x)")
    print(f"worst min ratio: {worst_min[0]:.3f}x at {worst_min[1]}/{worst_min[2]}")
    print(f"all {4 * len(specs)} cells <= {TARGET}x (min and median): "
          f"{'YES' if all_pass else 'NO'}")
    if failed:
        print(f"failed cells ({len(failed)}): {failed}")
    results["derived"] = {
        "worst_median_ratio": worst[0], "worst_median_cell": [worst[1], worst[2]],
        "worst_min_ratio": worst_min[0], "worst_min_cell": [worst_min[1], worst_min[2]],
        "all_le_target": all_pass,
        "failed_cells": failed,
    }

    json_out = Path(args.json_out)
    json_out.parent.mkdir(parents=True, exist_ok=True)
    json_out.write_text(json.dumps(results, indent=2), encoding="utf-8")
    csv_out = Path(args.csv_out)
    csv_out.parent.mkdir(parents=True, exist_ok=True)
    with open(csv_out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=CSV_FIELDS)
        w.writeheader()
        for row in csv_rows:
            w.writerow(row)
    print(f"wrote {json_out}")
    print(f"wrote {csv_out} ({len(csv_rows)} raw round rows)")
    return 0 if all_pass else 1


if __name__ == "__main__":
    sys.exit(main())
