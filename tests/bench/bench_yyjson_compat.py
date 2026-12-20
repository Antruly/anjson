#!/usr/bin/env python3
"""Compare the anjson yyjson-compatible subset against reference yyjson.

The same C source (tests/bench/cabi/yyjson_compat_query.c) uses only the
supported read/query subset and is compiled twice:
  * reference: system yyjson 0.13.0 sources (yyjson.c + yyjson.h)
  * compat:    compat/yyjson/yyjson.h + build/libanjson_yyjson.so

Workloads:
  w1: 34KB dense document parse + query
  w2: ~5MB mixed document parse + traversal/query

Both binaries must print identical ok counts and query checksums. Timing uses
3 alternating passes x 5 rounds after warmup, pinned to one CPU with taskset
when available, reporting min/median ns/op. Writes build/bench_yyjson_compat.json.
"""
import argparse
import json
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CABI = ROOT / "tests" / "bench" / "cabi"
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
BUILD = ROOT / "build"
BUILD.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT / "tests" / "bench"))
import bench_dom_parity as bdp  # noqa: E402

if not ANLANGC.exists():
    raise SystemExit(f"anlangc missing: {ANLANGC}; set ANLANGC or run make yyjson-compat")


def load_avg():
    try:
        a, b, c = os.getloadavg()
        return [round(a, 2), round(b, 2), round(c, 2)]
    except OSError:
        return None


def run_capture(cmd, env=None):
    return subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, env=env or ENV)


def compile_cmd(cmd, env=None):
    r = run_capture(cmd, env)
    if r.returncode != 0:
        print("compile failed:", " ".join(map(str, cmd)))
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        raise SystemExit(1)


def ensure_compat_lib():
    lib = BUILD / "libanjson_yyjson.so"
    if not lib.is_file():
        compile_cmd([
            str(ANLANGC), "build", "--shared",
            str(ROOT / "compat" / "yyjson" / "src" / "compat.anl"),
            "-o", str(lib),
        ])
    return lib


def run_timed(cmd, rounds, env, pin):
    full = list(cmd)
    if pin:
        full = [pin[0], "-c", pin[1]] + full
    r = run_capture(full, env)
    if r.returncode != 0:
        print("run failed:", " ".join(map(str, full)))
        print(r.stderr.decode("utf-8", "replace")[:3000])
        raise SystemExit(1)
    lines = [x for x in r.stdout.decode("utf-8", "replace").splitlines() if x.strip()]
    want = rounds + 2
    if len(lines) != want:
        raise SystemExit(f"unexpected output line count {len(lines)} != {want}: {lines[:8]}")
    ns = [int(x) for x in lines[:rounds]]
    checks = [int(x) for x in lines[rounds:]]
    return ns, checks


def ratio_pair(num, den):
    if num is None or den is None or den["min_ns_per_op"] == 0 or den["median_ns_per_op"] == 0:
        return None
    return {
        "min_ratio": num["min_ns_per_op"] / den["min_ns_per_op"],
        "median_ratio": num["median_ns_per_op"] / den["median_ns_per_op"],
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--iters-34k", type=int, default=1000)
    ap.add_argument("--warm-34k", type=int, default=50)
    ap.add_argument("--iters-5m", type=int, default=10)
    ap.add_argument("--warm-5m", type=int, default=2)
    ap.add_argument("--rounds", type=int, default=5)
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--json-out", default=str(BUILD / "bench_yyjson_compat.json"))
    args = ap.parse_args()
    args.passes = max(args.passes, 3)
    args.rounds = max(args.rounds, 5)

    load_start = load_avg()
    pin = bdp.pick_cpu()
    yy_src = bdp.find_yyjson_src()
    print(f"pinned CPU: {pin[1] if pin else 'unpinned'}")
    if load_start:
        print(f"host load average at start: {load_start}")
    if not yy_src:
        print("yyjson source not found; reference yyjson column skipped")

    lib = ensure_compat_lib()
    clang = os.environ.get("ANLANG_CLANG", "clang")
    tmp = Path(tempfile.mkdtemp(prefix="anljsonyycompat-"))

    d34 = bdp.make_doc_34k()
    p34 = tmp / "doc_34k.json"
    p34.write_bytes(d34)
    d5 = bdp.make_doc_5mb()
    p5 = tmp / "doc_5m.json"
    p5.write_bytes(d5)
    print(f"inputs: 34k={len(d34)} bytes, 5m={len(d5)} bytes")
    print(f"compat library: {lib.relative_to(ROOT)}")

    src = CABI / "yyjson_compat_query.c"
    bins = {}
    compat_exe = tmp / "yyjson_compat_query_anjson"
    compile_cmd([
        clang, "-std=c11", "-O3", "-march=native",
        f"-I{ROOT / 'compat' / 'yyjson'}", str(src),
        "-L", str(BUILD), "-lanjson_yyjson",
        f"-Wl,-rpath,{BUILD}", "-o", str(compat_exe),
    ])
    bins["compat"] = ("anjson yyjson-compat", compat_exe)

    if yy_src:
        yyjson_o = tmp / "yyjson.o"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
            "-c", str(yy_src / "yyjson.c"), "-o", str(yyjson_o),
        ])
        ref_exe = tmp / "yyjson_compat_query_ref"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
            str(src), str(yyjson_o), "-o", str(ref_exe),
        ])
        bins["yyjson"] = ("yyjson 0.13.0 reference", ref_exe)

    order = [k for k in ("yyjson", "compat") if k in bins]
    if len(order) != 2:
        print("reference yyjson missing; compatibility parity cannot be verified")
        shutil.rmtree(tmp, ignore_errors=True)
        return 1

    run_env = dict(ENV)
    ld = str(BUILD)
    if run_env.get("LD_LIBRARY_PATH"):
        ld = ld + ":" + run_env["LD_LIBRARY_PATH"]
    run_env["LD_LIBRARY_PATH"] = ld

    workloads = {
        "w1": {
            "label": "W1 34KB parse + query",
            "path": p34, "bytes": len(d34),
            "iters": args.iters_34k, "warm": args.warm_34k,
        },
        "w2": {
            "label": "W2 5MB parse + traverse/query",
            "path": p5, "bytes": len(d5),
            "iters": args.iters_5m, "warm": args.warm_5m,
        },
    }

    results = {
        "method": {
            "pinned_cpu": pin[1] if pin else None,
            "passes": args.passes,
            "rounds_per_pass": args.rounds,
            "order": "alternating config order per pass",
            "c_flags": "-std=c11 -O3 -march=native",
            "compat_lib_flags": "anlangc build --shared (default baseline profile)",
            "warm_34k": args.warm_34k, "warm_5m": args.warm_5m,
            "load_avg_start": load_start,
            "load_avg_end": None,
            "yyjson_src": str(yy_src),
        },
        "inputs": {
            "34k": {"bytes": len(d34)},
            "5m": {"bytes": len(d5)},
        },
        "workloads": {},
        "results": {},
        "derived": {},
    }

    for wkey, winfo in workloads.items():
        iters = winfo["iters"]
        warm = winfo["warm"]
        samples = {k: [] for k in order}
        checksums = {k: None for k in order}
        for pass_idx in range(args.passes):
            cfg_order = order if pass_idx % 2 == 0 else list(reversed(order))
            for key in cfg_order:
                _, exe = bins[key]
                ns, checks = run_timed(
                    [str(exe), wkey, str(winfo["path"]), str(iters),
                     str(warm), str(args.rounds)], args.rounds, run_env, pin)
                got = (checks[0], checks[1])
                if checks[0] != iters:
                    raise SystemExit(
                        f"ok count mismatch {wkey}/{key} pass {pass_idx}: "
                        f"got {checks[0]}, expected {iters}")
                if checksums[key] is not None and checksums[key] != got:
                    raise SystemExit(
                        f"checksum changed {wkey}/{key} pass {pass_idx}: "
                        f"{got} vs {checksums[key]}")
                checksums[key] = got
                samples[key].extend(ns)
        if checksums["yyjson"] != checksums["compat"]:
            raise SystemExit(
                f"query checksum mismatch {wkey}: yyjson={checksums['yyjson']} "
                f"compat={checksums['compat']}")

        for key in order:
            vals = [n / iters for n in samples[key]]
            results["results"].setdefault(wkey, {})[key] = {
                "label": bins[key][0],
                "min_ns_per_op": min(vals),
                "median_ns_per_op": statistics.median(vals),
                "ok": checksums[key][0],
                "checksum": checksums[key][1],
                "rounds_ns": samples[key],
                "n_samples": len(vals),
            }
        yy = results["results"][wkey]["yyjson"]
        cp = results["results"][wkey]["compat"]
        results["derived"][wkey] = {"compat_over_yyjson": ratio_pair(cp, yy)}
        print(f"\n== {winfo['label']} (bytes={winfo['bytes']}, iters={iters}, "
              f"{args.passes} passes x {args.rounds} rounds) ==")
        print(f"{'configuration':<28} {'min ns/op':>13} {'median ns/op':>14} "
              f"{'checksum':>22}")
        for key in order:
            row = results["results"][wkey][key]
            print(f"{row['label']:<28} {row['min_ns_per_op']:13.2f} "
                  f"{row['median_ns_per_op']:14.2f} "
                  f"{row['ok']}/{row['checksum']:>20}")
        ratio = results["derived"][wkey]["compat_over_yyjson"]
        print(f"  compat / yyjson: min {ratio['min_ratio']:.3f}x  "
              f"median {ratio['median_ratio']:.3f}x  (checksums identical)")
        results["workloads"][wkey] = {
            "label": winfo["label"], "bytes": winfo["bytes"],
            "iters": iters, "warm": warm, "checksum": checksums["yyjson"][1],
        }

    results["method"]["load_avg_end"] = load_avg()
    if results["method"]["load_avg_end"]:
        print(f"\nhost load average at end: {results['method']['load_avg_end']}")

    out = Path(args.json_out)
    out.write_text(json.dumps(results, indent=2, sort_keys=False) + "\n")
    print(f"wrote {out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}")
    shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
