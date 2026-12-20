#!/usr/bin/env python3
"""JSONTestSuite conformance smoke test and deep-nesting checks.

Runs the full nst/JSONTestSuite test_parsing corpus through the anjson C ABI:
  - y_*.json must be accepted by validate and parse (and free cleanly),
  - n_*.json must be rejected by validate and parse with a reasonable error
    offset,
  - i_*.json borderline cases are recorded and compared with yyjson 0.13.0
    default flags.
The compiled native AnLang module is also evaluated on every file and compared
with the C ABI results (validate offset, parse success, root type/root length,
parse error offset).

Deep nesting (10k/100k levels, arrays and objects) is checked through the
C ABI under a 60 s timeout, plus the native AnLang module; yyjson 0.13.0
default depth behavior (compile-time YYJSON_READER_DEPTH_LIMIT=0) and an
explicit depth-limited build (YYJSON_READER_DEPTH_LIMIT=1024) are recorded for
comparison.

Corpus lookup: $JSON_TEST_SUITE_DIR, defaulting to
~/projects/anjson-refs/JSONTestSuite-master/test_parsing. If the directory is
absent the script prints a skip and exits 0; fetch it from
https://github.com/nst/JSONTestSuite (test_parsing/). Nothing from the suite is
committed to this repository.

yyjson sources are optional; when absent the yyjson columns are reported as
skipped. Writes build/json_testsuite_smoke.json.
"""
import argparse
import ctypes
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
CORR = ROOT / "tests" / "correctness"
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
LIB = BUILD / "libanjson.so"

c_i64 = ctypes.c_int64
c_u64 = ctypes.c_uint64
c_u32 = ctypes.c_uint32
c_size = ctypes.c_size_t
c_voidp = ctypes.c_void_p
c_size_p = ctypes.POINTER(c_size)


def find_test_suite_dir():
    cands = []
    env = os.environ.get("JSON_TEST_SUITE_DIR")
    if env:
        cands.append(Path(env).expanduser())
    cands.append(Path.home() / "projects" / "anjson-refs" / "JSONTestSuite-master" / "test_parsing")
    for d in cands:
        if d.is_dir():
            return d
    return None


def find_yyjson_src():
    cands = []
    jl = os.environ.get("JSON_LIBS_DIR")
    if jl:
        cands.append(Path(jl).expanduser() / "yyjson" / "src")
    else:
        cands.append(Path.home() / "projects" / "anjson-refs" / "yyjson" / "src")
    cands.append(BUILD / "jsonlibs" / "yyjson" / "src")
    cands.append(ROOT / "third_party" / "yyjson")
    for d in cands:
        if (d / "yyjson.c").is_file() and (d / "yyjson.h").is_file():
            return d
    return None


def compile_cmd(cmd, env=None):
    r = subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=env or ENV)
    if r.returncode != 0:
        print("compile failed:", " ".join(map(str, cmd)))
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        raise SystemExit(1)


def run_with_peak(cmd, timeout):
    """Run cmd under /usr/bin/time -v when available to get a clean child
    ru_maxrss (py subprocess may inherit the parent's high-water RSS)."""
    time_bin = Path("/usr/bin/time")
    if time_bin.is_file():
        full = [str(time_bin), "-v"] + list(cmd)
        r = subprocess.run(full, cwd=str(ROOT), stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, env=ENV, timeout=timeout)
        peak_kb = None
        for ln in r.stderr.decode("utf-8", "replace").splitlines():
            if "Maximum resident set size" in ln and ":" in ln:
                try:
                    peak_kb = int(ln.rsplit(":", 1)[1].strip())
                except ValueError:
                    pass
        return r.returncode, r.stdout, r.stderr, peak_kb
    r = subprocess.run(list(cmd), cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=ENV, timeout=timeout)
    return r.returncode, r.stdout, r.stderr, None


def arr(data: bytes):
    a = (ctypes.c_ubyte * max(1, len(data)))()
    if data:
        ctypes.memmove(a, data, len(data))
    return a


def load_lib():
    lib = ctypes.CDLL(str(LIB))
    lib.anjson_parse.argtypes = [c_voidp, c_size, c_size_p]
    lib.anjson_parse.restype = c_i64
    lib.anjson_free.argtypes = [c_i64]
    lib.anjson_free.restype = None
    lib.anjson_type.argtypes = [c_i64]
    lib.anjson_type.restype = c_u32
    lib.anjson_path_len.argtypes = [c_i64, c_voidp, c_size]
    lib.anjson_path_len.restype = c_i64
    lib.anjson_validate.argtypes = [c_voidp, c_size, c_size_p]
    lib.anjson_validate.restype = c_i64
    return lib


def eval_capi(lib, data: bytes):
    if len(data) == 0:
        buf = (ctypes.c_ubyte * 1)()
    else:
        buf = arr(data)
    voff = c_size(0)
    vo = int(lib.anjson_validate(buf, len(data), ctypes.byref(voff)))
    poff = c_size(0)
    h = int(lib.anjson_parse(buf, len(data), ctypes.byref(poff)))
    ok = h > 0
    typ = 0
    root_len = -1
    if ok:
        typ = int(lib.anjson_type(h))
        empty = (ctypes.c_ubyte * 1)()
        root_len = int(lib.anjson_path_len(h, empty, 0))
        lib.anjson_free(h)
    return {
        "validate": vo,
        "validate_offset": int(voff.value),
        "parse_ok": ok,
        "parse_error_offset": int(poff.value),
        "type": typ,
        "root_len": root_len,
    }


def run_anl_eval(tmp, files):
    exe = tmp / "anl_eval"
    compile_cmd([
        str(ANLANGC), "build", str(CORR / "anl_eval.anl"),
        "-o", str(exe), "--cpu", "native",
    ])
    r = subprocess.run([str(exe)] + [str(f) for f in files], cwd=str(ROOT),
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       env=ENV, timeout=180)
    if r.returncode != 0:
        print(r.stderr.decode("utf-8", "replace")[:2000])
        raise SystemExit("anl_eval failed")
    vals = [int(x) for x in r.stdout.decode().split()]
    if len(vals) != len(files) * 5:
        raise SystemExit(f"anl_eval unexpected output count {len(vals)} != {len(files)*5}")
    out = []
    for i in range(len(files)):
        vo, pok, typ, rlen, perr = vals[i * 5:(i + 1) * 5]
        out.append({
            "validate": vo,
            "parse_ok": bool(pok),
            "type": typ,
            "root_len": rlen,
            "parse_error_offset": perr,
        })
    return out


def check_deep(tmp, yy_src, result):
    clang = os.environ.get("ANLANG_CLANG", "clang")
    anl_deep = tmp / "deep_anjson"
    compile_cmd([
        clang, "-std=c11", "-O2", "-march=native", f"-I{ROOT / 'include'}",
        str(CORR / "deep_probe.c"), "-L", str(BUILD), "-lanjson", "-lm",
        f"-Wl,-rpath,{BUILD}", "-o", str(anl_deep),
    ])
    anl_eval = tmp / "anl_eval"
    if not anl_eval.exists():
        compile_cmd([
            str(ANLANGC), "build", str(CORR / "anl_eval.anl"),
            "-o", str(anl_eval), "--cpu", "native",
        ])

    deep = {"cases": [], "anlang_direct": [], "yyjson_default": [],
            "yyjson_depth_limit_1024": []}
    expected_type = {"array": 6, "object": 7}
    depths = [10000, 100000]

    for kind in ("array", "object"):
        for depth in depths:
            # C ABI probe
            rc, out, err, peak_kb = run_with_peak(
                [str(anl_deep), kind, str(depth)], timeout=60)
            if rc != 0:
                print(err.decode("utf-8", "replace")[:1000])
                raise SystemExit(f"anjson deep probe failed kind={kind} depth={depth} rc={rc}")
            fields = dict(tok.split("=", 1) for tok in out.decode().split())
            if peak_kb is not None:
                fields["time_maxrss_kb"] = str(peak_kb)
            ok = (fields.get("validate_ok") == "1" and
                  fields.get("parse_ok") == "1" and
                  int(fields.get("root_type", "0")) == expected_type[kind] and
                  int(fields.get("root_len", "-1")) == 1)
            entry = {"kind": kind, "depth": depth, "ok": ok,
                     "fields": fields}
            deep["cases"].append(entry)
            if not ok:
                raise SystemExit(f"anjson deep nesting failed: {entry}")
            print(f"deep anjson {kind} depth={depth}: ok "
                  f"validate={int(fields['validate_ns'])/1e6:.3f}ms "
                  f"parse={int(fields['parse_ns'])/1e6:.3f}ms "
                  f"free={int(fields['free_ns'])/1e6:.3f}ms "
                  f"rss={peak_kb if peak_kb is not None else fields.get('peak_rss_kb')}KB")

            # Native AnLang module directly
            if kind == "array":
                payload = ("[" * depth + "1" + "]" * depth).encode()
            else:
                payload = ('{"a":' * depth + "1" + "}" * depth).encode()
            fp = tmp / f"deep_{kind}_{depth}.json"
            fp.write_bytes(payload)
            t0 = time.monotonic()
            rc, out, err, peak_kb = run_with_peak(
                [str(anl_eval), str(fp)], timeout=60)
            elapsed_ms = (time.monotonic() - t0) * 1000.0
            if rc != 0:
                print(err.decode("utf-8", "replace")[:1000])
                raise SystemExit(f"anlang deep eval failed kind={kind} depth={depth} rc={rc}")
            vals = [int(x) for x in out.decode().split()]
            if len(vals) != 5:
                raise SystemExit(f"anlang deep unexpected output {vals}")
            vo, pok, typ, rlen, perr = vals
            ok = (vo == 0 and pok == 1 and typ == expected_type[kind] and rlen == 1 and perr == 0)
            deep["anlang_direct"].append({
                "kind": kind, "depth": depth, "ok": ok,
                "validate": vo, "parse_ok": bool(pok), "type": typ,
                "root_len": rlen, "parse_error_offset": perr,
                "wall_ms": round(elapsed_ms, 3), "maxrss_kb": peak_kb,
            })
            if not ok:
                raise SystemExit(f"anlang direct deep failed kind={kind} depth={depth}: {vals}")
            print(f"deep anlang-direct {kind} depth={depth}: ok wall={elapsed_ms:.1f}ms "
                  f"rss={peak_kb}KB")

    if yy_src:
        yy_deep = tmp / "deep_yyjson"
        compile_cmd([
            clang, "-std=c11", "-O2", "-march=native", f"-I{yy_src}",
            "-DUSE_YYJSON", str(CORR / "deep_probe.c"),
            str(yy_src / "yyjson.c"), "-lm", "-o", str(yy_deep),
        ])
        yy_lim = tmp / "deep_yyjson_limit"
        compile_cmd([
            clang, "-std=c11", "-O2", "-march=native", f"-I{yy_src}",
            "-DUSE_YYJSON", "-DYYJSON_READER_DEPTH_LIMIT=1024",
            str(CORR / "deep_probe.c"), str(yy_src / "yyjson.c"),
            "-lm", "-o", str(yy_lim),
        ])
        for kind in ("array", "object"):
            for depth in depths:
                rc, out, err, peak_kb = run_with_peak(
                    [str(yy_deep), kind, str(depth)], timeout=60)
                rec = {"kind": kind, "depth": depth, "returncode": rc,
                       "stdout": out.decode("utf-8", "replace").strip(),
                       "stderr": err.decode("utf-8", "replace")[:300].strip(),
                       "maxrss_kb": peak_kb}
                if rc == 0:
                    rec["fields"] = dict(tok.split("=", 1) for tok in rec["stdout"].split())
                    if peak_kb is not None:
                        rec["fields"]["time_maxrss_kb"] = str(peak_kb)
                deep["yyjson_default"].append(rec)
                f = rec.get("fields", {})
                print(f"deep yyjson-default {kind} depth={depth}: "
                      f"parse_ok={f.get('parse_ok', '?')} "
                      f"error_code={f.get('error_code', '?')} "
                      f"parse_ms={int(f.get('parse_ns', 0))/1e6:.3f} "
                      f"rss={peak_kb if peak_kb is not None else f.get('peak_rss_kb', '?')}KB rc={rc}")
        for kind in ("array", "object"):
            rc, out, err, peak_kb = run_with_peak(
                [str(yy_lim), kind, "10000"], timeout=60)
            rec = {"kind": kind, "depth": 10000, "returncode": rc,
                   "stdout": out.decode("utf-8", "replace").strip(),
                   "stderr": err.decode("utf-8", "replace")[:300].strip(),
                   "maxrss_kb": peak_kb}
            if rc == 0:
                rec["fields"] = dict(tok.split("=", 1) for tok in rec["stdout"].split())
                if peak_kb is not None:
                    rec["fields"]["time_maxrss_kb"] = str(peak_kb)
            deep["yyjson_depth_limit_1024"].append(rec)
            f = rec.get("fields", {})
            print(f"deep yyjson-limit1024 {kind} depth=10000: "
                  f"parse_ok={f.get('parse_ok', '?')} "
                  f"error_code={f.get('error_code', '?')} "
                  f"error_msg={f.get('error_msg', '?')}")
    else:
        print("deep yyjson comparison skipped: yyjson source not found")

    result["deep"] = deep


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json-out", default=str(BUILD / "json_testsuite_smoke.json"))
    args = ap.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)

    suite = find_test_suite_dir()
    if suite is None:
        print("json testsuite: skipped (JSONTestSuite test_parsing directory not found; "
              "set JSON_TEST_SUITE_DIR or fetch https://github.com/nst/JSONTestSuite, "
              "test_parsing/)")
        return 0
    if not LIB.is_file():
        raise SystemExit(f"missing {LIB}; run make lib first")

    files = sorted(p for p in suite.iterdir() if p.suffix == ".json")
    by_kind = {"y": [], "n": [], "i": []}
    for p in files:
        if p.name[0] in by_kind:
            by_kind[p.name[0]].append(p)
    print(f"json testsuite: {len(files)} files "
          f"(y={len(by_kind['y'])} n={len(by_kind['n'])} i={len(by_kind['i'])}) "
          f"from {suite}")

    lib = load_lib()
    tmp = Path(tempfile.mkdtemp(prefix="anjson-testsuite-"))
    result = {
        "suite_dir": str(suite),
        "counts": {k: len(v) for k, v in by_kind.items()},
        "anjson": {},
        "yyjson": {},
        "i_differences": [],
        "failures": {"y": [], "n": [], "consistency": [], "anlang": []},
        "offsets": {"n_zero_offset": 0, "n_out_of_range": 0,
                    "n_validate_parse_offset_diff": 0,
                    "n_validate_parse_offset_diff_files": []},
        "deep": {},
    }

    # C ABI pass over all files; keep results for comparison.
    capi = {}
    y_fail = []
    n_fail = []
    consistency_fail = []
    for p in files:
        data = p.read_bytes()
        r = eval_capi(lib, data)
        capi[p.name] = r
        if (r["validate"] == 0) != r["parse_ok"]:
            consistency_fail.append(p.name)
        kind = p.name[0]
        if kind == "y":
            if not (r["validate"] == 0 and r["validate_offset"] == 0 and
                    r["parse_ok"] and r["parse_error_offset"] == 0):
                y_fail.append({"file": p.name, **r})
        elif kind == "n":
            if r["validate"] <= 0:
                n_fail.append({"file": p.name, "why": "validate accepted", **r})
            else:
                if r["validate_offset"] != r["validate"]:
                    consistency_fail.append(p.name)
                if not (1 <= r["validate_offset"] <= len(data) + 1):
                    result["offsets"]["n_out_of_range"] += 1
                if r["parse_ok"]:
                    n_fail.append({"file": p.name, "why": "parse accepted", **r})
                else:
                    if r["parse_error_offset"] == 0:
                        result["offsets"]["n_zero_offset"] += 1
                    if not (1 <= r["parse_error_offset"] <= len(data) + 1):
                        result["offsets"]["n_out_of_range"] += 1
                    if r["parse_error_offset"] != r["validate_offset"]:
                        result["offsets"]["n_validate_parse_offset_diff"] += 1
                        result["offsets"]["n_validate_parse_offset_diff_files"].append(
                            {"file": p.name,
                             "validate_offset": r["validate_offset"],
                             "parse_offset": r["parse_error_offset"]})

    i_anjson_accept = sum(1 for p in by_kind["i"]
                          if capi[p.name]["validate"] == 0 and capi[p.name]["parse_ok"])
    i_anjson_reject = len(by_kind["i"]) - i_anjson_accept
    result["anjson"] = {
        "y_total": len(by_kind["y"]),
        "y_pass": len(by_kind["y"]) - len(y_fail),
        "n_total": len(by_kind["n"]),
        "n_pass": len(by_kind["n"]) - len(n_fail),
        "i_total": len(by_kind["i"]),
        "i_accepted": i_anjson_accept,
        "i_rejected": i_anjson_reject,
        "consistency_failures": consistency_fail,
    }
    result["failures"]["y"] = y_fail
    result["failures"]["n"] = n_fail
    result["failures"]["consistency"] = consistency_fail

    # Native AnLang module pass; compare against C ABI.
    anl_results = run_anl_eval(tmp, files)
    anl_mismatch = []
    for p, ar in zip(files, anl_results):
        pr = capi[p.name]
        same = (ar["validate"] == pr["validate"] and
                ar["parse_ok"] == pr["parse_ok"] and
                ar["parse_error_offset"] == pr["parse_error_offset"])
        if ar["parse_ok"]:
            same = same and ar["type"] == pr["type"] and ar["root_len"] == pr["root_len"]
        if not same:
            anl_mismatch.append({"file": p.name, "capi": pr, "anlang": ar})
    result["failures"]["anlang"] = anl_mismatch
    print(f"anjson C ABI: y {result['anjson']['y_pass']}/{len(by_kind['y'])} "
          f"n {result['anjson']['n_pass']}/{len(by_kind['n'])} "
          f"i accepted={i_anjson_accept} rejected={i_anjson_reject} "
          f"consistency_fail={len(consistency_fail)}")
    print(f"anjson native AnLang direct consistency: "
          f"{len(files)-len(anl_mismatch)}/{len(files)} matched")
    if result["offsets"]["n_validate_parse_offset_diff"]:
        print("note: validate/parse error offsets differ on "
              f"{result['offsets']['n_validate_parse_offset_diff']} n_ files: "
              + ", ".join(x["file"] for x in
                          result["offsets"]["n_validate_parse_offset_diff_files"][:12]))

    # yyjson default reference and i_ differences.
    yy_src = find_yyjson_src()
    if yy_src:
        clang = os.environ.get("ANLANG_CLANG", "clang")
        yy_eval = tmp / "yyjson_eval"
        compile_cmd([
            clang, "-std=c11", "-O2", "-march=native", f"-I{yy_src}",
            str(CORR / "yyjson_eval.c"), str(yy_src / "yyjson.c"),
            "-lm", "-o", str(yy_eval),
        ])
        r = subprocess.run([str(yy_eval)] + [str(p) for p in files], cwd=str(ROOT),
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           env=ENV, timeout=120)
        if r.returncode != 0:
            print(r.stderr.decode("utf-8", "replace")[:2000])
            raise SystemExit("yyjson_eval failed")
        lines = [ln for ln in r.stdout.decode().splitlines() if ln.strip()]
        if len(lines) != len(files):
            raise SystemExit(f"yyjson_eval output lines {len(lines)} != {len(files)}")
        yy = {}
        for p, ln in zip(files, lines):
            ok, pos, code = (int(x) for x in ln.split())
            yy[p.name] = {"accept": bool(ok), "error_pos": pos, "error_code": code}
        yy_y_fail = [p.name for p in by_kind["y"] if not yy[p.name]["accept"]]
        yy_n_fail = [p.name for p in by_kind["n"] if yy[p.name]["accept"]]
        yy_i_accept = sum(1 for p in by_kind["i"] if yy[p.name]["accept"])
        result["yyjson"] = {
            "source": str(yy_src),
            "y_total": len(by_kind["y"]),
            "y_pass": len(by_kind["y"]) - len(yy_y_fail),
            "n_total": len(by_kind["n"]),
            "n_pass": len(by_kind["n"]) - len(yy_n_fail),
            "i_total": len(by_kind["i"]),
            "i_accepted": yy_i_accept,
            "i_rejected": len(by_kind["i"]) - yy_i_accept,
            "y_failures": yy_y_fail,
            "n_failures": yy_n_fail,
        }
        print(f"yyjson default reference: y {result['yyjson']['y_pass']}/{len(by_kind['y'])} "
              f"n {result['yyjson']['n_pass']}/{len(by_kind['n'])} "
              f"i accepted={yy_i_accept} rejected={len(by_kind['i'])-yy_i_accept}")
        for p in by_kind["i"]:
            ar = capi[p.name]
            an_accept = ar["validate"] == 0 and ar["parse_ok"]
            yv = yy[p.name]
            if an_accept != yv["accept"]:
                result["i_differences"].append({
                    "file": p.name,
                    "anjson": "accept" if an_accept else "reject",
                    "anjson_validate_offset": ar["validate_offset"],
                    "yyjson": "accept" if yv["accept"] else "reject",
                    "yyjson_error_code": yv["error_code"],
                    "yyjson_error_pos": yv["error_pos"],
                })
        print(f"i_ anjson/yyjson differences: {len(result['i_differences'])}")
        for d in result["i_differences"]:
            print(f"  {d['file']}: anjson={d['anjson']}"
                  f"(off={d['anjson_validate_offset']}) "
                  f"yyjson={d['yyjson']}(code={d['yyjson_error_code']},"
                  f"pos={d['yyjson_error_pos']})")
    else:
        print("yyjson reference skipped: yyjson source not found")

    check_deep(tmp, yy_src, result)

    out = Path(args.json_out)
    out.write_text(json.dumps(result, indent=2) + "\n")
    print(f"wrote {out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}")

    if y_fail or n_fail or consistency_fail or anl_mismatch:
        print("FAILURES:")
        for x in y_fail:
            print("  y_ accepted-check failed:", x)
        for x in n_fail:
            print("  n_ rejected-check failed:", x)
        if consistency_fail:
            print("  validate/parse consistency failed:", consistency_fail)
        for x in anl_mismatch:
            print("  anlang vs C ABI mismatch:", x)
        shutil.rmtree(tmp, ignore_errors=True)
        return 1
    print("json testsuite smoke ok")
    shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
