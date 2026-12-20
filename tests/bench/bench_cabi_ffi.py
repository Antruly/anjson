#!/usr/bin/env python3
"""C ABI / FFI overhead benchmark: AnLang <-> C calling anjson and yyjson.

Same fixtures and workloads are measured across:
  1. C -> anjson C API (build/libanjson.so)
  2. AnLang -> anjson C API via .anlbind + call.extern (ffi-emit-llvm)
  3. C -> yyjson native inline API (when yyjson sources are available)
  4. AnLang -> yyjson via a thin C bridge + .anlbind (ffi-emit-llvm)
  + C -> yyjson bridge (same bridge functions called directly from C)
  + AnLang -> anjson module directly (reference column, no C ABI)

Workloads (identical checksums across every config, checked per run):
  w1: 34KB dense document parse + free
  w2: 34KB dense document parse + 10 /-path queries + free
  w3: ~5MB mixed document parse + free

Timing protocol follows the repository benchmarks: pinned to one CPU with
taskset when available, 3 alternating passes of 5 timed rounds after warmup,
reporting min and median ns/op (elapsed ns / iterations). Host load average
is recorded before/after because the measurement host has background load.
Writes build/bench_cabi_ffi.json.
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
    raise SystemExit(f"anlangc missing: {ANLANGC}; set ANLANGC or run make test")

W2_SUM_PER_ITER = 949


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


def ensure_libanjson():
    lib = BUILD / "libanjson.so"
    if not lib.is_file():
        compile_cmd([str(ANLANGC), "build", "--shared",
                     str(ROOT / "src" / "capi.anl"), "-o", str(lib)])
    return lib


def runtime_archive():
    candidates = [
        ANLANGC.parent / "libanlangrt.a",
        BUILD / "libanlangrt.a",
    ]
    for p in candidates:
        if p.is_file():
            return p
    raise SystemExit("libanlangrt.a not found next to anlangc")


def run_timed(cmd, rounds, checksum_lines, env, pin):
    full = list(cmd)
    if pin:
        full = [pin[0], "-c", pin[1]] + full
    r = run_capture(full, env)
    if r.returncode != 0:
        print("run failed:", " ".join(map(str, full)))
        print(r.stderr.decode("utf-8", "replace")[:3000])
        raise SystemExit(1)
    lines = [x for x in r.stdout.decode("utf-8", "replace").splitlines() if x.strip()]
    want = rounds + checksum_lines
    if len(lines) != want:
        raise SystemExit(f"unexpected output line count {len(lines)} != {want}: {lines[:8]}")
    ns = [int(x) for x in lines[:rounds]]
    checks = [int(x) for x in lines[rounds:]]
    return ns, checks


def ratio_pair(num, den):
    if num is None or den is None or den == 0:
        return None
    return {
        "min_ratio": num["min_ns_per_op"] / den["min_ns_per_op"],
        "median_ratio": num["median_ns_per_op"] / den["median_ns_per_op"],
    }


def print_ratio(name, r):
    if r is None:
        print(f"  {name:<64} skipped")
        return
    print(f"  {name:<64} {r['min_ratio']:7.3f}x  {r['median_ratio']:7.3f}x")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--iters-34k", type=int, default=1000)
    ap.add_argument("--warm-34k", type=int, default=50)
    ap.add_argument("--iters-5m", type=int, default=10)
    ap.add_argument("--warm-5m", type=int, default=2)
    ap.add_argument("--rounds", type=int, default=5)
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--json-out", default=str(BUILD / "bench_cabi_ffi.json"))
    args = ap.parse_args()
    if args.passes < 3 or args.rounds < 5:
        print("note: protocol uses >=3 passes x >=5 rounds; overriding minimum",
              file=sys.stderr)
        args.passes = max(args.passes, 3)
        args.rounds = max(args.rounds, 5)

    load_start = load_avg()
    tmp = Path(tempfile.mkdtemp(prefix="anljsoncabi-"))
    pin = bdp.pick_cpu()
    print(f"pinned CPU: {pin[1] if pin else 'unpinned'}")
    if load_start:
        print(f"host load average at start: {load_start}")

    libanjson = ensure_libanjson()
    rt = runtime_archive()
    clang = os.environ.get("ANLANG_CLANG", "clang")
    yy_src = bdp.find_yyjson_src()
    if not yy_src:
        print("yyjson source not found; C/AnLang yyjson columns skipped")

    # Inputs
    d34 = bdp.make_doc_34k()
    p34 = tmp / "doc_34k.json"
    p34.write_bytes(d34)
    d5 = bdp.make_doc_5mb()
    p5 = tmp / "doc_5m.json"
    p5.write_bytes(d5)
    print(f"inputs: 34k={len(d34)} bytes, 5m={len(d5)} bytes")
    print(f"libanjson: {libanjson.relative_to(ROOT)}")

    abi = CABI / "x86_64-linux.anlabi"

    # ---- Build all binaries into the temporary directory ----
    bins = {}

    c_anjson = tmp / "c_anjson"
    compile_cmd([
        clang, "-std=c11", "-O3", "-march=native", f"-I{ROOT / 'include'}",
        str(CABI / "c_anjson.c"), "-L", str(BUILD), "-lanjson", "-lm",
        "-o", str(c_anjson),
    ])
    bins["c_anjson"] = ("C -> anjson C API", c_anjson)

    anl_anjson = tmp / "anl_anjson_ffi"
    ll = tmp / "anl_anjson_ffi.ll"
    compile_cmd([
        str(ANLANGC), "ffi-emit-llvm", str(abi),
        str(CABI / "anjson.anlbind"), str(CABI / "anl_anjson_ffi.anl"),
        str(ll),
    ])
    compile_cmd([
        clang, "-O2", "-march=native", "-x", "ir", str(ll), "-x", "none",
        str(rt), "-L", str(BUILD), "-lanjson", "-lz", "-ldl", "-lm",
        "-lpthread", "-o", str(anl_anjson),
    ])
    bins["anl_anjson_ffi"] = ("AnLang -> anjson C API (FFI)", anl_anjson)

    anl_direct = tmp / "anl_anjson_direct"
    compile_cmd([
        str(ANLANGC), "build", str(CABI / "anl_anjson_direct.anl"),
        "-o", str(anl_direct), "--cpu", "native",
    ])
    bins["anl_anjson_direct"] = ("AnLang -> anjson direct", anl_direct)

    if yy_src:
        yyjson_o = tmp / "yyjson.o"
        bridge_o = tmp / "yyjson_bridge.o"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
            "-c", str(yy_src / "yyjson.c"), "-o", str(yyjson_o),
        ])
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
            f"-I{CABI}", "-c", str(CABI / "yyjson_bridge.c"),
            "-o", str(bridge_o),
        ])
        c_yy = tmp / "c_yyjson"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
            str(CABI / "c_yyjson.c"), str(yyjson_o), "-o", str(c_yy),
        ])
        bins["c_yyjson"] = ("C -> yyjson native", c_yy)
        c_yyb = tmp / "c_yyjson_bridge"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", f"-I{yy_src}",
            f"-I{CABI}", str(CABI / "c_yyjson_bridge.c"), str(bridge_o),
            str(yyjson_o), "-o", str(c_yyb),
        ])
        bins["c_yyjson_bridge"] = ("C -> yyjson bridge", c_yyb)
        anl_yy = tmp / "anl_yyjson_ffi"
        ll_yy = tmp / "anl_yyjson_ffi.ll"
        compile_cmd([
            str(ANLANGC), "ffi-emit-llvm", str(abi),
            str(CABI / "yyjson_bridge.anlbind"),
            str(CABI / "anl_yyjson_ffi.anl"), str(ll_yy),
        ])
        compile_cmd([
            clang, "-O2", "-march=native", "-x", "ir", str(ll_yy), "-x", "none",
            str(bridge_o), str(yyjson_o), str(rt), "-lz", "-ldl", "-lm",
            "-lpthread", "-o", str(anl_yy),
        ])
        bins["anl_yyjson_ffi"] = ("AnLang -> yyjson bridge (FFI)", anl_yy)

    config_order = [
        "c_anjson", "c_yyjson", "c_yyjson_bridge",
        "anl_anjson_ffi", "anl_yyjson_ffi", "anl_anjson_direct",
    ]
    configs = [(k, bins[k][0], bins[k][1]) for k in config_order if k in bins]

    run_env = dict(ENV)
    ld = str(BUILD)
    if run_env.get("LD_LIBRARY_PATH"):
        ld = ld + ":" + run_env["LD_LIBRARY_PATH"]
    run_env["LD_LIBRARY_PATH"] = ld

    workloads = {
        "w1": {
            "label": "W1 34KB parse + free",
            "path": p34, "bytes": len(d34),
            "iters": args.iters_34k, "warm": args.warm_34k,
        },
        "w2": {
            "label": "W2 34KB parse + 10 path queries + free",
            "path": p34, "bytes": len(d34),
            "iters": args.iters_34k, "warm": args.warm_34k,
        },
        "w3": {
            "label": "W3 5MB parse + free",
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
            "anlang_ffi_clang_flags": "-O2 -march=native (ffi-emit-llvm IR)",
            "anlang_direct_flags": "anlangc build --cpu native (default -O2)",
            "c_flags": "-O3 -march=native",
            "warm_34k": args.warm_34k, "warm_5m": args.warm_5m,
            "load_avg_start": load_start,
            "load_avg_end": None,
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
        expected_ok = iters
        expected_chk = iters if wkey != "w2" else iters * W2_SUM_PER_ITER
        samples = {k: [] for k, _, _ in configs}
        checksums = {k: None for k, _, _ in configs}

        for pass_idx in range(args.passes):
            order = configs if pass_idx % 2 == 0 else list(reversed(configs))
            for key, label, exe in order:
                ns, checks = run_timed(
                    [str(exe), wkey, str(winfo["path"]), str(iters),
                     str(warm), str(args.rounds)],
                    args.rounds, 2, run_env, pin)
                got = (checks[0], checks[1])
                if got != (expected_ok, expected_chk):
                    raise SystemExit(
                        f"checksum mismatch {wkey}/{key} pass {pass_idx}: "
                        f"got {got}, expected {(expected_ok, expected_chk)}")
                if checksums[key] is not None and checksums[key] != got:
                    raise SystemExit(
                        f"checksum changed {wkey}/{key} pass {pass_idx}: "
                        f"{got} vs {checksums[key]}")
                checksums[key] = got
                samples[key].extend(ns)

        for key in samples:
            vals = [n / iters for n in samples[key]]
            if not vals:
                continue
            results["results"].setdefault(wkey, {})[key] = {
                "label": bins[key][0],
                "min_ns_per_op": min(vals),
                "median_ns_per_op": statistics.median(vals),
                "checksum_ok": checksums[key][0],
                "checksum_query": checksums[key][1],
                "rounds_ns": samples[key],
                "n_samples": len(vals),
            }
        print(f"\n== {winfo['label']} (bytes={winfo['bytes']}, iters={iters}, "
              f"{args.passes} passes x {args.rounds} rounds) ==")
        print(f"{'configuration':<34} {'min ns/op':>13} {'median ns/op':>14} "
              f"{'checksum ok/chk':>20}")
        for key, _, _ in configs:
            row = results["results"][wkey][key]
            print(f"{row['label']:<34} {row['min_ns_per_op']:13.2f} "
                  f"{row['median_ns_per_op']:14.2f} "
                  f"{str(row['checksum_ok']) + '/' + str(row['checksum_query']):>20}")
        results["workloads"][wkey] = {
            "label": winfo["label"], "bytes": winfo["bytes"],
            "iters": iters, "warm": warm,
            "checksum_ok": expected_ok, "checksum_query": expected_chk,
        }

    # Derived ratios
    print("\n== Derived ratios (ratio = numerator / denominator) ==")
    print(f"  {'ratio':<64} {'min x':>9} {'median x':>9}")
    for wkey in workloads:
        r = results["results"][wkey]
        def get(k):
            return r.get(k)
        derived = {
            "ffi_overhead_anjson": ratio_pair(get("anl_anjson_ffi"), get("c_anjson")),
            "ffi_overhead_yyjson_bridge": ratio_pair(get("anl_yyjson_ffi"), get("c_yyjson_bridge")),
            "yyjson_bridge_overhead": ratio_pair(get("c_yyjson_bridge"), get("c_yyjson")),
            "anlang_yyjson_vs_native": ratio_pair(get("anl_yyjson_ffi"), get("c_yyjson")),
            "c_anjson_vs_c_yyjson": ratio_pair(get("c_anjson"), get("c_yyjson")),
            "anlang_anjson_vs_anlang_yyjson": ratio_pair(get("anl_anjson_ffi"), get("anl_yyjson_ffi")),
            "anjson_c_abi_vs_direct": ratio_pair(get("anl_anjson_ffi"), get("anl_anjson_direct")),
            "anlang_direct_vs_c_yyjson": ratio_pair(get("anl_anjson_direct"), get("c_yyjson")),
        }
        results["derived"][wkey] = derived
        print(f"  -- {wkey} --")
        for name, pair in derived.items():
            print_ratio(name, pair)

    results["method"]["load_avg_end"] = load_avg()
    if results["method"]["load_avg_end"]:
        print(f"\nhost load average at end: {results['method']['load_avg_end']}")

    out = Path(args.json_out)
    out.write_text(json.dumps(results, indent=2, sort_keys=False) + "\n")
    print(f"wrote {out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}")
    shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
