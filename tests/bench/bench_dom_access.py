#!/usr/bin/env python3
"""DOM access benchmark: anjson C ABI vs yyjson 0.13.0 on five corpora.

Same C harness (tests/bench/cabi/dom_access_bench.c) is compiled twice:
  * anjson: -DUSE_ANJSON, linked against build/libanjson.so
  * yyjson: linked with yyjson.c from the reference sources

Workloads per corpus (same path/access sets and checksums for both):
  ptr : anjson_ptr_get vs yyjson_ptr_getn over a fixed 20-50 path set
        (nested/array/escaped-syntax/miss paths)
  obj : full-document traversal counting/hashing every object entry via
        anjson_obj_iter vs yyjson_obj_iter
  arr : full-document traversal counting/hashing every array element via
        anjson_arr_iter vs yyjson_arr_iter
  acc : typed access mix (doc_root + obj_get/arr_get chain + typed getters),
        repeated on the same fixed fields (object/array lookup caches warm)

Protocol: pinned to one CPU with taskset when available, warmup per mode, then
3 alternating passes x 15 rounds (default), reporting min/median ns per unit
and anjson/yyjson ratios. Host load average before/after and raw round
samples are written to build/bench_dom_access.json.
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
BUILD = ROOT / "build"
CABI = ROOT / "tests" / "bench" / "cabi"
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
sys.path.insert(0, str(ROOT / "tests" / "bench"))
import bench_dom_parity as bdp  # noqa: E402
import bench_corpora as bc  # noqa: E402

TARGET = 0.769


def load_avg():
    try:
        a, b, c = os.getloadavg()
        return [round(a, 2), round(b, 2), round(c, 2)]
    except OSError:
        return None


def run_capture(cmd, env=None):
    return subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, env=env or ENV)


def compile_cmd(cmd):
    r = run_capture(cmd)
    if r.returncode != 0:
        print("compile failed:", " ".join(map(str, cmd)))
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        raise SystemExit(1)


def ptr_escape(token: bytes) -> bytes:
    return token.replace(b"~", b"~0").replace(b"/", b"~1")


def gen_paths(obj, limit=34):
    paths = []
    seen = set()

    def add(p):
        if p not in seen and len(paths) < limit:
            seen.add(p)
            paths.append(p)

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
    }[cid]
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
    # Repeat the first hot field so repeated same-field lookups dominate too.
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
    anl_exe = tmp / "dom_bench_anjson"
    compile_cmd([
        os.environ.get("ANLANG_CLANG", "clang"), "-std=c11", "-O3",
        "-march=native", "-DUSE_ANJSON", f"-I{ROOT / 'include'}",
        str(CABI / "dom_access_bench.c"), "-L", str(BUILD), "-lanjson",
        f"-Wl,-rpath,{BUILD}", "-lm", "-o", str(anl_exe),
    ])
    yy_exe = tmp / "dom_bench_yyjson"
    compile_cmd([
        os.environ.get("ANLANG_CLANG", "clang"), "-std=c11", "-O3",
        "-march=native", f"-I{yy_src}", str(CABI / "dom_access_bench.c"),
        str(yy_src / "yyjson.c"), "-lm", "-o", str(yy_exe),
    ])
    return anl_exe, yy_exe


def parse_output(stdout, rounds):
    lines = [ln for ln in stdout.decode("utf-8", "replace").splitlines() if ln.strip()]
    if len(lines) != 4 * rounds:
        raise SystemExit(f"unexpected bench output lines {len(lines)} != {4*rounds}: {lines[:8]}")
    out = {}
    for ln in lines:
        mode, ns, chk = ln.split()
        out.setdefault(mode, []).append((int(ns), int(chk)))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--rounds", type=int, default=15)
    ap.add_argument("--json-out", default=str(BUILD / "bench_dom_access.json"))
    ap.add_argument("--ptr-scale", type=float, default=1.0)
    ap.add_argument("--iter-scale", type=float, default=1.0)
    ap.add_argument("--acc-scale", type=float, default=1.0)
    args = ap.parse_args()
    args.passes = max(3, args.passes)
    args.rounds = max(1, args.rounds)

    load_start = load_avg()
    pin = bdp.pick_cpu()
    print(f"pinned CPU: {pin[1] if pin else 'unpinned'}")
    if load_start:
        print(f"host load average at start: {load_start}")
    yy_src = bdp.find_yyjson_src() or bc.find_yyjson_src()
    if not yy_src:
        print("yyjson source not found; benchmark skipped")
        return 1
    check_lib()
    tmp = Path(tempfile.mkdtemp(prefix="anljsondomaccess-"))
    anl_exe, yy_exe = compile_bins(tmp, yy_src)

    # Standard corpora + generated 34k/5m reference fixtures.
    corpora_dir = bc.find_corpora_dir()
    specs = []
    for item in bc.STANDARD_CORPORA:
        p = corpora_dir / item["file"]
        if not p.is_file():
            raise SystemExit(f"missing standard corpus {p}; set JSON_CORPORA_DIR")
        specs.append((item["id"], p))
    p34 = tmp / "doc_34k.json"
    p34.write_bytes(bdp.make_doc_34k())
    p5 = tmp / "doc_5m.json"
    p5.write_bytes(bdp.make_doc_5mb())
    specs += [("34k", p34), ("5m", p5)]

    results = {
        "method": {
            "pinned_cpu": pin[1] if pin else None,
            "passes": args.passes,
            "rounds_per_pass": args.rounds,
            "order": "alternating anjson/yyjson per pass",
            "c_flags": "-std=c11 -O3 -march=native",
            "libanjson": "anlangc build --shared src/capi.anl (default profile)",
            "target_ratio": TARGET,
            "load_avg_start": load_start,
            "load_avg_end": None,
            "yyjson_src": str(yy_src),
        },
        "inputs": {},
        "results": {},
        "derived": {},
    }

    for cid, cpath in specs:
        raw = cpath.read_bytes()
        obj = json.loads(raw.decode("utf-8"))
        paths = gen_paths(obj)
        misses = corpus_misses(cid)
        paths = paths + misses
        if len(paths) > 50:
            paths = paths[:44] + misses
        paths_file = tmp / f"paths_{cid}.hex"
        paths_file.write_text("\n".join(p.hex() for p in paths) + "\n", encoding="ascii")
        ops = hot_ops(cid, obj) or gen_ops(obj)
        ops_file = tmp / f"ops_{cid}.txt"
        ops_file.write_text("\n".join(
            " ".join([k] + steps) for k, steps in ops) + "\n", encoding="ascii")
        nodes = count_nodes(obj, cap=200000)
        ptr_iters = max(500, int(300000 / max(1, len(paths)) * args.ptr_scale))
        iter_iters = max(5, int(2000000 / max(1, nodes) * args.iter_scale))
        acc_iters = max(1000, int(30000 * args.acc_scale))
        if cid == "5m":
            iter_iters = max(2, int(1000000 / max(1, nodes) * args.iter_scale))
        iters = {"ptr": ptr_iters, "obj": iter_iters, "arr": iter_iters,
                 "acc": acc_iters}
        results["inputs"][cid] = {
            "bytes": len(raw), "paths": len(paths), "ops": len(ops),
            "est_nodes": nodes, "iters": iters,
        }
        print(f"corpus {cid}: {len(raw)} bytes, {len(paths)} paths, {len(ops)} ops, "
              f"iters={iters}")

        samples = {"anjson": {m: [] for m in ("ptr", "obj", "arr", "acc")},
                   "yyjson": {m: [] for m in ("ptr", "obj", "arr", "acc")}}
        checks = {"anjson": {}, "yyjson": {}}
        for p in range(args.passes):
            order = [("anjson", anl_exe), ("yyjson", yy_exe)]
            if p % 2 == 1:
                order.reverse()
            for key, exe in order:
                cmd = [str(exe), str(cpath), str(paths_file), str(ops_file),
                       str(ptr_iters), str(iter_iters), str(acc_iters), "3",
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
                    samples[key][mode].extend(ns for ns, _ in vals)
            # compare checksums between backends after each pass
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
            for key in ("anjson", "yyjson"):
                vals = [ns / units for ns in samples[key][mode]]
                entry[key] = {
                    "min_ns": min(vals),
                    "median_ns": statistics.median(vals),
                    "rounds_ns_raw": samples[key][mode],
                }
            entry["min_ratio"] = entry["anjson"]["min_ns"] / entry["yyjson"]["min_ns"]
            entry["median_ratio"] = entry["anjson"]["median_ns"] / entry["yyjson"]["median_ns"]
            entry["pass_min"] = entry["min_ratio"] <= TARGET
            entry["pass_median"] = entry["median_ratio"] <= TARGET
            results["results"].setdefault(cid, {})[mode] = entry

    results["method"]["load_avg_end"] = load_avg()

    print("\n== DOM access benchmark (ns per unit; lower is faster) ==")
    print(f"{'corpus':<8} {'mode':<4} {'anjson min/med':>20} {'yyjson min/med':>20} "
          f"{'ratio min/med':>16} {'pass':>6}")
    for cid in [s[0] for s in specs]:
        for mode in ("ptr", "obj", "arr", "acc"):
            e = results["results"][cid][mode]
            ok = (e["min_ratio"] <= TARGET and e["median_ratio"] <= TARGET)
            print(f"{cid:<8} {mode:<4} "
                  f"{e['anjson']['min_ns']:9.2f}/{e['anjson']['median_ns']:<9.2f} "
                  f"{e['yyjson']['min_ns']:9.2f}/{e['yyjson']['median_ns']:<9.2f} "
                  f"{e['min_ratio']:7.3f}/{e['median_ratio']:<7.3f} "
                  f"{'PASS' if ok else 'FAIL':>6}")
    worst = max((e["median_ratio"], cid, mode)
                for cid in results["results"]
                for mode, e in results["results"][cid].items())
    print(f"\nworst median ratio: {worst[0]:.3f}x at {worst[1]}/{worst[2]} (target <= {TARGET}x)")
    all_pass = all(e["median_ratio"] <= TARGET and e["min_ratio"] <= TARGET
                   for cid in results["results"]
                   for e in results["results"][cid].values())
    print(f"all 20 cells <= {TARGET}x (min and median): {'YES' if all_pass else 'NO'}")
    results["derived"] = {"worst_median_ratio": worst[0],
                          "worst_cell": [worst[1], worst[2]],
                          "all_le_target": all_pass}
    Path(args.json_out).write_text(json.dumps(results, indent=2), encoding="utf-8")
    print(f"wrote {args.json_out}")
    return 0 if all_pass else 1


if __name__ == "__main__":
    sys.exit(main())
