#!/usr/bin/env python3
"""Differential/robustness fuzz smoke for the anjson C ABI.

Mutates seeds from JSONTestSuite samples and the standard corpora
(twitter.json, citm_catalog.json, canada.json) with fixed deterministic seed:
bit flips, interesting byte sets, insertions, deletions, truncations,
splicings, chunk repeats, and occasional unmodified originals. Every case is
streamed to a compiled C driver that calls anjson_validate, anjson_parse and
anjson_free, and (when yyjson sources are available) yyjson_read with default
flags. The driver checks:
  - no crash/hang (5 s alarm per case),
  - free succeeds for every parsed document,
  - validate()==0 exactly when parse succeeds,
  - error offsets are consistent with the documented API.
Disagreements between anjson and yyjson default acceptance are summarized by
mutation strategy, direction and yyjson error code (semantics/flags differ, so
they are recorded rather than asserted equal). A small second batch is also
run through an ASan-instrumented driver when clang + ASan are usable.

Usage:
  python3 tests/fuzz_json_capi.py [--cases 2000] [--seed 20261221]
                                  [--as an-cases 200] [--no-asan]
Writes build/fuzz_json_capi.json. Crash/hang artifacts, if any, are saved under
build/ (never committed). The target is optional (make fuzz-json) and not part
of the default CI test target.
"""
import argparse
import ctypes
import json
import os
import random
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
CORR = ROOT / "tests" / "correctness"
LIB = BUILD / "libanjson.so"
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))

INTERESTING = bytes([
    0x00, 0x08, 0x09, 0x0a, 0x0d, 0x20, 0x22, 0x27, 0x2c, 0x2d, 0x2e, 0x2f,
    0x30, 0x31, 0x39, 0x3a, 0x45, 0x5b, 0x5c, 0x5d, 0x65, 0x66, 0x6e, 0x74,
    0x7b, 0x7d, 0x7f, 0x80, 0xbf, 0xc0, 0xc2, 0xe0, 0xed, 0xf0, 0xf4, 0xf8,
    0xfe, 0xff, ord('e'), ord('E'), ord('+'), ord('-'), ord('.'),
])

STRATEGIES = [
    "byte_flip", "byte_set", "insert", "delete", "truncate",
    "splice", "repeat", "original",
]

YYJSON_ERRORS = {
    0: "success", 1: "invalid_parameter", 2: "memory_allocation",
    3: "empty_content", 4: "unexpected_content", 5: "unexpected_end",
    6: "unexpected_character", 7: "json_structure", 8: "invalid_comment",
    9: "invalid_number", 10: "invalid_string", 11: "literal",
    12: "file_open", 13: "file_read", 14: "more", 15: "depth",
}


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


def find_suite_dir():
    cands = []
    env = os.environ.get("JSON_TEST_SUITE_DIR")
    if env:
        cands.append(Path(env).expanduser())
    cands.append(Path.home() / "projects" / "anjson-refs" / "JSONTestSuite-master" / "test_parsing")
    for d in cands:
        if d.is_dir():
            return d
    return None


def find_corpora_dir():
    cands = []
    env = os.environ.get("JSON_CORPORA_DIR")
    if env:
        cands.append(Path(env).expanduser())
    cands.append(Path.home() / "projects" / "anjson-refs" / "corpora")
    for d in cands:
        if d.is_dir():
            return d
    return None


def compile_driver(tmp, yy_src, asan=False):
    clang = os.environ.get("ANLANG_CLANG", "clang")
    stem = "fuzz_driver_asan" if asan else "fuzz_driver"
    exe = tmp / stem
    cmd = [clang, "-std=c11", "-g" if asan else "-O2", "-march=native",
           f"-I{ROOT / 'include'}", f"-I{CORR}"]
    if asan:
        cmd += ["-fsanitize=address", "-fno-omit-frame-pointer", "-O1"]
    if yy_src:
        cmd += [f"-I{yy_src}", "-DHAVE_YYJSON"]
    cmd += [str(CORR / "fuzz_driver.c")]
    if yy_src:
        cmd += [str(yy_src / "yyjson.c")]
    cmd += ["-L", str(BUILD), "-lanjson", "-lm", f"-Wl,-rpath,{BUILD}",
            "-o", str(exe)]
    r = subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=ENV)
    if r.returncode != 0:
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        return None
    return exe


def pick(rng, interesting=False):
    if interesting:
        return INTERESTING[rng.randrange(len(INTERESTING))]
    return rng.randrange(256)


def make_case(rng, idx, small_seeds, corpora, corpus_weight=0.25):
    """Return (strategy, seed_name, seed_kind, base_len, mutated_bytes)."""
    use_corpus = bool(corpora) and (not small_seeds or rng.random() < corpus_weight)
    if use_corpus:
        seed = rng.choice(corpora)
    else:
        seed = rng.choice(small_seeds)
    base = seed["data"]
    strategy = STRATEGIES[idx % len(STRATEGIES)]
    if strategy == "original":
        return strategy, seed["name"], seed["kind"], len(base), base

    buf = bytearray(base)
    n = len(buf)
    if strategy == "byte_flip":
        if n == 0:
            buf.append(pick(rng))
        else:
            for _ in range(rng.randint(1, 8)):
                pos = rng.randrange(n)
                buf[pos] ^= (1 << rng.randrange(8))
    elif strategy == "byte_set":
        if n == 0:
            buf.append(pick(rng, True))
        else:
            for _ in range(rng.randint(1, 4)):
                buf[rng.randrange(n)] = pick(rng, True)
    elif strategy == "insert":
        pos = rng.randrange(n + 1)
        m = rng.randint(1, 16)
        payload = bytes(pick(rng, rng.random() < 0.7) for _ in range(m))
        buf[pos:pos] = payload
    elif strategy == "delete":
        if n > 0:
            pos = rng.randrange(n)
            m = rng.randint(1, min(64, n - pos))
            del buf[pos:pos + m]
    elif strategy == "truncate":
        buf = buf[:rng.randrange(n + 1)]
    elif strategy == "splice":
        other = rng.choice(corpora + small_seeds)["data"]
        if n == 0:
            c1 = 0
        else:
            c1 = rng.randrange(n + 1)
        c2 = rng.randrange(len(other) + 1) if other else 0
        buf = bytearray(base[:c1] + other[c2:])
    elif strategy == "repeat":
        if n > 0:
            pos = rng.randrange(n)
            m = rng.randint(1, min(32, n - pos))
            chunk = bytes(buf[pos:pos + m])
            reps = rng.randint(2, 8)
            at = rng.randrange(len(buf) + 1)
            buf[at:at] = chunk * reps
        else:
            buf = bytearray(bytes(pick(rng, True) for _ in range(rng.randint(1, 8))))
    return strategy, seed["name"], seed["kind"], len(base), bytes(buf)


def run_batch(driver_path, cases_count, seed, small_seeds, corpora, tmp,
              asan=False, env_extra=None):
    rng = random.Random(seed)
    env = dict(ENV)
    if env_extra:
        env.update(env_extra)
    proc = subprocess.Popen([str(driver_path)], cwd=str(ROOT), env=env,
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, bufsize=0)
    results = []
    meta = []
    failure = None
    for idx in range(cases_count):
        strategy, seed_name, seed_kind, base_len, data = make_case(
            rng, idx, small_seeds, corpora)
        meta.append({
            "idx": idx, "strategy": strategy, "seed": seed_name,
            "seed_kind": seed_kind, "base_len": base_len, "len": len(data),
        })
        hdr = len(data).to_bytes(4, "little")
        try:
            proc.stdin.write(hdr)
            if data:
                proc.stdin.write(data)
            proc.stdin.flush()
            line = proc.stdout.readline()
        except BrokenPipeError:
            line = b""
        if not line:
            rc = proc.wait()
            err = proc.stderr.read().decode("utf-8", "replace")
            failure = {"idx": idx, "meta": meta[-1], "returncode": rc,
                       "stderr": err[:4000]}
            try:
                out = BUILD / f"fuzz_failure_case_{idx}.bin"
                out.write_bytes(data)
                failure["artifact"] = str(out)
            except OSError:
                pass
            break
        parts = line.split()
        if len(parts) != 11:
            failure = {"idx": idx, "meta": meta[-1],
                       "why": f"unexpected driver output {line!r}"}
            break
        vals = [int(x) for x in parts]
        results.append(vals)
    if failure is None:
        try:
            proc.stdin.close()
        except OSError:
            pass
        try:
            rc = proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            rc = proc.wait()
        if rc != 0:
            failure = {"idx": len(results), "returncode": rc,
                       "stderr": proc.stderr.read().decode("utf-8", "replace")[:4000]}
    else:
        try:
            proc.kill()
        except OSError:
            pass
    return results, meta, failure


def summarize(results, meta, yy_available):
    summary = {
        "cases": len(results),
        "anjson_accept": 0,
        "anjson_reject": 0,
        "consistency_failures": 0,
        "validate_offset_failures": 0,
        "parse_offset_mismatches": 0,
        "free_failures": 0,
        "parse_successes": 0,
        "yyjson": {
            "available": yy_available,
            "accept": 0,
            "reject": 0,
            "disagreements": 0,
            "anjson_accept_yyjson_reject": 0,
            "anjson_reject_yyjson_accept": 0,
            "by_category": {},
            "samples": [],
        },
        "by_strategy": {},
    }
    by_cat = Counter()
    samples = []
    by_strategy = {}
    for vals, m in zip(results, meta):
        (vo, voff_ok, parse_ok, free_ok, consistent, typ, rlen,
         yok, ycode, ypos, poff_ok) = vals
        an_accept = (vo == 0 and parse_ok == 1)
        st = m["strategy"]
        row = by_strategy.setdefault(st, {
            "cases": 0, "anjson_accept": 0, "yyjson_accept": 0,
            "disagreements": 0,
        })
        row["cases"] += 1
        if an_accept:
            summary["anjson_accept"] += 1
            row["anjson_accept"] += 1
        else:
            summary["anjson_reject"] += 1
        if parse_ok:
            summary["parse_successes"] += 1
        if not consistent:
            summary["consistency_failures"] += 1
        if not voff_ok:
            summary["validate_offset_failures"] += 1
        if not poff_ok:
            summary["parse_offset_mismatches"] += 1
        if parse_ok and not free_ok:
            summary["free_failures"] += 1
        if yy_available and yok >= 0:
            y_accept = yok == 1
            if y_accept:
                summary["yyjson"]["accept"] += 1
                row["yyjson_accept"] += 1
            else:
                summary["yyjson"]["reject"] += 1
            if an_accept != y_accept:
                summary["yyjson"]["disagreements"] += 1
                row["disagreements"] += 1
                direction = ("anjson_accept_yyjson_reject" if an_accept
                             else "anjson_reject_yyjson_accept")
                if an_accept:
                    summary["yyjson"]["anjson_accept_yyjson_reject"] += 1
                else:
                    summary["yyjson"]["anjson_reject_yyjson_accept"] += 1
                cat = f"{direction}|{st}|{YYJSON_ERRORS.get(ycode, str(ycode))}"
                by_cat[cat] += 1
                if len(samples) < 12:
                    samples.append({
                        "idx": m["idx"], "strategy": st,
                        "seed": m["seed"], "seed_kind": m["seed_kind"],
                        "len": m["len"], "anjson": "accept" if an_accept else "reject",
                        "anjson_validate_ret": vo,
                        "yyjson": "accept" if y_accept else "reject",
                        "yyjson_error": YYJSON_ERRORS.get(ycode, str(ycode)),
                        "yyjson_error_pos": ypos,
                    })
    summary["by_strategy"] = by_strategy
    summary["yyjson"]["by_category"] = dict(sorted(by_cat.items()))
    summary["yyjson"]["samples"] = samples
    return summary


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cases", type=int, default=2000)
    ap.add_argument("--seed", type=int, default=20261221)
    ap.add_argument("--asan-cases", type=int, default=200)
    ap.add_argument("--no-asan", action="store_true")
    ap.add_argument("--json-out", default=str(BUILD / "fuzz_json_capi.json"))
    args = ap.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    if not LIB.is_file():
        raise SystemExit(f"missing {LIB}; run make lib first")

    suite = find_suite_dir()
    corpus_dir = find_corpora_dir()
    small_seeds = []
    corpora = []
    if suite:
        for p in sorted(suite.iterdir()):
            if p.is_file() and p.suffix == ".json":
                small_seeds.append({"name": p.name, "kind": "testsuite",
                                    "data": p.read_bytes()})
    else:
        print("note: JSONTestSuite directory not found; fuzz seeds use corpora only "
              "(set JSON_TEST_SUITE_DIR)")
    if corpus_dir:
        for name in ("twitter.json", "citm_catalog.json", "canada.json"):
            p = corpus_dir / name
            if p.is_file():
                corpora.append({"name": name, "kind": "corpus",
                                "data": p.read_bytes()})
    else:
        print("note: corpora directory not found; fuzz seeds use JSONTestSuite only "
              "(set JSON_CORPORA_DIR)")
    if not small_seeds and not corpora:
        print("fuzz-json skipped: no JSONTestSuite samples or corpora available")
        return 0
    print(f"fuzz seeds: {len(small_seeds)} JSONTestSuite samples, "
          f"{len(corpora)} corpora; cases={args.cases} seed={args.seed}")

    yy_src = find_yyjson_src()
    tmp = Path(tempfile.mkdtemp(prefix="anjson-fuzz-"))
    driver = compile_driver(tmp, yy_src, asan=False)
    if driver is None:
        shutil.rmtree(tmp, ignore_errors=True)
        raise SystemExit("failed to compile fuzz driver")

    results, meta, failure = run_batch(
        driver, args.cases, args.seed, small_seeds, corpora, tmp, asan=False)
    if failure:
        print("FUZZ FAILURE:", json.dumps(failure, indent=2))
        out = Path(args.json_out)
        out.write_text(json.dumps({"failure": failure}, indent=2) + "\n")
        shutil.rmtree(tmp, ignore_errors=True)
        return 1
    summary = summarize(results, meta, yy_src is not None)
    result = {
        "cases": args.cases,
        "seed": args.seed,
        "strategies": STRATEGIES,
        "yyjson_source": str(yy_src) if yy_src else None,
        "normal_driver": summary,
    }
    print(f"fuzz normal driver: {summary['cases']} cases, "
          f"anjson accept={summary['anjson_accept']} "
          f"reject={summary['anjson_reject']}, "
          f"consistency_fail={summary['consistency_failures']}, "
          f"free_fail={summary['free_failures']}")
    if yy_src:
        y = summary["yyjson"]
        print(f"yyjson default: accept={y['accept']} reject={y['reject']} "
              f"disagreements={y['disagreements']} "
              f"(anjson_accept/yyjson_reject={y['anjson_accept_yyjson_reject']}, "
              f"anjson_reject/yyjson_accept={y['anjson_reject_yyjson_accept']})")
        for cat, cnt in y["by_category"].items():
            print(f"  disagreement category {cat}: {cnt}")
    else:
        print("yyjson comparison skipped in fuzz driver: yyjson source not found")

    failed = (summary["consistency_failures"] > 0 or
              summary["validate_offset_failures"] > 0 or
              summary["free_failures"] > 0)

    # Small ASan batch (same seed/prefix) if requested and usable.
    if not args.no_asan and args.asan_cases > 0:
        asan_driver = compile_driver(tmp, yy_src, asan=True)
        if asan_driver is None:
            print("ASan driver compile failed; ASan batch skipped")
            result["asan"] = {"skipped": "compile failed"}
        else:
            env_asan = {"ASAN_OPTIONS": "detect_leaks=0:abort_on_error=1"}
            aresults, ameta, afailure = run_batch(
                asan_driver, min(args.asan_cases, args.cases), args.seed,
                small_seeds, corpora, tmp, asan=True, env_extra=env_asan)
            if afailure:
                err = afailure.get("stderr", "")
                is_rlimit = ("ReserveShadowMemoryRange failed" in err or
                             ("AddressSanitizer failed to allocate" in err and
                              ("ulimit" in err or "errno: 12" in err)))
                if is_rlimit:
                    print("fuzz ASan batch skipped: AddressSanitizer could not "
                          "reserve shadow memory under the current virtual "
                          "memory limit (relax ulimit -v to run ASan)")
                    result["asan"] = {
                        "skipped": "AddressSanitizer shadow-memory allocation "
                                   "failed under RLIMIT_AS (relax ulimit -v)"}
                    art = afailure.get("artifact")
                    if art and Path(art).exists():
                        try:
                            Path(art).unlink()
                        except OSError:
                            pass
                else:
                    print("ASan FUZZ FAILURE:", json.dumps(afailure, indent=2))
                    result["asan"] = {"failure": afailure}
                    failed = True
            else:
                asum = summarize(aresults, ameta, yy_src is not None)
                result["asan"] = asum
                print(f"fuzz ASan driver: {asum['cases']} cases, "
                      f"anjson accept={asum['anjson_accept']} "
                      f"consistency_fail={asum['consistency_failures']} "
                      f"free_fail={asum['free_failures']}")
                if (asum["consistency_failures"] > 0 or
                        asum["validate_offset_failures"] > 0 or
                        asum["free_failures"] > 0):
                    failed = True

    out = Path(args.json_out)
    out.write_text(json.dumps(result, indent=2) + "\n")
    print(f"wrote {out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}")
    shutil.rmtree(tmp, ignore_errors=True)
    if failed:
        print("fuzz-json FAILED")
        return 1
    print("fuzz-json ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
