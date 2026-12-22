#!/usr/bin/env python3
"""Evidence benchmark harness for anjson vs yyjson 0.13.0.

Reads tests/bench/evidence/manifest.json for corpora, SHA-256 pins, query
paths and iteration settings.  Representative third-party corpora and the
three standard corpora are measured; generated fixtures are tagged `stress`
and never treated as representative evidence.

Configurations exercised (when available; unavailable/pending features are
detected from the built library symbol table and recorded, not silently
skipped):
  anjson C API baseline (default CPU profile)
  anjson C API native (--cpu native)
  AnLang direct in-process module (parse/free, zero-copy pinned input)
  yyjson native (clang -O3 -march=native)
  yyjson native LTO (-flto)
  yyjson INSITU (per-iteration mutable copy timed separately and in totals)
  yyjson pool allocator (measured minimum + 4096 bytes)
Workloads per corpus:
  parse / access (parse+query), derived parse+free and parse+query+free,
  compact writer (anjson_minify, AnLang minify_or, yyjson_write),
  pretty writer (AnLang pretty_or(indent=2), yyjson pretty two-spaces),
  plus peak-RSS memory probes.
Also checks root/query checksums and writer output length/hash across
configurations and records anomalies explicitly.

Protocol: >=3 alternating passes x >=5 timed rounds, pinned to one CPU with
taskset when available, all configuration orders reversed on odd passes.
Raw per-round samples are written to JSON and CSV; min/median/p10/p90 are
reported without selecting a favourable round.  No anjson library source or
reference implementation is modified.

Usage:
  python3 tests/bench/bench_evidence.py [--corpora id,id] [--passes 3]
      [--rounds 5] [--json-out results/evidence_baseline.json]
      [--csv-out results/evidence_baseline_samples.csv]
"""
import argparse
import csv
import hashlib
import importlib.util
import json
import math
import os
import platform
import re
import resource
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
EVID_DIR = ROOT / "tests" / "bench" / "evidence"
MANIFEST = EVID_DIR / "manifest.json"
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
POOL_HEADROOM = 4096
ROW_KEYS = ["parse_ns_sum", "free_ns_sum", "access_ns_sum", "copy_ns_sum",
            "ok", "root_chk", "query_chk", "out_len", "out_hash"]
CSV_FIELDS = [
    "corpus", "category", "workload", "config", "kind", "variant", "pass",
    "round", "iters", "bytes", "parse_ns_sum", "free_ns_sum",
    "query_ns_sum", "copy_ns_sum", "write_ns_sum", "ok", "root_chk",
    "query_chk", "out_len", "out_hash",
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fnv1a64(data: bytes) -> int:
    h = 14695981039346656037
    prime = 1099511628211
    mask = (1 << 64) - 1
    for b in data:
        h ^= b
        h = (h * prime) & mask
    return h


def load_bdp():
    spec = importlib.util.spec_from_file_location(
        "evidence_bdp", str(ROOT / "tests" / "bench" / "bench_dom_parity.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def find_corpora_dir(explicit=None):
    cands = []
    if explicit:
        cands.append(Path(explicit).expanduser())
    env = os.environ.get("JSON_CORPORA_DIR")
    if env:
        cands.append(Path(env).expanduser())
    cands.append(Path.home() / "projects" / "anjson-refs" / "corpora")
    cands.append(BUILD / "corpora")
    for d in cands:
        if d.is_dir():
            return d
    return cands[0] if cands else Path.home() / "projects" / "anjson-refs" / "corpora"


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


def load_avg():
    try:
        a, b, c = os.getloadavg()
        return [round(a, 2), round(b, 2), round(c, 2)]
    except OSError:
        return None


def pick_cpu():
    taskset = shutil.which("taskset")
    if not taskset:
        return None
    try:
        cpus = sorted(os.sched_getaffinity(0))
    except (AttributeError, OSError):
        cpus = [0]
    for cpu in (["0"] if 0 in cpus or not cpus else []) + [str(c) for c in cpus]:
        try:
            r = subprocess.run([taskset, "-c", cpu, "true"],
                               stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL)
            if r.returncode == 0:
                return (taskset, cpu)
        except OSError:
            pass
    return None


def compile_cmd(cmd, env=None, timeout=600):
    r = subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=env or ENV, timeout=timeout)
    if r.returncode != 0:
        print("compile failed:", " ".join(map(str, cmd)))
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:4000])
        raise SystemExit(1)


def run_capture(cmd, env=None, timeout=600):
    r = subprocess.run(cmd, cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=env or ENV, timeout=timeout)
    if r.returncode != 0:
        print("run failed:", " ".join(map(str, cmd)))
        print((r.stdout + r.stderr).decode("utf-8", "replace")[:3000])
        raise SystemExit(1)
    return r


def parse_rows(stdout, rounds, token_lines=False, iters=0):
    text = stdout.decode("utf-8", "replace")
    if token_lines:
        vals = [int(x) for x in text.split()]
        if len(vals) != rounds * len(ROW_KEYS):
            raise SystemExit(f"unexpected token count {len(vals)} != "
                             f"{rounds * len(ROW_KEYS)}")
        rows = [vals[i * len(ROW_KEYS):(i + 1) * len(ROW_KEYS)]
                for i in range(rounds)]
    else:
        lines = [ln for ln in text.splitlines() if ln.strip()]
        if len(lines) != rounds:
            raise SystemExit(f"unexpected round line count {len(lines)} != {rounds}")
        rows = []
        for ln in lines:
            vals = [int(x) for x in ln.split()]
            if len(vals) != len(ROW_KEYS):
                raise SystemExit(f"unexpected field count {len(vals)}")
            rows.append(vals)
    return [dict(zip(ROW_KEYS, row)) for row in rows]


def percentile(sorted_vals, p):
    if not sorted_vals:
        return None
    if len(sorted_vals) == 1:
        return sorted_vals[0]
    pos = (len(sorted_vals) - 1) * (p / 100.0)
    lo = math.floor(pos)
    hi = math.ceil(pos)
    if lo == hi:
        return sorted_vals[lo]
    frac = pos - lo
    return sorted_vals[lo] + (sorted_vals[hi] - sorted_vals[lo]) * frac


def stats_from_sums(sums, iters):
    if not sums:
        return None
    per_op = [x / iters for x in sums]
    s = sorted(per_op)
    return {
        "min_ns_per_op": min(per_op),
        "median_ns_per_op": statistics.median(per_op),
        "p10_ns_per_op": percentile(s, 10),
        "p90_ns_per_op": percentile(s, 90),
        "mean_ns_per_op": statistics.fmean(per_op),
        "n_round_samples": len(per_op),
        "raw_round_sums_ns": list(sums),
        "raw_round_ns_per_op": per_op,
    }


def stats_add(a, b):
    return {
        "min_ns_per_op": a["min_ns_per_op"] + b["min_ns_per_op"],
        "median_ns_per_op": a["median_ns_per_op"] + b["median_ns_per_op"],
        "p10_ns_per_op": a["p10_ns_per_op"] + b["p10_ns_per_op"],
        "p90_ns_per_op": a["p90_ns_per_op"] + b["p90_ns_per_op"],
        "mean_ns_per_op": a["mean_ns_per_op"] + b["mean_ns_per_op"],
    }


def gbps(nbytes, st):
    if not st or not st.get("min_ns_per_op"):
        return None
    return {
        "min_gbps": nbytes / st["min_ns_per_op"],
        "median_gbps": nbytes / st["median_ns_per_op"],
    }


def ratio_pair(num, den):
    if not num or not den:
        return None
    out = {}
    for k in ("min_ns_per_op", "median_ns_per_op", "p10_ns_per_op", "p90_ns_per_op"):
        a = num.get(k)
        b = den.get(k)
        out[k.replace("_ns_per_op", "")] = (a / b) if (a is not None and b) else None
    return out


def analyze_corpus_bytes(data):
    doc = json.loads(data.decode("utf-8"))
    counts = {"null": 0, "bool": 0, "int": 0, "real": 0, "string": 0,
              "array": 0, "object": 0, "object_keys": 0}
    values = 0
    max_depth = 0
    stack = [(doc, 0)]
    while stack:
        x, depth = stack.pop()
        values += 1
        if x is None:
            counts["null"] += 1
        elif isinstance(x, bool):
            counts["bool"] += 1
        elif isinstance(x, int):
            counts["int"] += 1
        elif isinstance(x, float):
            counts["real"] += 1
        elif isinstance(x, str):
            counts["string"] += 1
        elif isinstance(x, list):
            counts["array"] += 1
            d = depth + 1
            if d > max_depth:
                max_depth = d
            for y in x:
                stack.append((y, d))
        elif isinstance(x, dict):
            counts["object"] += 1
            d = depth + 1
            if d > max_depth:
                max_depth = d
            for k, v in x.items():
                counts["object_keys"] += 1
                stack.append((v, d))
    return {
        "format": "json",
        "bytes": len(data),
        "values_total": values,
        "object_keys": counts["object_keys"],
        "nodes_total_with_keys": values + counts["object_keys"],
        "null": counts["null"],
        "bool": counts["bool"],
        "int": counts["int"],
        "real": counts["real"],
        "number_total": counts["int"] + counts["real"],
        "string": counts["string"],
        "array": counts["array"],
        "object": counts["object"],
        "max_container_depth": max_depth,
        "non_ascii_bytes": sum(1 for b in data if b >= 0x80),
        "backslash_bytes": data.count(b"\\"),
    }


def read_vmrss_peak(cmd, env=None, timeout=180):
    time_bin = Path("/usr/bin/time")
    if time_bin.is_file():
        full = [str(time_bin), "-v"] + list(cmd)
        r = subprocess.run(full, cwd=str(ROOT), stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, env=env or ENV, timeout=timeout)
        peak_kb = None
        for ln in r.stderr.decode("utf-8", "replace").splitlines():
            if "Maximum resident set size" in ln and ":" in ln:
                try:
                    peak_kb = int(ln.rsplit(":", 1)[1].strip())
                except ValueError:
                    pass
        return r.returncode, r.stdout, r.stderr, peak_kb
    r = subprocess.run(list(cmd), cwd=str(ROOT), stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, env=env or ENV, timeout=timeout)
    return r.returncode, r.stdout, r.stderr, None


def parse_kv_tokens(text):
    out = {}
    for tok in text.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


def to_int_or_str(v):
    if v is None:
        return None
    try:
        return int(v)
    except (TypeError, ValueError):
        return v


def get_symbols(lib):
    for tool, args in (("nm", ["-D", "--defined-only"]),
                       ("readelf", ["--dyn-syms", "--wide"])):
        exe = shutil.which(tool)
        if not exe:
            continue
        if tool == "nm":
            r = subprocess.run([exe] + args + [str(lib)], stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE)
            if r.returncode == 0:
                syms = []
                for ln in r.stdout.decode("utf-8", "replace").splitlines():
                    parts = ln.split()
                    if parts:
                        syms.append(parts[-1].split("@")[0])
                return sorted(set(syms))
        else:
            r = subprocess.run([exe] + args + [str(lib)], stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE)
            if r.returncode == 0:
                syms = []
                for ln in r.stdout.decode("utf-8", "replace").splitlines():
                    parts = ln.split()
                    if len(parts) >= 8 and parts[-1] != "Name":
                        syms.append(parts[-1].split("@")[0])
                return sorted(set(syms))
    return []


def cmd_version(cmd):
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=20)
        lines = r.stdout.decode("utf-8", "replace").strip().splitlines()
        return lines[0] if lines else None
    except Exception:
        return None


def feature_probe(lib_path, symbols, source_text):
    def matches(*patterns):
        out = []
        for s in symbols:
            if any(re.search(p, s) for p in patterns):
                out.append(s)
        return out

    def entry(status, measured, detail, matched=None):
        return {"status": status, "measured": measured, "detail": detail,
                "matched_symbols": matched or []}

    probe = {"anjson": {}, "anlang_module": {}, "yyjson": {}}
    an = probe["anjson"]
    an["read_default"] = entry("available", True,
        "anjson_parse + AnLang direct parse_result; measured baseline/native/direct",
        matches(r"^anjson_parse$"))
    m_ins = matches(r"^anjson_.*insitu", r"^anjson_read_.*insitu")
    an["read_insitu"] = entry("available" if m_ins else "pending", bool(m_ins),
        "anjson_parse_insitu / ANJSON_READ_INSITU measured in anjson-capi-insitu "
        "(mutable input copy timed separately and included in totals)",
        m_ins)
    m_pool = matches(r"^anjson_.*pool", r"^anjson_.*allocator", r"^anjson_.*acl")
    an["read_pool"] = entry("available" if m_pool else "pending", bool(m_pool),
        "anjson_pool_init/anjson_pool_parse caller-provided arena measured in "
        "anjson-capi-pool (measured minimum + 4096 bytes); no allocator callback "
        "API is provided",
        m_pool)
    m_flags = matches(r"^anjson_(parse|read)_(opts|flags|ex|with)", r"^anjson_parse_flags")
    an["read_flags"] = entry("available" if m_flags else "pending", False,
        "anjson_parse_ex supports INSITU/STOP_WHEN_DONE/ALLOW_TRAILING_COMMAS/"
        "ALLOW_COMMENTS/ALLOW_INF_AND_NAN/NUMBER_AS_RAW/ALLOW_INVALID_UNICODE/"
        "BIGNUM_AS_RAW/ALLOW_BOM plus extended JSON5 bits 9..14; flags are tested "
        "for correctness, not separately benchmarked per corpus",
        m_flags)
    an["read_lto"] = entry("not_applicable", False,
        "anjson is an AnLang module compiled by anlangc; there is no C translation unit for -flto (yyjson LTO is measured as the C reference)")
    m_min = matches(r"^anjson_minify$")
    an["writer_compact_input_minify"] = entry(
        "available" if m_min else "pending", bool(m_min),
        "anjson_minify validates and strips whitespace from input bytes (not a DOM serializer); measured per corpus",
        m_min)
    m_build = matches(r"^anjson_builder_new$")
    an["builder_compact"] = entry(
        "available" if m_build else "pending", bool(m_build),
        "native streaming compact builder exists (anjson_builder_*); measured by tests/bench/bench_json_builder.py, not per corpus",
        m_build)
    m_pretty = matches(r"^anjson_.*pretty", r"^anjson_.*format")
    an["writer_pretty_cabi"] = entry(
        "available" if m_pretty else "pending", False,
        "no pretty/format C ABI symbol; AnLang pretty_or(indent=2) is measured via the AnLang direct writer row",
        m_pretty)
    m_domwrite = matches(r"^anjson_doc_write$")
    an["writer_dom_cabi"] = entry(
        "available" if m_domwrite else "pending", bool(m_domwrite),
        "anjson_doc_write serializes the parsed DOM with yyjson-compatible write flags; measured by --writer-mutable doc_write_compact/doc_write_pretty",
        m_domwrite)
    m_mut = matches(r"^anjson_mut_new$", r"^anjson_mut_parse$", r"^anjson_mut_write$")
    an["mutable"] = entry("available" if m_mut else "pending", bool(m_mut),
        "mutable DOM API (anjson_mut_*) exists; measured by --writer-mutable mut_parse_modify/mut_build",
        m_mut)
    m_ptr = matches(r"^anjson_ptr_get$", r"^anjson_(doc_root|obj_getn?|arr_get|val_type)$")
    an["pointer_cabi"] = entry(
        "available" if m_ptr else "pending", bool(m_ptr),
        "DOM access and RFC 6901 pointer APIs (anjson_doc_root/obj_get/arr_get/ptr_get) exist; measured by tests/bench/bench_dom_access.py, not per corpus here",
        m_ptr)
    m_iter = matches(r"^anjson_(obj|arr)_iter_")
    an["iter_cabi"] = entry("available" if m_iter else "pending", bool(m_iter),
        "DOM object/array iterator C ABI symbols exist; unit-tested by tests/capi_smoke.py",
        m_iter)
    m_query = matches(r"^anjson_path_(type|len|u64|i64|f64|bool|string)$")
    an["query_path"] = entry(
        "available" if len(m_query) >= 7 else "pending", bool(m_query),
        "anjson_path_* typed path lookups measured in access mode", m_query)
    m_val = matches(r"^anjson_validate$")
    an["validate"] = entry("available" if m_val else "pending", False,
        "anjson_validate measured by suite audit and existing smoke tests", m_val)

    am = probe["anlang_module"]
    for key, fn, measured, detail in [
        ("minify_or", "minify_or", True, "measured in write_compact rows via AnLang direct writer"),
        ("pretty_or", "pretty_or", True, "measured in write_pretty rows via AnLang direct writer"),
        ("pointer_escape", "pointer_escape", False, "unit-tested by tests/json_pointer_smoke.py; not a per-corpus DOM workload"),
        ("pointer_unescape_or", "pointer_unescape_or", False, "unit-tested by tests/json_pointer_smoke.py"),
        ("pointer_join_or", "pointer_join_or", False, "unit-tested by tests/json_pointer_smoke.py"),
    ]:
        present = f"(fn {fn}" in source_text
        am[key] = entry("available" if present else "pending", bool(measured and present),
                        detail)

    probe["yyjson"] = {
        "read_default": entry("available", True, "yyjson_read_opts(..., 0)", []),
        "read_lto": entry("available", True, "separate -O3 -march=native -flto binary", []),
        "read_insitu": entry("available", True, "YYJSON_READ_INSITU with per-iteration copy timed separately", []),
        "read_pool": entry("available", True, "yyjson_alc_pool_init measured minimum + 4096 bytes", []),
        "read_flags": entry("available", False, "yyjson supports read flags (comments/trailing commas/extensions); not benchmarked here because anjson has no matching flag entry point", []),
        "writer_compact": entry("available", True, "yyjson_write(doc, 0) measured", []),
        "writer_pretty": entry("available", True, "yyjson_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES) measured", []),
        "mutable": entry("available", False, "yyjson_mut_* exists upstream; not benchmarked because anjson has no mutable API to compare", []),
        "pointer": entry("available", False, "yyjson pointer/iterator APIs exist upstream; not benchmarked per corpus here", []),
    }
    pending = []
    for section in ("anjson", "anlang_module", "yyjson"):
        for name, info in probe[section].items():
            if info["status"] == "pending":
                pending.append({"owner": section, "feature": name,
                                "status": "pending",
                                "detail": info["detail"],
                                "matched_symbols": info["matched_symbols"]})
    return probe, pending


def write_query_file(path: Path, queries):
    kind_map = {"TYPE": 0, "LEN": 1, "U64": 2, "I64": 3, "F64": 4,
                "BOOL": 5, "STRING": 6}
    lines = []
    for q in queries:
        lines.append(f"{kind_map[q['kind']]}\t"
                     f"{1 if q.get('bool_fallback') else 0}\t{q['path']}\n")
    path.write_text("".join(lines), encoding="utf-8")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--manifest", default=str(MANIFEST))
    ap.add_argument("--corpora-dir", default=None)
    ap.add_argument("--corpora", default="",
                    help="comma-separated corpus ids (default: all manifest entries)")
    ap.add_argument("--passes", type=int, default=3)
    ap.add_argument("--rounds", type=int, default=5)
    ap.add_argument("--json-out", default=str(BUILD / "bench_evidence.json"))
    ap.add_argument("--csv-out", default=str(BUILD / "bench_evidence_samples.csv"))
    ap.add_argument("--no-memory", action="store_true")
    ap.add_argument("--no-write", action="store_true")
    ap.add_argument("--writer-mutable", action="store_true",
                    help="run only parsed-DOM writer and mutable DOM workloads "
                         "(doc_write_compact/pretty, mut_parse_modify, mut_build)")
    args = ap.parse_args()
    if args.passes < 3 or args.rounds < 5:
        print("note: protocol uses >=3 passes x >=5 rounds; raising minimum",
              file=sys.stderr)
        args.passes = max(args.passes, 3)
        args.rounds = max(args.rounds, 5)
    if not ANLANGC.exists():
        raise SystemExit(f"anlangc missing: {ANLANGC}")
    manifest = json.loads(Path(args.manifest).read_text())
    BUILD.mkdir(parents=True, exist_ok=True)
    corpora_dir = find_corpora_dir(args.corpora_dir)
    tmp = Path(tempfile.mkdtemp(prefix="anjson-evidence-", dir=str(BUILD)))
    load_start = load_avg()
    pin = pick_cpu()
    print(f"pinned CPU: {pin[1] if pin else 'unpinned'}")
    print(f"host load average at start: {load_start}")
    print(f"corpora dir: {corpora_dir}")

    # ---- Resolve corpora and verify integrity ----
    def resolve_corpus(spec):
        if spec.get("file") is None:
            gen = spec.get("generator", "")
            bdp = load_bdp()
            if gen.endswith("make_doc_34k"):
                data = bdp.make_doc_34k()
            elif gen.endswith("make_doc_5mb"):
                data = bdp.make_doc_5mb()
            else:
                return None, f"unknown generator {gen}"
            if len(data) != spec["bytes"] or hashlib.sha256(data).hexdigest() != spec["sha256"]:
                return None, "generated fixture sha256/bytes mismatch vs manifest"
            p = tmp / f"{spec['id']}.json"
            p.write_bytes(data)
            return p, None
        p = corpora_dir / spec["file"]
        if not p.is_file():
            return None, (f"missing {p}; run python3 tests/bench/fetch_corpora.py "
                          f"(expected {spec['bytes']} bytes, sha256 {spec['sha256']})")
        digest = sha256_file(p)
        if p.stat().st_size != spec["bytes"] or digest != spec["sha256"]:
            return None, (f"integrity mismatch for {p}: bytes "
                          f"{p.stat().st_size}/{spec['bytes']}, sha256 "
                          f"{digest}/{spec['sha256']}")
        return p, None

    selected = []
    skipped_corpora = []
    anomalies = []
    wanted = [x.strip() for x in args.corpora.split(",") if x.strip()]
    corpus_ids = [c["id"] for c in manifest["corpora"]]
    if wanted:
        bad = [x for x in wanted if x not in corpus_ids]
        if bad:
            raise SystemExit(f"unknown corpus id(s): {bad}")
    for spec in manifest["corpora"]:
        if wanted and spec["id"] not in wanted:
            continue
        p, err = resolve_corpus(spec)
        if err:
            skipped_corpora.append({"id": spec["id"], "reason": err})
            anomalies.append({"kind": "corpus_skipped", "corpus": spec["id"],
                              "detail": err})
            continue
        selected.append((spec, p))
    if skipped_corpora:
        print("skipped corpora:")
        for s in skipped_corpora:
            print(f"  {s['id']}: {s['reason']}")
    if not selected:
        raise SystemExit("no corpora available")

    # ---- Build libraries and drivers ----
    clang = os.environ.get("ANLANG_CLANG", "clang")
    lib_base = BUILD / "libanjson.so"
    lib_native = BUILD / "libanjson_native.so"
    compile_cmd([str(ANLANGC), "build", "--shared", str(ROOT / "src" / "capi.anl"),
                 "-o", str(lib_base)])
    compile_cmd([str(ANLANGC), "build", "--shared", "--cpu", "native",
                 str(ROOT / "src" / "capi.anl"), "-o", str(lib_native)])
    native_libdir = tmp / "lib_native"
    native_libdir.mkdir()
    os.symlink(lib_native.resolve(), native_libdir / "libanjson.so")
    anjson_driver = tmp / "bench_evidence_anjson"
    compile_cmd([
        clang, "-std=c11", "-O3", "-march=native", "-Wall", "-Wextra",
        f"-I{ROOT / 'include'}", f"-I{EVID_DIR}",
        str(EVID_DIR / "bench_evidence_anjson.c"),
        "-L", str(BUILD), "-lanjson", "-lm", "-o", str(anjson_driver),
    ])
    anl_direct = tmp / "bench_anl_direct"
    compile_cmd([
        str(ANLANGC), "build", str(ROOT / "tests" / "bench" / "corpora" /
                                    "bench_anl_direct.anl"),
        "-o", str(anl_direct), "--cpu", "native",
    ])
    anl_writer = tmp / "bench_evidence_anl_writer"
    compile_cmd([
        str(ANLANGC), "build", str(EVID_DIR / "bench_evidence_anl_writer.anl"),
        "-o", str(anl_writer), "--cpu", "native",
    ])
    anl_mem = tmp / "anl_mem_probe"
    compile_cmd([
        str(ANLANGC), "build", str(ROOT / "tests" / "bench" / "corpora" /
                                    "anl_mem_probe.anl"),
        "-o", str(anl_mem), "--cpu", "native",
    ])
    yy_src = find_yyjson_src()
    yy_bin = yy_lto = None
    yy_sha = {}
    if yy_src:
        yy_sha = {
            "yyjson.c": sha256_file(yy_src / "yyjson.c"),
            "yyjson.h": sha256_file(yy_src / "yyjson.h"),
        }
        yy_bin = tmp / "bench_evidence_yyjson"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", "-Wall", "-Wextra",
            f"-I{yy_src}", f"-I{EVID_DIR}",
            str(EVID_DIR / "bench_evidence_yyjson.c"),
            str(yy_src / "yyjson.c"), "-lm", "-o", str(yy_bin),
        ])
        yy_lto = tmp / "bench_evidence_yyjson_lto"
        compile_cmd([
            clang, "-std=c11", "-O3", "-march=native", "-flto",
            "-Wall", "-Wextra", f"-I{yy_src}", f"-I{EVID_DIR}",
            str(EVID_DIR / "bench_evidence_yyjson.c"),
            str(yy_src / "yyjson.c"), "-lm", "-o", str(yy_lto),
        ])
    else:
        print("yyjson source not found; yyjson configurations skipped")

    def anjson_env(libdir):
        env = dict(ENV)
        ld = str(libdir)
        if env.get("LD_LIBRARY_PATH"):
            ld += ":" + env["LD_LIBRARY_PATH"]
        env["LD_LIBRARY_PATH"] = ld
        return env

    env_base = anjson_env(BUILD)
    env_native = anjson_env(native_libdir)

    symbols = get_symbols(lib_base)
    source_text = (ROOT / "src" / "anjson.anl").read_text(encoding="utf-8", errors="replace")
    probe, pending = feature_probe(lib_base, symbols, source_text)
    lib_hashes = {
        "libanjson_baseline_so": sha256_file(lib_base),
        "libanjson_native_so": sha256_file(lib_native),
        **yy_sha,
    }

    if args.writer_mutable:
        if yy_bin is None or yy_src is None:
            raise SystemExit("yyjson source not found; writer/mutable comparison needs it")
        wm_configs = [
            {"id": "anjson-capi-baseline",
             "label": "C -> anjson C API (baseline)",
             "kind": "anjson", "driver": anjson_driver, "env": env_base,
             "variant": "default",
             "compile": "anlangc build --shared src/capi.anl -o build/libanjson.so; "
                        "driver clang -std=c11 -O3 -march=native"},
            {"id": "anjson-capi-native",
             "label": "C -> anjson C API (native)",
             "kind": "anjson", "driver": anjson_driver, "env": env_native,
             "variant": "default",
             "compile": "anlangc build --shared --cpu native src/capi.anl "
                        "-o build/libanjson_native.so; driver clang -O3 -march=native"},
            {"id": "yyjson-native",
             "label": "C -> yyjson native (-O3 -march=native)",
             "kind": "yyjson", "driver": yy_bin, "env": None,
             "variant": "default",
             "compile": "clang -std=c11 -O3 -march=native bench_evidence_yyjson.c yyjson.c"},
        ]

        def run_wm_cmd(cfg, mode, path, iters, warm):
            if cfg["kind"] == "anjson":
                cmd = [str(cfg["driver"]), mode, str(path), "-",
                       str(iters), str(warm), str(args.rounds)]
            else:
                cmd = [str(cfg["driver"]), mode, str(path), "-",
                       str(iters), str(warm), str(args.rounds), cfg["variant"], "0"]
            if pin:
                cmd = [pin[0], "-c", pin[1]] + cmd
            r = run_capture(cmd, env=cfg["env"], timeout=1800)
            return parse_rows(r.stdout, args.rounds)

        wm_csv = []
        wm_anomalies = []

        def record_wm_csv(cid, category, workload, cfg, pass_idx, round_idx,
                          nbytes, iters, row):
            wm_csv.append({
                "corpus": cid, "category": category, "workload": workload,
                "config": cfg["id"], "kind": cfg["kind"],
                "variant": cfg.get("variant", ""),
                "pass": pass_idx, "round": round_idx, "iters": iters,
                "bytes": nbytes,
                "parse_ns_sum": row["parse_ns_sum"],
                "free_ns_sum": row["free_ns_sum"],
                "query_ns_sum": 0,
                "copy_ns_sum": row["copy_ns_sum"],
                "write_ns_sum": row["access_ns_sum"],
                "ok": row["ok"], "root_chk": 0,
                "query_chk": row["query_chk"],
                "out_len": row["out_len"], "out_hash": row["out_hash"],
            })

        def summarize_wm_rows(rows, iters, workload):
            p = stats_from_sums([r["parse_ns_sum"] for r in rows], iters)
            w = stats_from_sums([r["access_ns_sum"] for r in rows], iters)
            f = stats_from_sums([r["free_ns_sum"] for r in rows], iters)
            o = stats_from_sums([r["copy_ns_sum"] for r in rows], iters)
            pw = stats_add(p, w)
            total = stats_add(stats_add(pw, f), o)
            if workload.startswith("mut_"):
                build = p
                write = w
                return {"build_plus_modify": build, "write": write,
                        "write_free": stats_add(w, f),
                        "free_doc": f, "free_output": o,
                        "build_write_free_all": total}
            return {"parse": p, "write": w, "parse_write": pw,
                    "free_doc": f, "free_output": o,
                    "parse_write_free_all": total}

        wm_out = {"workloads": {}, "mutable_build": {}}

        def run_corpus_wm_workload(workload, cid, category, p, nbytes, iters, warm):
            pass_rows = {c["id"]: [] for c in wm_configs}
            for pass_idx in range(args.passes):
                order = wm_configs if pass_idx % 2 == 0 else list(reversed(wm_configs))
                for cfg in order:
                    rows = run_wm_cmd(cfg, workload, p, iters, warm)
                    pass_rows[cfg["id"]].append(rows)
                    for ri, row in enumerate(rows):
                        record_wm_csv(cid, category, workload, cfg, pass_idx, ri,
                                      nbytes, iters, row)
                        if row["ok"] != iters:
                            wm_anomalies.append({
                                "kind": "ok_count", "corpus": cid,
                                "workload": workload, "config": cfg["id"],
                                "pass": pass_idx, "round": ri,
                                "ok": row["ok"], "iters": iters})
            cfgs_out = {}
            for cfg in wm_configs:
                flat = [r for prow in pass_rows[cfg["id"]] for r in prow]
                st = summarize_wm_rows(flat, iters, workload)
                lens = {r["out_len"] for r in flat}
                hashes = {r["out_hash"] for r in flat if r["out_hash"] != 0}
                if len(lens) != 1:
                    wm_anomalies.append({"kind": "output_length_changed",
                                         "corpus": cid, "workload": workload,
                                         "config": cfg["id"], "values": sorted(lens)})
                if len(hashes) > 1:
                    wm_anomalies.append({"kind": "output_hash_changed",
                                         "corpus": cid, "workload": workload,
                                         "config": cfg["id"], "values": sorted(hashes)})
                out_len = flat[0]["out_len"]
                out_hash = flat[0]["out_hash"]
                cfgs_out[cfg["id"]] = {
                    "label": cfg["label"], "kind": cfg["kind"],
                    "variant": cfg.get("variant"), "compile": cfg["compile"],
                    **st,
                    "output": {"bytes": out_len, "fnv1a64": out_hash},
                    "n_round_samples": len(flat),
                    "passes_rounds": [
                        [{k: r[k] for k in ROW_KEYS} for r in prow]
                        for prow in pass_rows[cfg["id"]]],
                }
            cross = {}
            an = cfgs_out["anjson-capi-native"]["output"]
            yy = cfgs_out["yyjson-native"]["output"]
            cross["anjson_native_vs_yyjson_native"] = {
                "anjson_bytes": an["bytes"], "anjson_fnv1a64": an["fnv1a64"],
                "yyjson_bytes": yy["bytes"], "yyjson_fnv1a64": yy["fnv1a64"],
                "bytes_and_fnv_equal": (an["bytes"] == yy["bytes"] and
                                        an["fnv1a64"] == yy["fnv1a64"]),
            }
            if not cross["anjson_native_vs_yyjson_native"]["bytes_and_fnv_equal"]:
                wm_anomalies.append({"kind": "output_mismatch_cross_backend",
                                     "corpus": cid, "workload": workload,
                                     "anjson": an, "yyjson": yy})
            base = cfgs_out["anjson-capi-baseline"]["output"]
            anjson_outputs_equal = (base["bytes"] == an["bytes"] and
                                    base["fnv1a64"] == an["fnv1a64"])
            cross["anjson_baseline_vs_native"] = {
                "bytes_and_fnv_equal": anjson_outputs_equal}
            if not anjson_outputs_equal:
                wm_anomalies.append({"kind": "output_mismatch_anjson_profiles",
                                     "corpus": cid, "workload": workload})
            ratios = {}
            for cfgid in ("anjson-capi-baseline", "anjson-capi-native"):
                key = "parse_write" if not workload.startswith("mut_") else "build_write_free_all"
                if workload.startswith("mut_"):
                    key_cmp = "build_write_free_all"
                else:
                    key_cmp = "parse_write"
                ratios[cfgid] = {
                    "vs_yyjson_native": {
                        "parse_write": ratio_pair(
                            cfgs_out[cfgid].get("parse_write"),
                            cfgs_out["yyjson-native"].get("parse_write")),
                        "write": ratio_pair(
                            cfgs_out[cfgid].get("write"),
                            cfgs_out["yyjson-native"].get("write")),
                        "parse": ratio_pair(
                            cfgs_out[cfgid].get("parse"),
                            cfgs_out["yyjson-native"].get("parse")),
                        "build_write_free_all": ratio_pair(
                            cfgs_out[cfgid].get("build_write_free_all"),
                            cfgs_out["yyjson-native"].get("build_write_free_all")),
                    }
                }
            wm_out["workloads"].setdefault(workload, {})[cid] = {
                "category": category, "bytes": nbytes, "iters": iters,
                "warmup": warm, "configs": cfgs_out,
                "cross_backend_output": cross, "ratios": ratios,
            }
            print(f"  {workload} {cid}: "
                  + ", ".join(
                      f"{k}={cfgs_out[k]['write']['median_ns_per_op']:.0f}ns"
                      for k in cfgs_out)
                  + f" equal={cross['anjson_native_vs_yyjson_native']['bytes_and_fnv_equal']}")

        for spec, p in selected:
            cid = spec["id"]
            nbytes = spec["bytes"]
            category = spec.get("category", "representative")
            iters = spec["bench"]["iters"]
            warm = spec["bench"]["warmup"]
            for workload in ("doc_write_compact", "doc_write_pretty",
                             "mut_parse_modify"):
                run_corpus_wm_workload(workload, cid, category, p, nbytes,
                                       iters, warm)

        # synthetic mutable build/modify/write workload (50-item /json object)
        mb_iters = 200
        mb_warm = 20
        mb_pass_rows = {c["id"]: [] for c in wm_configs}
        dummy_path = next(p for _, p in selected)
        for pass_idx in range(args.passes):
            order = wm_configs if pass_idx % 2 == 0 else list(reversed(wm_configs))
            for cfg in order:
                rows = run_wm_cmd(cfg, "mut_build", dummy_path, mb_iters, mb_warm)
                mb_pass_rows[cfg["id"]].append(rows)
                for ri, row in enumerate(rows):
                    record_wm_csv("mut_build", "synthetic", "mut_build", cfg,
                                  pass_idx, ri, 0, mb_iters, row)
                    if row["ok"] != mb_iters:
                        wm_anomalies.append({
                            "kind": "ok_count", "corpus": "mut_build",
                            "workload": "mut_build", "config": cfg["id"],
                            "pass": pass_idx, "round": ri,
                            "ok": row["ok"], "iters": mb_iters})
        mb_cfgs = {}
        for cfg in wm_configs:
            flat = [r for prow in mb_pass_rows[cfg["id"]] for r in prow]
            st = summarize_wm_rows(flat, mb_iters, "mut_build")
            lens = {r["out_len"] for r in flat}
            hashes = {r["out_hash"] for r in flat if r["out_hash"] != 0}
            if len(lens) != 1 or len(hashes) > 1:
                wm_anomalies.append({"kind": "mut_build_output_changed",
                                     "config": cfg["id"]})
            mb_cfgs[cfg["id"]] = {
                "label": cfg["label"], "kind": cfg["kind"], "compile": cfg["compile"],
                **st,
                "output": {"bytes": flat[0]["out_len"],
                           "fnv1a64": flat[0]["out_hash"]},
                "n_round_samples": len(flat),
                "passes_rounds": [
                    [{k: r[k] for k in ROW_KEYS} for r in prow]
                    for prow in mb_pass_rows[cfg["id"]]],
            }
        mb_cross = {}
        an = mb_cfgs["anjson-capi-native"]["output"]
        yy = mb_cfgs["yyjson-native"]["output"]
        mb_cross["anjson_native_vs_yyjson_native"] = {
            "anjson_bytes": an["bytes"], "anjson_fnv1a64": an["fnv1a64"],
            "yyjson_bytes": yy["bytes"], "yyjson_fnv1a64": yy["fnv1a64"],
            "bytes_and_fnv_equal": (an["bytes"] == yy["bytes"] and
                                    an["fnv1a64"] == yy["fnv1a64"]),
        }
        if not mb_cross["anjson_native_vs_yyjson_native"]["bytes_and_fnv_equal"]:
            wm_anomalies.append({"kind": "mut_build_output_mismatch",
                                 "anjson": an, "yyjson": yy})
        wm_out["mutable_build"] = {
            "description": "synthetic /json-shaped object with 50 keys of mixed "
                           "types, modified (remove/re-add key, array set/append/"
                           "insert, nested add, new tail key) then serialized compactly",
            "iters": mb_iters, "warmup": mb_warm,
            "configs": mb_cfgs, "cross_backend_output": mb_cross,
            "ratios": {
                cfgid: {
                    "vs_yyjson_native": {
                        "build_plus_modify": ratio_pair(
                            mb_cfgs[cfgid].get("build_plus_modify"),
                            mb_cfgs["yyjson-native"].get("build_plus_modify")),
                        "write": ratio_pair(
                            mb_cfgs[cfgid].get("write"),
                            mb_cfgs["yyjson-native"].get("write")),
                        "build_write_free_all": ratio_pair(
                            mb_cfgs[cfgid].get("build_write_free_all"),
                            mb_cfgs["yyjson-native"].get("build_write_free_all")),
                    }
                }
                for cfgid in ("anjson-capi-baseline", "anjson-capi-native")
            },
        }

        load_end = load_avg()
        clang_version = cmd_version([clang, "--version"])
        anlangc_version = cmd_version([str(ANLANGC), "--version"])
        try:
            git_head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=str(ROOT),
                                      stdout=subprocess.PIPE,
                                      stderr=subprocess.DEVNULL,
                                      timeout=10).stdout.decode().strip()
        except Exception:
            git_head = None
        cpu_model = None
        try:
            for ln in Path("/proc/cpuinfo").read_text().splitlines():
                if ln.startswith("model name"):
                    cpu_model = ln.split(":", 1)[1].strip()
                    break
        except Exception:
            pass
        wm_result = {
            "method": {
                "harness": "tests/bench/bench_evidence.py --writer-mutable",
                "manifest": str(Path(args.manifest).resolve().relative_to(ROOT))
                            if Path(args.manifest).resolve().is_relative_to(ROOT)
                            else args.manifest,
                "host": platform.platform(), "cpu_model": cpu_model,
                "logical_cpus": os.cpu_count(),
                "python": platform.python_version(),
                "pinned_cpu": pin[1] if pin else None,
                "taskset": bool(pin),
                "passes": args.passes, "rounds_per_pass": args.rounds,
                "total_round_samples_per_config": args.passes * args.rounds,
                "order": "alternating configuration order per pass (reversed on odd passes)",
                "percentile_method": "linear interpolation over sorted per-round samples ((n-1)*p/100)",
                "load_avg_start": load_start, "load_avg_end": load_end,
                "git_head": git_head,
                "clang": clang, "clang_version": clang_version,
                "anlangc": str(ANLANGC), "anlangc_version": anlangc_version,
                "std": str(STD), "yyjson_source": str(yy_src),
                "rlimit_as_soft": resource.getrlimit(resource.RLIMIT_AS)[0],
                "library_sha256": lib_hashes,
                "build_commands": {
                    "anjson_capi_baseline": "anlangc build --shared src/capi.anl -o build/libanjson.so",
                    "anjson_capi_native": "anlangc build --shared --cpu native src/capi.anl -o build/libanjson_native.so",
                    "anjson_driver": "clang -std=c11 -O3 -march=native -Iinclude -Itests/bench/evidence tests/bench/evidence/bench_evidence_anjson.c -Lbuild -lanjson -lm",
                    "yyjson_native": "clang -std=c11 -O3 -march=native -I<yyjson/src> -Itests/bench/evidence tests/bench/evidence/bench_evidence_yyjson.c <yyjson/src>/yyjson.c -lm",
                },
                "workloads": {
                    "doc_write_compact":
                        "parse + anjson_doc_write(flags=0) vs parse + yyjson_write(flags=0); "
                        "parse and write timed separately; output length/FNV checked each round",
                    "doc_write_pretty":
                        "parse + anjson_doc_write(ANJSON_WRITE_PRETTY_TWO_SPACES) vs "
                        "parse + yyjson_write(YYJSON_WRITE_PRETTY_TWO_SPACES); "
                        "parse and write timed separately; output checked each round",
                    "mut_parse_modify":
                        "parse into mutable DOM (anjson_mut_parse vs yyjson_read + "
                        "yyjson_doc_mut_copy) + identical modify probe (add nested object "
                        "with int/string/array, array set/insert/remove) + write compact + free",
                    "mut_build":
                        "construct synthetic 50-key mixed-type object, modify it, serialize "
                        "compact, free; same operations in anjson_mut_* and yyjson_mut_*",
                },
                "iters": {spec["id"]: {"iters": spec["bench"]["iters"],
                                       "warmup": spec["bench"]["warmup"]}
                          for spec, _ in selected},
                "mutable_build_iters": {"iters": mb_iters, "warmup": mb_warm},
            },
            **wm_out,
            "skipped_corpora": skipped_corpora,
            "anomalies": wm_anomalies,
            "limitations": [
                "Representative conclusions use only category=standard/representative corpora.",
                "anjson mutable parse constructs the mutable DOM from its parsed document; "
                "yyjson reads an immutable document and calls yyjson_doc_mut_copy, because "
                "yyjson has no direct mutable parse entry point.",
                "mut_parse_modify appends a deterministic probe subtree to the root so both "
                "libraries perform identical API calls; object put ordering semantics differ "
                "between libraries for existing keys, so existing keys are not replaced.",
                "Output bytes/FNV are compared across backends for every workload and must be equal.",
                "Python driver additionally reads/writes files and parses integers; system noise "
                "and host background load affect absolute timings; raw rounds are recorded.",
            ],
        }
        json_out = Path(args.json_out)
        json_out.parent.mkdir(parents=True, exist_ok=True)
        json_out.write_text(json.dumps(wm_result, indent=2) + "\n")
        csv_out = Path(args.csv_out)
        csv_out.parent.mkdir(parents=True, exist_ok=True)
        with open(csv_out, "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=CSV_FIELDS)
            w.writeheader()
            for row in wm_csv:
                w.writerow(row)
        print(f"\nwrote {json_out} ({json_out.stat().st_size} bytes) and "
              f"{csv_out} ({len(wm_csv)} rows)")
        print(f"anomalies: {len(wm_anomalies)}")
        if wm_anomalies:
            print("first anomalies:", json.dumps(wm_anomalies[:10], indent=2))
        shutil.rmtree(tmp, ignore_errors=True)
        return

    # ---- Turn manifest queries into per-corpus query TSV files ----
    qfiles = {}
    compositions = {}
    corpus_meta = {}
    for spec, p in selected:
        cid = spec["id"]
        qf = tmp / f"queries_{cid}.tsv"
        write_query_file(qf, spec["queries"])
        qfiles[cid] = qf
        data = p.read_bytes()
        compositions[cid] = analyze_corpus_bytes(data)
        corpus_meta[cid] = {
            "id": cid,
            "category": spec.get("category", "representative"),
            "representative": bool(spec.get("representative", True)),
            "file": spec.get("file"),
            "bytes": spec["bytes"],
            "sha256": spec["sha256"],
            "source": spec.get("source", {}),
            "license": spec.get("license"),
            "structure": spec.get("structure"),
            "iters": spec["bench"]["iters"],
            "warmup": spec["bench"]["warmup"],
            "queries": spec["queries"],
        }
        print(f"corpus {cid}: {len(data)} bytes, category={corpus_meta[cid]['category']}, "
              f"iters={spec['bench']['iters']} warmup={spec['bench']['warmup']}")

    # ---- Configurations ----
    read_configs = [
        {
            "id": "anjson-capi-baseline", "label": "C -> anjson C API (baseline)",
            "kind": "anjson", "driver": anjson_driver, "env": env_base,
            "variant": "default",
            "compile": "anlangc build --shared src/capi.anl -o build/libanjson.so; "
                       "driver clang -std=c11 -O3 -march=native",
            "allocator": "AnLang runtime allocator; anjson_parse copies input",
        },
        {
            "id": "anjson-capi-native", "label": "C -> anjson C API (native)",
            "kind": "anjson", "driver": anjson_driver, "env": env_native,
            "variant": "default",
            "compile": "anlangc build --shared --cpu native src/capi.anl "
                       "-o build/libanjson_native.so; driver clang -O3 -march=native",
            "allocator": "AnLang runtime allocator; anjson_parse copies input",
        },
        {
            "id": "anjson-capi-insitu",
            "label": "C -> anjson C API INSITU (copy per iteration)",
            "kind": "anjson", "driver": anjson_driver, "env": env_native,
            "variant": "insitu",
            "compile": "same binary as anjson-capi-native; runtime anjson_parse_insitu",
            "allocator": "AnLang runtime allocator; mutable input copy timed "
                         "separately and included in totals",
        },
        {
            "id": "anjson-capi-pool",
            "label": "C -> anjson C API pool arena",
            "kind": "anjson", "driver": anjson_driver, "env": env_native,
            "variant": "pool",
            "compile": "same binary as anjson-capi-native; runtime "
                       "anjson_pool_init / anjson_pool_parse",
            "allocator": "caller-provided pool arena "
                         "(measured minimum + 4096 bytes)",
        },
        {
            "id": "anlang-direct", "label": "AnLang -> anjson direct (--cpu native)",
            "kind": "anlang", "driver": anl_direct, "env": None,
            "variant": "default",
            "compile": "anlangc build tests/bench/corpora/bench_anl_direct.anl "
                       "--cpu native",
            "allocator": "AnLang runtime allocator; parse_result pins input zero-copy",
        },
    ]
    if yy_src:
        read_configs += [
            {
                "id": "yyjson-native", "label": "C -> yyjson native (-O3 -march=native)",
                "kind": "yyjson", "driver": yy_bin, "env": None,
                "variant": "default",
                "compile": "clang -std=c11 -O3 -march=native bench_evidence_yyjson.c yyjson.c",
                "allocator": "YYJSON_DEFAULT_ALLOCATOR; non-insitu read copies input",
            },
            {
                "id": "yyjson-native-lto", "label": "C -> yyjson native (-flto)",
                "kind": "yyjson", "driver": yy_lto, "env": None,
                "variant": "default",
                "compile": "clang -std=c11 -O3 -march=native -flto bench_evidence_yyjson.c yyjson.c",
                "allocator": "YYJSON_DEFAULT_ALLOCATOR; non-insitu read copies input",
            },
            {
                "id": "yyjson-insitu", "label": "C -> yyjson INSITU (copy per iteration)",
                "kind": "yyjson", "driver": yy_bin, "env": None,
                "variant": "insitu",
                "compile": "same binary as yyjson-native; runtime YYJSON_READ_INSITU",
                "allocator": "YYJSON_DEFAULT_ALLOCATOR; mutable copy timed separately and included in totals",
            },
            {
                "id": "yyjson-pool", "label": "C -> yyjson pool allocator",
                "kind": "yyjson", "driver": yy_bin, "env": None,
                "variant": "pool",
                "compile": "same binary as yyjson-native; runtime yyjson_alc_pool_init",
                "allocator": "yyjson_alc_pool_init over preallocated buffer "
                             "(measured minimum + 4096 bytes)",
            },
        ]
    ll = [(c["id"], c["label"]) for c in read_configs]
    # Writer configs reuse read_configs drivers plus AnLang direct writers.
    write_compact_extra = []
    write_pretty_extra = []
    if True:
        write_compact_extra.append({
            "id": "anlang-direct-minify",
            "label": "AnLang -> anjson direct minify_or (--cpu native)",
            "kind": "anlang_writer", "driver": anl_writer, "op": "minify",
            "env": None, "variant": "anlang_minify",
            "compile": "anlangc build tests/bench/evidence/bench_evidence_anl_writer.anl --cpu native",
            "allocator": "AnLang runtime allocator; output string allocated per call (no explicit free API)",
        })
        write_pretty_extra.append({
            "id": "anlang-direct-pretty",
            "label": "AnLang -> anjson direct pretty_or(indent=2) (--cpu native)",
            "kind": "anlang_writer", "driver": anl_writer, "op": "pretty",
            "env": None, "variant": "anlang_pretty",
            "compile": "anlangc build tests/bench/evidence/bench_evidence_anl_writer.anl --cpu native",
            "allocator": "AnLang runtime allocator; output string allocated per call (no explicit free API)",
        })

    def configs_for_workload(workload):
        if workload == "parse":
            return list(read_configs)
        if workload == "access":
            return [c for c in read_configs if c["kind"] in ("anjson", "yyjson")]
        if workload == "write_compact":
            out = []
            for c in read_configs:
                if c["kind"] == "anjson":
                    if c.get("variant", "default") != "default":
                        continue
                    d = dict(c)
                    d["id"] = c["id"] + "-minify"
                    d["label"] = c["label"] + " minify"
                    out.append(d)
                elif c["kind"] == "yyjson":
                    d = dict(c)
                    d["id"] = c["id"] + "-write"
                    d["label"] = c["label"] + " write"
                    out.append(d)
            out.extend(write_compact_extra)
            return out
        if workload == "write_pretty":
            out = []
            for c in read_configs:
                if c["kind"] == "yyjson":
                    d = dict(c)
                    d["id"] = c["id"] + "-pretty"
                    d["label"] = c["label"] + " pretty"
                    out.append(d)
            out.extend(write_pretty_extra)
            return out
        return []

    def mode_for(workload, cfg):
        if workload in ("parse", "access"):
            return workload
        if workload == "write_compact":
            if cfg["kind"] == "anjson":
                return "stringify"
            if cfg["kind"] == "yyjson":
                return "stringify"
            return cfg["op"]
        if workload == "write_pretty":
            if cfg["kind"] == "yyjson":
                return "stringify_pretty"
            return cfg["op"]
        raise ValueError(workload)

    # ---- Pool minimum sizes (yyjson and anjson use the same headroom) ----
    pool_info = {}
    for spec, p in selected:
        cid = spec["id"]
        info = {"headroom_bytes": POOL_HEADROOM}
        if yy_src:
            r = run_capture([str(yy_bin), "poolmin", str(p)], timeout=300)
            toks = r.stdout.decode().split()
            if len(toks) != 2 or toks[0] != "min_pool_bytes":
                raise SystemExit(f"unexpected yyjson poolmin output for {cid}: {r.stdout!r}")
            min_pool = int(toks[1])
            info["min_pool_bytes"] = min_pool
            info["allocated_pool_bytes"] = min_pool + POOL_HEADROOM
            info["yyjson"] = {
                "min_pool_bytes": min_pool,
                "allocated_pool_bytes": min_pool + POOL_HEADROOM,
                "headroom_bytes": POOL_HEADROOM,
            }
        r = run_capture([str(anjson_driver), "poolmin", str(p)],
                        env=env_base, timeout=300)
        toks = r.stdout.decode().split()
        if len(toks) != 2 or toks[0] != "min_pool_bytes":
            raise SystemExit(f"unexpected anjson poolmin output for {cid}: {r.stdout!r}")
        an_min = int(toks[1])
        info["anjson"] = {
            "min_pool_bytes": an_min,
            "allocated_pool_bytes": an_min + POOL_HEADROOM,
            "headroom_bytes": POOL_HEADROOM,
        }
        pool_info[cid] = info
        print(f"pool {cid}: anjson_min={an_min} "
              f"anjson_allocated={an_min + POOL_HEADROOM}"
              + (f" yyjson_min={info['min_pool_bytes']} "
                 f"yyjson_allocated={info['allocated_pool_bytes']}"
                 if yy_src else ""))

    def run_timed(cid, spec, cfg, workload, pass_idx):
        iters = spec["bench"]["iters"]
        warm = spec["bench"]["warmup"]
        file_path = dict((s["id"], p) for s, p in selected)[cid]
        qf = qfiles[cid]
        pool_bytes = pool_info.get(cid, {}).get("allocated_pool_bytes", 0)
        an_pool_bytes = pool_info.get(cid, {}).get("anjson", {}).get(
            "allocated_pool_bytes", 0)
        mode = mode_for(workload, cfg)
        if cfg["kind"] == "anjson":
            cfg_pb = an_pool_bytes if cfg.get("variant") == "pool" else 0
            cmd = [str(cfg["driver"]), mode, str(file_path), str(qf),
                   str(iters), str(warm), str(args.rounds),
                   cfg.get("variant", "default"), str(cfg_pb)]
        elif cfg["kind"] == "yyjson":
            cmd = [str(cfg["driver"]), mode, str(file_path), str(qf),
                   str(iters), str(warm), str(args.rounds), cfg["variant"],
                   str(pool_bytes if cfg["variant"] == "pool" else 0)]
        elif cfg["kind"] == "anlang":
            cmd = [str(cfg["driver"]), str(file_path), str(iters), str(warm),
                   str(args.rounds)]
        elif cfg["kind"] == "anlang_writer":
            cmd = [str(cfg["driver"]), cfg["op"], str(file_path), str(iters),
                   str(warm), str(args.rounds)]
        else:
            raise ValueError(cfg["kind"])
        if pin:
            cmd = [pin[0], "-c", pin[1]] + cmd
        r = run_capture(cmd, env=cfg["env"], timeout=900)
        token_lines = cfg["kind"] in ("anlang", "anlang_writer")
        rows = parse_rows(r.stdout, args.rounds, token_lines=token_lines)
        return rows

    def emit_anlang_writer(cid, file_path, op):
        r = run_capture([str(anl_writer), op, str(file_path), "1", "0", "1", "emit"],
                        timeout=600)
        data = r.stdout
        if data == b"EVIDENCE_WRITER_FALLBACK":
            anomalies.append({"kind": "writer_fallback", "corpus": cid, "op": op})
        return {
            "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "fnv1a64": fnv1a64(data),
            "verified_by": "emit stdout hash; timed rounds checked output length and ok count",
            "op": op,
        }

    def collect_rows_stats(rows, iters, workload, cfg):
        if workload in ("parse", "access"):
            p = stats_from_sums([r["parse_ns_sum"] for r in rows], iters)
            f = stats_from_sums([r["free_ns_sum"] for r in rows], iters)
            c = stats_from_sums([r["copy_ns_sum"] for r in rows], iters)
            incl = stats_add(p, c)
            pf = stats_add(incl, f)
            out = {"parse": p, "free": f, "copy": c,
                   "parse_incl_copy": incl, "parse_free": pf}
            if workload == "access":
                q = stats_from_sums([r["access_ns_sum"] for r in rows], iters)
                out["query"] = q
                out["parse_query_free"] = stats_add(pf, q)
            return out
        # writer workloads: parse_ns_sum column carries write time.
        w = stats_from_sums([r["parse_ns_sum"] for r in rows], iters)
        f = stats_from_sums([r["free_ns_sum"] for r in rows], iters)
        return {"write": w, "free": f, "write_free": stats_add(w, f)}

    csv_rows = []

    def record_csv(cid, category, workload, cfg, pass_idx, round_idx, p_bytes, iters, row):
        csv_rows.append({
            "corpus": cid, "category": category, "workload": workload,
            "config": cfg["id"], "kind": cfg["kind"], "variant": cfg.get("variant", ""),
            "pass": pass_idx, "round": round_idx, "iters": iters,
            "bytes": p_bytes,
            "parse_ns_sum": row["parse_ns_sum"] if workload in ("parse", "access") else 0,
            "free_ns_sum": row["free_ns_sum"],
            "query_ns_sum": row["access_ns_sum"] if workload == "access" else 0,
            "copy_ns_sum": row["copy_ns_sum"],
            "write_ns_sum": row["parse_ns_sum"] if workload.startswith("write") else 0,
            "ok": row["ok"], "root_chk": row["root_chk"],
            "query_chk": row["query_chk"], "out_len": row["out_len"],
            "out_hash": row["out_hash"],
        })

    bench_out = {}
    memory_out = {}

    for spec, p in selected:
        cid = spec["id"]
        iters = spec["bench"]["iters"]
        warm = spec["bench"]["warmup"]
        nbytes = spec["bytes"]
        category = corpus_meta[cid]["category"]
        corpus_res = {
            "id": cid, "category": category,
            "representative": corpus_meta[cid]["representative"],
            "bytes": nbytes, "iters": iters, "warmup": warm,
            "workloads": {}, "anomalies": [],
        }
        print(f"\n== corpus {cid} ({nbytes} bytes, {category}, "
              f"iters={iters}, {args.passes} passes x {args.rounds} rounds) ==")

        # -------- parse / access --------
        for workload in ("parse", "access"):
            active = configs_for_workload(workload)
            if not active:
                continue
            pass_data = {c["id"]: [] for c in active}
            all_samples = {c["id"]: [] for c in active}
            root_vals = set()
            query_vals = set()
            for pass_idx in range(args.passes):
                order = active if pass_idx % 2 == 0 else list(reversed(active))
                for cfg in order:
                    rows = run_timed(cid, spec, cfg, workload, pass_idx)
                    pass_data[cfg["id"]].append(rows)
                    for ri, row in enumerate(rows):
                        all_samples[cfg["id"]].append(row)
                        record_csv(cid, category, workload, cfg, pass_idx, ri,
                                   nbytes, iters, row)
                        if row["ok"] != iters:
                            corpus_res["anomalies"].append({
                                "kind": "ok_count", "workload": workload,
                                "config": cfg["id"], "pass": pass_idx,
                                "round": ri, "ok": row["ok"], "iters": iters,
                            })
                        if row["root_chk"]:
                            root_vals.add(row["root_chk"])
                        if workload == "access" and row["query_chk"]:
                            query_vals.add(row["query_chk"])
            out_cfg = {}
            for cfg in active:
                rows = all_samples[cfg["id"]]
                st = collect_rows_stats(rows, iters, workload, cfg)
                if workload == "access":
                    st["parse_gbps"] = gbps(nbytes, st.get("parse_incl_copy"))
                    st["total_gbps"] = gbps(nbytes, st.get("parse_query_free"))
                else:
                    st["parse_gbps"] = gbps(nbytes, st.get("parse_incl_copy"))
                    st["total_gbps"] = gbps(nbytes, st.get("parse_free"))
                out_cfg[cfg["id"]] = {
                    "label": cfg["label"], "kind": cfg["kind"],
                    "variant": cfg.get("variant"), "compile": cfg.get("compile"),
                    "allocator": cfg.get("allocator"), **st,
                    "root_checksum_per_round": rows[0]["root_chk"],
                    "query_checksum_per_round": rows[0]["query_chk"],
                    "n_round_samples": len(rows),
                    "passes_rounds": [
                        [{k: r[k] for k in ROW_KEYS} for r in prow]
                        for prow in pass_data[cfg["id"]]
                    ],
                }
            if len(root_vals) > 1:
                corpus_res["anomalies"].append({
                    "kind": "root_checksum_mismatch", "workload": workload,
                    "values": sorted(root_vals),
                })
            if workload == "access" and len(query_vals) > 1:
                corpus_res["anomalies"].append({
                    "kind": "query_checksum_mismatch", "workload": workload,
                    "values": sorted(query_vals),
                })
            # compare parse root checksum vs access root checksum later
            corpus_res["workloads"][workload] = {
                "configs": out_cfg,
                "root_checksum_per_iter": next(iter(root_vals)) if len(root_vals) == 1 else None,
                "query_checksum_per_iter": (
                    next(iter(query_vals)) if workload == "access" and len(query_vals) == 1
                    else None),
            }
            print(f"-- {workload}: root_chk={sorted(root_vals)} "
                  f"query_chk={sorted(query_vals) if workload == 'access' else '-'}")

        # compare parse and access root checksums
        p_root = corpus_res["workloads"]["parse"]["root_checksum_per_iter"]
        a_root = corpus_res["workloads"].get("access", {}).get("root_checksum_per_iter")
        if p_root is not None and a_root is not None and p_root != a_root:
            corpus_res["anomalies"].append({
                "kind": "parse_access_root_checksum_mismatch",
                "parse": p_root, "access": a_root,
            })

        # -------- writers --------
        if not args.no_write:
            for workload in ("write_compact", "write_pretty"):
                active = configs_for_workload(workload)
                if not active:
                    continue
                pass_data = {c["id"]: [] for c in active}
                all_samples = {c["id"]: [] for c in active}
                emit_info = {}
                if workload == "write_compact":
                    emit_info["anlang-direct-minify"] = emit_anlang_writer(
                        cid, p, "minify")
                else:
                    emit_info["anlang-direct-pretty"] = emit_anlang_writer(
                        cid, p, "pretty")
                for pass_idx in range(args.passes):
                    order = active if pass_idx % 2 == 0 else list(reversed(active))
                    for cfg in order:
                        rows = run_timed(cid, spec, cfg, workload, pass_idx)
                        pass_data[cfg["id"]].append(rows)
                        for ri, row in enumerate(rows):
                            all_samples[cfg["id"]].append(row)
                            record_csv(cid, category, workload, cfg, pass_idx,
                                       ri, nbytes, iters, row)
                            if row["ok"] != iters:
                                corpus_res["anomalies"].append({
                                    "kind": "ok_count", "workload": workload,
                                    "config": cfg["id"], "pass": pass_idx,
                                    "round": ri, "ok": row["ok"], "iters": iters,
                                })
                out_cfg = {}
                backend_outputs = {}
                for cfg in active:
                    rows = all_samples[cfg["id"]]
                    st = collect_rows_stats(rows, iters, workload, cfg)
                    lens = {r["out_len"] for r in rows}
                    hashes = {r["out_hash"] for r in rows if r["out_hash"] != 0}
                    if len(lens) != 1:
                        corpus_res["anomalies"].append({
                            "kind": "output_length_changed",
                            "workload": workload, "config": cfg["id"],
                            "values": sorted(lens),
                        })
                    out_len = rows[0]["out_len"]
                    if cfg["kind"] == "anlang_writer":
                        emit = emit_info[cfg["id"]]
                        if emit["bytes"] != out_len:
                            corpus_res["anomalies"].append({
                                "kind": "anlang_writer_length_mismatch",
                                "workload": workload, "config": cfg["id"],
                                "emit_bytes": emit["bytes"], "timed_len": out_len,
                            })
                        out_hash = emit["fnv1a64"]
                        out_info = emit
                        if len(hashes) > 1:
                            corpus_res["anomalies"].append({
                                "kind": "output_hash_changed",
                                "workload": workload, "config": cfg["id"],
                                "values": sorted(hashes),
                            })
                    else:
                        if len(hashes) != 1:
                            corpus_res["anomalies"].append({
                                "kind": "output_hash_changed",
                                "workload": workload, "config": cfg["id"],
                                "values": sorted(hashes),
                            })
                        out_hash = rows[0]["out_hash"]
                        out_info = {"bytes": out_len, "fnv1a64": out_hash,
                                    "verified_by": "driver exp_hash checked every round"}
                    backend_outputs.setdefault(cfg["kind"], set()).add(
                        (out_len, out_hash))
                    st["write_gbps"] = gbps(out_len, st.get("write")) if out_len else None
                    out_cfg[cfg["id"]] = {
                        "label": cfg["label"], "kind": cfg["kind"],
                        "variant": cfg.get("variant"),
                        "compile": cfg.get("compile"),
                        "allocator": cfg.get("allocator"), **st,
                        "output": {**out_info, "bytes": out_len,
                                   "fnv1a64": out_hash},
                        "n_round_samples": len(rows),
                        "passes_rounds": [
                            [{k: r[k] for k in ROW_KEYS} for r in prow]
                            for prow in pass_data[cfg["id"]]
                        ],
                    }
                # verify within each backend kind that all configs produced same bytes/hash
                for kind, vals in backend_outputs.items():
                    if len(vals) > 1:
                        corpus_res["anomalies"].append({
                            "kind": "writer_output_mismatch_within_kind",
                            "workload": workload, "backend": kind,
                            "values": sorted((list(v) for v in vals)),
                        })
                # cross-backend output comparisons (reported, not forced equal)
                cross = {}
                an_out = None
                for cfg in active:
                    if cfg["kind"] == "anjson":
                        an_out = out_cfg[cfg["id"]]["output"]
                        break
                for cfg in active:
                    if cfg["kind"] == "anlang_writer":
                        an_out = out_cfg[cfg["id"]]["output"]
                        break
                yy_out = None
                for cfg in active:
                    if cfg["kind"] == "yyjson":
                        yy_out = out_cfg[cfg["id"]]["output"]
                        break
                if an_out and yy_out:
                    cross["anjson_vs_yyjson"] = {
                        "anjson_bytes": an_out["bytes"],
                        "anjson_fnv1a64": an_out["fnv1a64"],
                        "yyjson_bytes": yy_out["bytes"],
                        "yyjson_fnv1a64": yy_out["fnv1a64"],
                        "bytes_and_fnv_equal": (
                            an_out["bytes"] == yy_out["bytes"] and
                            an_out["fnv1a64"] == yy_out["fnv1a64"]),
                    }
                if workload == "write_compact":
                    capi = out_cfg.get("anjson-capi-baseline-minify")
                    if capi and emit_info.get("anlang-direct-minify"):
                        e = emit_info["anlang-direct-minify"]
                        same = (capi["output"]["bytes"] == e["bytes"] and
                                capi["output"]["fnv1a64"] == e["fnv1a64"])
                        cross["anjson_capi_minify_vs_anlang_minify_or"] = {
                            "anjson_capi_bytes": capi["output"]["bytes"],
                            "anjson_capi_fnv1a64": capi["output"]["fnv1a64"],
                            "anlang_bytes": e["bytes"],
                            "anlang_fnv1a64": e["fnv1a64"],
                            "bytes_and_fnv_equal": same,
                        }
                        if not same:
                            corpus_res["anomalies"].append({
                                "kind": "minify_layers_differ",
                                "detail": "anjson_minify C ABI and AnLang minify_or outputs differ",
                            })
                corpus_res["workloads"][workload] = {
                    "configs": out_cfg,
                    "cross_backend_output": cross,
                }
                print(f"-- {workload}: " + ", ".join(
                    f"{cid2}={out_cfg[cid2]['output']['bytes']}B/"
                    f"{out_cfg[cid2]['output']['fnv1a64']}"
                    for cid2 in [c["id"] for c in active]))

        # -------- memory probes --------
        if not args.no_memory:
            mem_cfgs = [
                ("anjson-capi-baseline", "anjson", "baseline"),
                ("anjson-capi-native", "anjson", "native"),
                ("anjson-capi-insitu", "anjson", "insitu"),
                ("anjson-capi-pool", "anjson", "pool"),
                ("anlang-direct", "anlang", "default"),
            ]
            if yy_src:
                mem_cfgs += [
                    ("yyjson-default", "yyjson", "default"),
                    ("yyjson-insitu", "yyjson", "insitu"),
                    ("yyjson-pool", "yyjson", "pool"),
                ]
            mem_out = {}
            for label, kind, variant in mem_cfgs:
                pb = pool_info.get(cid, {}).get("allocated_pool_bytes", 0)
                an_pb = pool_info.get(cid, {}).get("anjson", {}).get(
                    "allocated_pool_bytes", 0)
                if kind == "anjson":
                    env = env_base if variant == "baseline" else env_native
                    cmd = [str(anjson_driver), "mem", str(p), variant,
                           str(an_pb if variant == "pool" else 0)]
                elif kind == "anlang":
                    env = None
                    cmd = [str(anl_mem), str(p)]
                else:
                    env = None
                    cmd = [str(yy_bin), "mem", str(p), variant,
                           str(pb if variant == "pool" else 0)]
                rc, out, err, peak = read_vmrss_peak(cmd, env=env, timeout=300)
                if rc != 0:
                    corpus_res["anomalies"].append({
                        "kind": "memory_probe_failed", "config": label,
                        "stderr": err.decode("utf-8", "replace")[:300],
                    })
                    continue
                fields = parse_kv_tokens(out.decode("utf-8", "replace"))
                entry = {k: to_int_or_str(v) for k, v in fields.items()}
                entry["corpus"] = cid
                entry["peak_rss_kb"] = peak
                entry["configuration"] = label
                entry["variant"] = variant
                if entry.get("parse_ok") not in (1, 2):
                    corpus_res["anomalies"].append({
                        "kind": "memory_probe_parse_failed",
                        "config": label, "entry": entry,
                    })
                mem_out[label] = entry
            memory_out[cid] = mem_out

        if corpus_res["anomalies"]:
            anomalies.extend([{"corpus": cid, **a} for a in corpus_res["anomalies"]])
            print(f"  ANOMALIES for {cid}: {corpus_res['anomalies']}")
        bench_out[cid] = corpus_res

    # ---- Metadata ----
    load_end = load_avg()
    if load_end:
        print(f"\nhost load average at end: {load_end}")
    clang_version = cmd_version([clang, "--version"])
    anlangc_version = cmd_version([str(ANLANGC), "--version"])
    try:
        git_head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=str(ROOT),
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                  timeout=10).stdout.decode().strip()
    except Exception:
        git_head = None
    cpu_model = None
    try:
        for ln in Path("/proc/cpuinfo").read_text().splitlines():
            if ln.startswith("model name"):
                cpu_model = ln.split(":", 1)[1].strip()
                break
    except Exception:
        pass

    result = {
        "method": {
            "harness": "tests/bench/bench_evidence.py",
            "manifest": str(Path(args.manifest).resolve().relative_to(ROOT))
                        if Path(args.manifest).resolve().is_relative_to(ROOT)
                        else args.manifest,
            "host": platform.platform(),
            "cpu_model": cpu_model,
            "logical_cpus": os.cpu_count(),
            "python": platform.python_version(),
            "pinned_cpu": pin[1] if pin else None,
            "taskset": bool(pin),
            "passes": args.passes,
            "rounds_per_pass": args.rounds,
            "total_round_samples_per_config": args.passes * args.rounds,
            "order": "alternating configuration order per pass (reversed on odd passes)",
            "percentile_method": "linear interpolation over sorted per-round samples ((n-1)*p/100)",
            "load_avg_start": load_start,
            "load_avg_end": load_end,
            "git_head": git_head,
            "clang": clang,
            "clang_version": clang_version,
            "anlangc": str(ANLANGC),
            "anlangc_version": anlangc_version,
            "std": str(STD),
            "yyjson_source": str(yy_src) if yy_src else None,
            "rlimit_as_soft": resource.getrlimit(resource.RLIMIT_AS)[0],
            "library_sha256": lib_hashes,
            "build_commands": {
                "anjson_capi_baseline": "anlangc build --shared src/capi.anl -o build/libanjson.so",
                "anjson_capi_native": "anlangc build --shared --cpu native src/capi.anl -o build/libanjson_native.so",
                "anjson_capi_insitu": "same binary as anjson_capi_native; runtime anjson_parse_insitu",
                "anjson_capi_pool": "same binary as anjson_capi_native; runtime anjson_pool_init/anjson_pool_parse over caller arena (measured minimum + 4096 bytes)",
                "anjson_driver": "clang -std=c11 -O3 -march=native -Iinclude -Itests/bench/evidence "
                                 "tests/bench/evidence/bench_evidence_anjson.c -Lbuild -lanjson -lm",
                "anlang_direct": "anlangc build tests/bench/corpora/bench_anl_direct.anl --cpu native",
                "anlang_writer": "anlangc build tests/bench/evidence/bench_evidence_anl_writer.anl --cpu native",
                "anlang_mem_probe": "anlangc build tests/bench/corpora/anl_mem_probe.anl --cpu native",
                "yyjson_native": "clang -std=c11 -O3 -march=native -I<yyjson/src> "
                                 "-Itests/bench/evidence tests/bench/evidence/bench_evidence_yyjson.c "
                                 "<yyjson/src>/yyjson.c -lm",
                "yyjson_native_lto": "same as yyjson_native plus -flto",
                "yyjson_insitu": "same binary as yyjson_native, runtime YYJSON_READ_INSITU",
                "yyjson_pool": "same binary as yyjson_native, runtime yyjson_alc_pool_init",
            },
            "allocators": {c["id"]: c.get("allocator") for c in read_configs},
            "pool_headroom_bytes": POOL_HEADROOM,
            "copy_semantics": {
                "anjson_capi": "anjson_parse copies input bytes; anjson_minify copies input internally",
                "anjson_insitu": "benchmark copies input into mutable padded buffer per iteration; copy timed separately and included in totals; strings borrow that buffer",
                "anjson_pool": "non-insitu anjson_pool_parse copies input into the caller-provided arena; pool handle initialized per parse (like yyjson_alc_pool_init)",
                "anlang_direct": "parse_result pins caller input zero-copy; minify_or/pretty_or allocate output strings",
                "yyjson_native": "yyjson_read copies input internally; default allocator",
                "yyjson_insitu": "benchmark copies input into mutable padded buffer per iteration; copy timed separately and included in totals",
                "yyjson_pool": "non-insitu yyjson_read_opts with caller-preallocated pool allocator; input copied internally",
            },
            "feature_probe": probe,
            "pending_features": pending,
            "writer_semantics": {
                "anjson_capi_compact": "anjson_minify validates and strips whitespace from input bytes; parsed-DOM compact/pretty writer measured separately by --writer-mutable via anjson_doc_write",
                "anlang_minify_or": "validates and strips whitespace from input bytes; output verified via emit stdout hash",
                "anlang_pretty_or": "reformats validated JSON with indent=2, preserving tokens; output verified via emit stdout hash",
                "yyjson_compact": "yyjson_write(doc, 0) serializes parsed DOM compactly",
                "yyjson_pretty": "yyjson_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES) serializes parsed DOM pretty with 2 spaces",
            },
        },
        "corpora": {spec["id"]: corpus_meta[spec["id"]] for spec, _ in selected},
        "compositions": compositions,
        "skipped_corpora": skipped_corpora,
        "pool": pool_info,
        "bench": bench_out,
        "memory": memory_out,
        "anomalies": anomalies,
        "limitations": [
            "Representative performance conclusions must use only category=standard/representative corpora; the 34k/5m entries are generated stress/reference fixtures and are excluded from representative claims.",
            "anjson now has C ABI INSITU (anjson-capi-insitu), fixed-buffer pool arena (anjson-capi-pool), parse flags, mutable DOM, parsed-DOM writer, DOM access/iterator and RFC 6901 pointer APIs; writer/mutable workloads are measured by --writer-mutable and DOM access by tests/bench/bench_dom_access.py. yyjson reference rows for INSITU/pool/LTO are measured in the same run.",
            "anjson writer compact rows use anjson_minify or AnLang minify_or on input bytes; yyjson writer rows serialize the parsed DOM; output bytes/hashes are reported and compared, not forced equal.",
            "AnLang direct writer rows allocate output strings with no explicit free API; write_free equals write for those rows (free_ns=0).",
            "Host has background load; absolute times drift between passes; raw rounds and load averages are recorded and no favourable round is selected.",
            "Test suites are not performance corpora; see results/suites_baseline.json and docs/EVIDENCE.md for correctness/flag audit.",
            "Percentiles use linear interpolation over per-round ns/op samples; min/median/p10/p90 are all from the same recorded rounds.",
        ],
    }

    json_out = Path(args.json_out)
    json_out.parent.mkdir(parents=True, exist_ok=True)
    # Fill the emit-verified output hash into AnLang direct writer CSV rows
    # (the timed driver reports output length and ok count, not a per-round hash).
    writer_hashes = {}
    for cid, cres in bench_out.items():
        for wname in ("write_compact", "write_pretty"):
            w = cres["workloads"].get(wname)
            if not w:
                continue
            for cfgid, cfgres in w["configs"].items():
                if cfgres.get("kind") == "anlang_writer":
                    writer_hashes[(cid, wname, cfgid)] = (
                        cfgres["output"]["bytes"], cfgres["output"]["fnv1a64"])
    for row in csv_rows:
        key = (row["corpus"], row["workload"], row["config"])
        if key in writer_hashes and not row.get("out_hash"):
            row["out_len"], row["out_hash"] = writer_hashes[key]
    json_out.write_text(json.dumps(result, indent=2) + "\n")
    csv_out = Path(args.csv_out)
    csv_out.parent.mkdir(parents=True, exist_ok=True)
    with open(csv_out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=CSV_FIELDS)
        w.writeheader()
        for row in csv_rows:
            w.writerow(row)
    print(f"\nwrote {json_out} ({json_out.stat().st_size} bytes) and "
          f"{csv_out} ({len(csv_rows)} rows)")
    print(f"anomalies: {len(anomalies)}")
    if anomalies:
        print("first anomalies:", json.dumps(anomalies[:10], indent=2))
    shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
