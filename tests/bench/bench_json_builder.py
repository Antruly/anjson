#!/usr/bin/env python3
"""HttpArena /json build_json benchmark: anjson native builder vs yyjson.

Both C drivers parse data/dataset.json once at startup through their own C API
(anjson_parse + path queries vs yyjson_read + obj_get), copy the 50 item
records into an identical C struct, and on every timed iteration rebuild the
exact libuvcpp main.cc build_json(count, m) response shape:

  {"count":N,"items":[{"active":...,"category":...,"id":...,"name":...,
   "price":...,"quantity":...,"rating":{"count":...,"score":...},
   "tags":[...],"total":price*quantity*m},...]}

anjson always resets and reuses its internal output buffer
(anjson_builder_reset); the yyjson control uses yyjson_mut_doc_new /
yyjson_mut_* / yyjson_mut_write with the default allocator per request.
Nothing is pre-rendered: every timed request walks the item records and writes
compact JSON bytes.

The script checks byte-for-byte equality between the two implementations and
against an independent Python construction of the expected response for every
(count, m) pair. Timing uses alternating passes on one pinned CPU and reports
min/median ns/op plus raw round samples and host load averages. Results are
written to build/bench_json_builder.json.
"""
import argparse
import hashlib
import json
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
ENV = dict(os.environ)
SRC = ROOT / "tests" / "bench" / "json_builder_bench.c"
CC = os.environ.get("CC", "clang")

DEFAULT_PAIRS = [
    (50, 1),
    (1, 3), (5, 7), (10, 2), (15, 5),
    (25, 4), (40, 8), (50, 6),
    (7, 2), (23, 11),
]


def load_avg():
    try:
        a, b, c = os.getloadavg()
        return [round(a, 2), round(b, 2), round(c, 2)]
    except OSError:
        return None


def find_dataset(explicit):
    cands = []
    if explicit:
        cands.append(Path(explicit).expanduser())
    env = os.environ.get("HTTPARENA_DATASET")
    if env:
        cands.append(Path(env).expanduser())
    cands.append(Path.home() / "mintSet" / "public" / "HttpArena" / "data" / "dataset.json")
    cands.append(ROOT.parent / "HttpArena" / "data" / "dataset.json")
    for d in cands:
        if d.is_file():
            return d
    raise SystemExit("dataset.json not found; pass --dataset PATH or set HTTPARENA_DATASET")


def find_yyjson_src():
    cands = []
    jl = os.environ.get("JSON_LIBS_DIR")
    if jl:
        cands.append(Path(jl).expanduser() / "yyjson" / "src")
    cands.append(Path.home() / "projects" / "anjson-refs" / "yyjson" / "src")
    cands.append(BUILD / "jsonlibs" / "yyjson" / "src")
    cands.append(ROOT / "third_party" / "yyjson")
    for d in cands:
        if (d / "yyjson.c").is_file() and (d / "yyjson.h").is_file():
            return d
    return None


def pick_cpu():
    taskset = shutil.which("taskset")
    if not taskset:
        return None
    try:
        cpus = sorted(os.sched_getaffinity(0))
        cpu = str(cpus[0]) if cpus else "0"
        if subprocess.run([taskset, "-c", cpu, "true"],
                          stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode == 0:
            return (taskset, cpu)
    except OSError:
        pass
    return None


def run_capture(cmd, env=None):
    return subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, env=env or ENV)


def compile_cmd(cmd):
    r = run_capture(cmd)
    if r.returncode != 0:
        print("compile failed:", " ".join(map(str, cmd)))
        sys.stdout.write((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        raise SystemExit(1)


def expected_json(dataset, count, m):
    n = max(0, min(int(count), len(dataset)))
    items = []
    for d in dataset[:n]:
        rating = d.get("rating")
        o = {}
        o["active"] = bool(d.get("active", False))
        o["category"] = d.get("category", "")
        o["id"] = int(d.get("id", 0))
        o["name"] = d.get("name", "")
        o["price"] = int(d.get("price", 0))
        o["quantity"] = int(d.get("quantity", 0))
        if isinstance(rating, dict):
            o["rating"] = {
                "count": int(rating.get("count", 0)),
                "score": int(rating.get("score", 0)),
            }
        o["tags"] = list(d.get("tags", []))
        o["total"] = o["price"] * o["quantity"] * int(m)
        items.append(o)
    return json.dumps({"count": n, "items": items},
                      separators=(",", ":"), ensure_ascii=False).encode()


def build_driver(name, extra):
    out = BUILD / f"json_builder_bench_{name}"
    cmd = [CC, "-std=c11", "-O3", "-march=native", "-Wall", "-Wextra",
           "-Werror", f"-I{ROOT / 'include'}", str(SRC)] + extra
    if name == "anjson":
        cmd += ["-L", str(BUILD), "-lanjson",
                f"-Wl,-rpath,{BUILD}", "-lm"]
    cmd += ["-o", str(out)]
    compile_cmd(cmd)
    return out


def dump_output(exe, dataset, count, m, path):
    r = run_capture([str(exe), "--dump", str(dataset), str(count), str(m),
                     str(path)])
    if r.returncode != 0:
        sys.stdout.write(r.stderr.decode("utf-8", "replace")[:2000])
        raise SystemExit(f"dump failed: {exe} {count} {m}")
    lines = r.stdout.decode().strip().splitlines()
    if len(lines) != 1:
        raise SystemExit(f"unexpected dump output: {lines!r}")
    n_s, fnv_s = lines[0].split()
    data = path.read_bytes()
    if len(data) != int(n_s):
        raise SystemExit("dump length mismatch")
    return data, int(fnv_s, 16)


def run_timed(exe, dataset, count, m, iters, warm, rounds, pin):
    cmd = [str(exe), str(dataset), str(count), str(m), str(iters), str(warm),
           str(rounds)]
    if pin:
        cmd = [pin[0], "-c", pin[1]] + cmd
    r = run_capture(cmd)
    if r.returncode != 0:
        sys.stdout.write(r.stderr.decode("utf-8", "replace")[:2000])
        raise SystemExit(f"timed run failed: {' '.join(cmd)}")
    lines = [x for x in r.stdout.decode().splitlines() if x.strip()]
    if len(lines) != rounds + 1:
        raise SystemExit(f"expected {rounds + 1} lines, got {len(lines)}: {lines[:6]}")
    ns = [int(x) / iters for x in lines[:rounds]]
    n_s, fnv_s = lines[rounds].split()
    return ns, int(n_s), int(fnv_s, 16)


def ratio(num, den):
    if not num or not den or den == 0:
        return None
    return num / den


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dataset", default=None)
    ap.add_argument("--iters", type=int, default=2000)
    ap.add_argument("--warm", type=int, default=200)
    ap.add_argument("--rounds", type=int, default=5)
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--json-out", default=str(BUILD / "bench_json_builder.json"))
    args = ap.parse_args()

    BUILD.mkdir(parents=True, exist_ok=True)
    dataset_path = find_dataset(args.dataset)
    raw_dataset = dataset_path.read_bytes()
    dataset = json.loads(raw_dataset)
    ds_sha = hashlib.sha256(raw_dataset).hexdigest()
    pin = pick_cpu()
    load_start = load_avg()
    print(f"dataset: {dataset_path} ({len(raw_dataset)} bytes, sha256={ds_sha[:16]}...)")
    print(f"pinned CPU: {pin[1] if pin else 'unpinned'}")
    print(f"host load average at start: {load_start}")

    anjson_exe = build_driver("anjson", [])
    yy_src = find_yyjson_src()
    yyjson_exe = None
    if yy_src:
        yyjson_exe = build_driver(
            "yyjson", ["-DUSE_YYJSON", f"-I{yy_src}", str(yy_src / "yyjson.c")])
    else:
        print("yyjson source not found; reference column skipped")

    tmp = Path(tempfile.mkdtemp(prefix="anjson-json-builder-"))
    checks = {}
    pair_outputs = {}
    for (count, m) in DEFAULT_PAIRS:
        pair = f"{count},{m}"
        exp = expected_json(dataset, count, m)
        a_path = tmp / f"anjson_{count}_{m}.json"
        a_data, a_fnv = dump_output(anjson_exe, dataset_path, count, m, a_path)
        if a_data != exp:
            raise SystemExit(f"anjson output mismatch for ({count},{m}): "
                             f"{len(a_data)} vs expected {len(exp)}")
        sha = hashlib.sha256(a_data).hexdigest()
        info = {
            "count": count, "m": m, "bytes": len(a_data),
            "fnv1a64": f"{a_fnv:016x}", "sha256": sha,
        }
        if yyjson_exe:
            y_path = tmp / f"yyjson_{count}_{m}.json"
            y_data, y_fnv = dump_output(yyjson_exe, dataset_path, count, m, y_path)
            if y_data != a_data or y_fnv != a_fnv:
                raise SystemExit(f"anjson/yyjson output mismatch for ({count},{m})")
            if hashlib.sha256(y_data).hexdigest() != sha:
                raise SystemExit("sha256 mismatch")
            info["yyjson_bytes"] = len(y_data)
            info["yyjson_fnv1a64"] = f"{y_fnv:016x}"
        pair_outputs[pair] = (a_data, a_fnv, exp)
        checks[pair] = info

    order = ["anjson"] + (["yyjson"] if yyjson_exe else [])
    results = {}
    for (count, m) in DEFAULT_PAIRS:
        pair = f"{count},{m}"
        samples = {k: [] for k in order}
        final_checks = {k: None for k in order}
        for p in range(args.passes):
            run_order = order if p % 2 == 0 else list(reversed(order))
            for key in run_order:
                exe = anjson_exe if key == "anjson" else yyjson_exe
                ns, nbytes, fnv = run_timed(
                    exe, dataset_path, count, m, args.iters, args.warm,
                    args.rounds, pin)
                exp_data, exp_fnv, _ = pair_outputs[pair]
                if nbytes != len(exp_data) or fnv != exp_fnv:
                    raise SystemExit(
                        f"timed checksum mismatch {key} ({count},{m}): "
                        f"{nbytes}/{fnv:016x} vs {len(exp_data)}/{exp_fnv:016x}")
                final_checks[key] = (nbytes, f"{fnv:016x}")
                samples[key].extend(ns)
        row = {"count": count, "m": m, "bytes": len(pair_outputs[pair][0]),
               "sha256": checks[pair]["sha256"],
               "fnv1a64": checks[pair]["fnv1a64"],
               "output_identical": (not yyjson_exe) or
               checks[pair]["fnv1a64"] == checks[pair].get("yyjson_fnv1a64"),
               "results": {}}
        for key in order:
            vals = samples[key]
            row["results"][key] = {
                "min_ns_per_op": min(vals),
                "median_ns_per_op": statistics.median(vals),
                "n_samples": len(vals),
                "rounds_ns_per_op": vals,
                "final_bytes": final_checks[key][0],
                "final_fnv1a64": final_checks[key][1],
            }
        if yyjson_exe:
            a = row["results"]["anjson"]
            y = row["results"]["yyjson"]
            row["ratios"] = {
                "anjson_over_yyjson_min": ratio(a["min_ns_per_op"],
                                                y["min_ns_per_op"]),
                "anjson_over_yyjson_median": ratio(a["median_ns_per_op"],
                                                   y["median_ns_per_op"]),
            }
        results[pair] = row

    load_end = load_avg()
    print(f"\nhost load average at end: {load_end}")
    print(f"\n{'pair (count,m)':<15} {'bytes':>6} {'sha256':<12} "
          f"{'anjson min/med ns':>21} {'yyjson min/med ns':>21} {'ratio med':>10}")
    for (count, m) in DEFAULT_PAIRS:
        pair = f"{count},{m}"
        row = results[pair]
        a = row["results"]["anjson"]
        if yyjson_exe:
            y = row["results"]["yyjson"]
            r = row["ratios"]["anjson_over_yyjson_median"]
            print(f"({count},{m}){'':<7} {row['bytes']:>6} "
                  f"{row['sha256'][:12]} "
                  f"{a['min_ns_per_op']:>10.1f}/{a['median_ns_per_op']:<10.1f} "
                  f"{y['min_ns_per_op']:>10.1f}/{y['median_ns_per_op']:<10.1f} "
                  f"{r:>9.3f}x")
        else:
            print(f"({count},{m}){'':<7} {row['bytes']:>6} "
                  f"{row['sha256'][:12]} "
                  f"{a['min_ns_per_op']:>10.1f}/{a['median_ns_per_op']:<10.1f} "
                  f"{'skipped':>21} {'skipped':>10}")
    print("all outputs byte-identical to independent expected and each other")

    doc = {
        "method": {
            "pinned_cpu": pin[1] if pin else None,
            "passes": args.passes,
            "rounds_per_pass": args.rounds,
            "iters_per_round": args.iters,
            "warm_iterations": args.warm,
            "order": "alternating driver order per pass",
            "c_flags": f"{CC} -std=c11 -O3 -march=native",
            "anjson_workload": "parse dataset once; extract 50 item records via "
                               "anjson C API; per request reset+rebuild exact "
                               "libuvcpp build_json shape",
            "yyjson_workload": "yyjson 0.13.0 parse once; extract 50 item "
                               "records; per request yyjson_mut_doc_new + "
                               "yyjson_mut_* + yyjson_mut_write (default allocator)",
            "load_avg_start": load_start,
            "load_avg_end": load_end,
        },
        "dataset": {
            "bytes": len(raw_dataset),
            "sha256": ds_sha,
            "items": len(dataset),
        },
        "pairs": results,
    }
    out = Path(args.json_out)
    out.write_text(json.dumps(doc, indent=2) + "\n")
    print(f"wrote {out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}")
    shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
