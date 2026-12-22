#!/usr/bin/env python3
"""Correctness/flags audit of third-party JSON test suites for anjson.

Reads tests/bench/evidence/manifest.json, verifies each suite tree against its
recorded file count/bytes/aggregate SHA-256, then evaluates every selected
JSON-suite file through the anjson C ABI (validate + parse + type/root len)
and compares against a strict Python json.loads oracle (NaN/Infinity rejected,
UTF-8 only).  Suite-specific expected labels are enforced where the upstream
suite defines them:
  * JSONTestSuite / yyjson test_parsing: y_ accept, n_ reject, i_ report only
  * JSONChecker: passNN accept, failNN reject, *_EXCLUDE recorded separately
  * JSON5 suite: .json expected strict accept, .js/.txt expected strict reject,
    .json5 recorded as extension cases (JSON5 flags exist on the C ABI and are audited by json_read_modes_smoke.py; strict parsing is audited here)
  * nlohmann selected files: compared against the strict oracle
  * yyjson extension suites: oracle comparison + `(fail)` tag violations
Durations and library SHA-256 are recorded; this is a correctness/flags audit,
not a performance benchmark.

Usage:
  python3 tests/evidence_suites.py [--json-out results/suites_baseline.json]
"""
import argparse
import ctypes
import hashlib
import json
import os
import platform
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
LIB = BUILD / "libanjson.so"
MANIFEST = ROOT / "tests" / "bench" / "evidence" / "manifest.json"
ANLANGC = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))

c_i64 = ctypes.c_int64
c_u64 = ctypes.c_uint64
c_u32 = ctypes.c_uint32
c_size = ctypes.c_size_t
c_voidp = ctypes.c_void_p
c_size_p = ctypes.POINTER(c_size)


def sha256_file(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def tree_inventory(root: Path):
    files = sorted(p for p in root.rglob("*") if p.is_file())
    h = hashlib.sha256()
    total = 0
    for p in files:
        data = p.read_bytes()
        total += len(data)
        rel = p.relative_to(root).as_posix()
        h.update(rel.encode())
        h.update(b"\0")
        h.update(hashlib.sha256(data).hexdigest().encode())
        h.update(b"\n")
    return len(files), total, h.hexdigest()


def suites_root_default():
    return Path(os.environ.get(
        "JSON_EVIDENCE_SUITES_ROOT", str(Path.home() / "projects" / "anjson-refs")))


def ensure_lib():
    if LIB.is_file():
        return
    if not ANLANGC.exists():
        raise SystemExit(f"anlangc missing: {ANLANGC}")
    BUILD.mkdir(parents=True, exist_ok=True)
    r = subprocess.run([str(ANLANGC), "build", "--shared",
                        str(ROOT / "src" / "capi.anl"), "-o", str(LIB)],
                       cwd=str(ROOT), env=ENV, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE)
    if r.returncode != 0:
        sys.stdout.write((r.stdout + r.stderr).decode("utf-8", "replace")[:3000])
        raise SystemExit("failed to build build/libanjson.so")


def load_lib():
    ensure_lib()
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


def eval_anjson(lib, data: bytes):
    buf = (ctypes.c_ubyte * max(1, len(data)))()
    if data:
        ctypes.memmove(buf, data, len(data))
    voff = c_size(0)
    v = int(lib.anjson_validate(buf, len(data), ctypes.byref(voff)))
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
        "anjson_valid": v == 0,
        "validate_offset": int(voff.value),
        "parse_ok": ok,
        "parse_offset": int(poff.value),
        "root_type": typ,
        "root_len": root_len,
    }


def _reject_constant(x):
    raise ValueError(f"non-finite constant {x}")


def python_strict(data: bytes):
    try:
        text = data.decode("utf-8")
        json.loads(text, parse_constant=_reject_constant)
        return True
    except Exception:
        return False


def classify_file(path: Path, lib):
    data = path.read_bytes()
    a = eval_anjson(lib, data)
    py = python_strict(data)
    a["python_strict_valid"] = py
    a["oracle_match"] = (a["anjson_valid"] == py)
    return a, data


def check_suite_tree(spec, root: Path):
    if not root.is_dir():
        return False, f"missing directory {root}"
    n, total, agg = tree_inventory(root)
    ok = (n == spec["file_count"] and total == spec["bytes"] and
          agg == spec["aggregate_sha256"])
    return ok, {"files": n, "bytes": total, "aggregate_sha256": agg,
                "expected_files": spec["file_count"],
                "expected_bytes": spec["bytes"],
                "expected_aggregate_sha256": spec["aggregate_sha256"]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--manifest", default=str(MANIFEST))
    ap.add_argument("--suites-root", default=str(suites_root_default()))
    ap.add_argument("--json-out", default=str(BUILD / "evidence_suites.json"))
    args = ap.parse_args()
    manifest = json.loads(Path(args.manifest).read_text())
    suites_root = Path(args.suites_root).expanduser()
    lib = load_lib()
    specs = {s["id"]: s for s in manifest["test_suites"]}
    results = {}
    anomalies = []

    def resolve(spec):
        return suites_root / spec["path"]

    # ---- JSONTestSuite ----
    spec = specs["json_testsuite"]
    root = resolve(spec)
    ok, inv = check_suite_tree(spec, root)
    res = {"path": spec["path"], "tree": inv, "tree_ok": ok, "categories": {}}
    if not ok:
        anomalies.append({"suite": "json_testsuite", "kind": "tree_mismatch",
                          "detail": inv})
    else:
        for cat in ("y", "n", "i"):
            files = sorted(root.glob(f"{cat}_*.json"))
            mism = []
            oracle_diff = []
            accepted = 0
            py_agree = 0
            for p in files:
                a, _ = classify_file(p, lib)
                if a["anjson_valid"]:
                    accepted += 1
                if a["oracle_match"]:
                    py_agree += 1
                else:
                    oracle_diff.append({"file": p.name, **a})
                expect = True if cat == "y" else (False if cat == "n" else None)
                if expect is not None:
                    if a["anjson_valid"] != expect or a["parse_ok"] != expect:
                        mism.append({"file": p.name, **a, "expected_valid": expect})
            res["categories"][cat] = {
                "files": len(files), "anjson_accepted": accepted,
                "oracle_matches": py_agree, "mismatches": mism,
                "oracle_differences": oracle_diff,
            }
            if mism:
                anomalies.append({"suite": "json_testsuite", "category": cat,
                                  "kind": "label_mismatch",
                                  "count": len(mism), "first": mism[:3]})
    results["json_testsuite"] = res

    # ---- JSONChecker ----
    spec = specs["jsonchecker"]
    root = resolve(spec)
    ok, inv = check_suite_tree(spec, root)
    res = {"path": spec["path"], "tree": inv, "tree_ok": ok,
           "pass": {}, "fail": {}, "excluded": {}}
    if not ok:
        anomalies.append({"suite": "jsonchecker", "kind": "tree_mismatch",
                          "detail": inv})
    else:
        for label, pattern in (("pass", "pass*.json"), ("fail", "fail*.json")):
            files = sorted(root.glob(pattern))
            mism = []
            for p in files:
                a, _ = classify_file(p, lib)
                if "EXCLUDE" in p.name:
                    res["excluded"][p.name] = a
                    continue
                expect = label == "pass"
                if a["anjson_valid"] != expect or a["parse_ok"] != expect:
                    mism.append({"file": p.name, **a, "expected_valid": expect})
            res[label] = {"files": len(files), "mismatches": mism}
            if mism:
                anomalies.append({"suite": "jsonchecker", "category": label,
                                  "kind": "label_mismatch",
                                  "count": len(mism), "first": mism[:3]})
    results["jsonchecker"] = res

    # ---- JSON5 official tests (strict-mode audit) ----
    spec = specs["json5_tests"]
    root = resolve(spec)
    ok, inv = check_suite_tree(spec, root)
    res = {"path": spec["path"], "tree": inv, "tree_ok": ok,
           "by_extension": {}, "mismatches_vs_python_strict": [],
           "extension_exceptions": []}
    if not ok:
        anomalies.append({"suite": "json5_tests", "kind": "tree_mismatch",
                          "detail": inv})
    else:
        files = sorted(p for p in root.rglob("*") if p.is_file())
        for p in files:
            if p.name in ("README.md", "LICENSE.md") or p.suffix == ".md":
                continue
            ext = p.suffix[1:] if p.suffix else ""
            a, _ = classify_file(p, lib)
            e = res["by_extension"].setdefault(ext, {
                "files": 0, "anjson_accepted": 0, "python_strict_accepted": 0,
                "oracle_mismatches": 0,
            })
            e["files"] += 1
            e["anjson_accepted"] += int(a["anjson_valid"])
            e["python_strict_accepted"] += int(a["python_strict_valid"])
            if not a["oracle_match"]:
                e["oracle_mismatches"] += 1
                res["mismatches_vs_python_strict"].append({
                    "file": p.relative_to(root).as_posix(), **a})
            # The JSON5 suite labels `.json` as strict-valid JSON, except
            # comments/irregular-block-comment.json which contains a JSON5
            # comment despite its .json extension (both strict parsers reject).
            if ext == "json" and not a["python_strict_valid"]:
                res["extension_exceptions"].append({
                    "file": p.relative_to(root).as_posix(),
                    "anjson_valid": a["anjson_valid"],
                    "python_strict_valid": a["python_strict_valid"],
                    "note": "upstream .json-named file is not strict JSON; strict parsers agree"})
            if ext in ("js", "txt", "errorSpec") and a["anjson_valid"]:
                res["mismatches_vs_python_strict"].append({
                    "file": p.relative_to(root).as_posix(), **a,
                    "note": "strict parser accepted an extension/invalid-spec file"})
        if res["mismatches_vs_python_strict"]:
            anomalies.append({"suite": "json5_tests", "kind": "strict_oracle_mismatch",
                              "count": len(res["mismatches_vs_python_strict"]),
                              "first": res["mismatches_vs_python_strict"][:3]})
    results["json5_tests"] = res

    # ---- nlohmann selected files ----
    spec = specs["json_test_data"]
    root = resolve(spec)
    ok, inv = check_suite_tree(spec, root)
    res = {"path": spec["path"], "tree": inv, "tree_ok": ok, "files": {}}
    if not ok:
        anomalies.append({"suite": "json_test_data", "kind": "tree_mismatch",
                          "detail": inv})
    else:
        res["skipped_non_json"] = []
        for p in sorted(root.rglob("*")):
            if not p.is_file():
                continue
            rel = p.relative_to(root).as_posix()
            if p.suffix != ".json":
                res["skipped_non_json"].append(rel)
                continue
            a, data = classify_file(p, lib)
            res["files"][rel] = {"bytes": len(data),
                                 "sha256": hashlib.sha256(data).hexdigest(), **a}
    results["json_test_data"] = res

    # ---- yyjson test/data + fuzz ----
    spec = specs["yyjson_tests"]
    root = resolve(spec)
    ok, inv = check_suite_tree(spec, root)
    res = {"path": spec["path"], "tree": inv, "tree_ok": ok, "subdirs": {}}
    if not ok:
        anomalies.append({"suite": "yyjson_tests", "kind": "tree_mismatch",
                          "detail": inv})
    else:
        data_root = root / "test" / "data" / "json"
        for sub in sorted(p for p in data_root.iterdir() if p.is_dir()):
            files = sorted(p for p in sub.rglob("*") if p.is_file())
            summary = {
                "files": len(files),
                "anjson_accepted": 0,
                "python_strict_accepted": 0,
                "oracle_mismatches": [],
                "fail_tag_violations": [],
            }
            for p in files:
                a, _ = classify_file(p, lib)
                summary["anjson_accepted"] += int(a["anjson_valid"])
                summary["python_strict_accepted"] += int(a["python_strict_valid"])
                if not a["oracle_match"]:
                    summary["oracle_mismatches"].append({
                        "file": p.relative_to(sub).as_posix(), **a})
                if "(fail)" in p.name and a["anjson_valid"]:
                    summary["fail_tag_violations"].append({
                        "file": p.relative_to(sub).as_posix(), **a})
            res["subdirs"][sub.name] = summary
        res["fuzz"] = {
            "files": sorted(p.relative_to(root).as_posix()
                            for p in (root / "fuzz").rglob("*") if p.is_file()),
            "note": "fuzzer sources/dictionary are inventoried; fuzz execution is in tests/fuzz_json_capi.py (make fuzz-json)",
        }
    results["yyjson_tests"] = res

    # ---- summary / output ----
    total_files = 0
    total_label_mismatches = 0
    total_oracle_mismatches = 0
    for sid, r in results.items():
        if sid == "json_testsuite":
            total_files += sum(c["files"] for c in r["categories"].values())
            total_label_mismatches += sum(len(c["mismatches"])
                                          for c in r["categories"].values())
            total_oracle_mismatches += sum(
                c["files"] - c["oracle_matches"] for c in r["categories"].values())
        elif sid == "jsonchecker":
            total_files += r["pass"]["files"] + r["fail"]["files"] - len(r["excluded"])
            total_label_mismatches += (len(r["pass"]["mismatches"]) +
                                       len(r["fail"]["mismatches"]))
        elif sid == "json5_tests":
            total_files += sum(e["files"] for e in r["by_extension"].values())
            total_oracle_mismatches += len(r["mismatches_vs_python_strict"])
            total_label_mismatches += 0
        elif sid == "json_test_data":
            total_files += len(r["files"])
            total_oracle_mismatches += sum(
                1 for f in r["files"].values() if not f["oracle_match"])
        elif sid == "yyjson_tests":
            for sub, s in r["subdirs"].items():
                total_files += s["files"]
                total_oracle_mismatches += len(s["oracle_mismatches"])
                total_label_mismatches += len(s["fail_tag_violations"])

    out = {
        "method": {
            "script": "tests/evidence_suites.py",
            "host": platform.platform(),
            "python": platform.python_version(),
            "suites_root": str(suites_root).replace(str(Path.home()), "~"),
            "library": str(LIB.relative_to(ROOT)),
            "library_sha256": sha256_file(LIB),
            "oracle": "Python json.loads on UTF-8 decoded bytes, rejecting NaN/Infinity; BOM/non-UTF8 rejected",
            "oracle_notes": "oracle_mismatches are recorded for transparency: JSONTestSuite i_ cases and huge-exponent numbers are implementation-defined; Python accepts lone surrogate escapes (e.g. \\uD800) and UTF-16/32 encodings where anjson strictly rejects them; yyjson `(fail)`-tagged cases remain rejected by anjson.",
            "manifest": str(Path(args.manifest).resolve().relative_to(ROOT))
                        if Path(args.manifest).resolve().is_relative_to(ROOT)
                        else args.manifest,
            "note": "anjson has no JSON5/comment/trailing-comma flags on this branch; extension files are expected to be rejected by the strict parser and are compared with the strict Python oracle."
        },
        "suites": results,
        "summary": {
            "files_evaluated": total_files,
            "label_mismatches": total_label_mismatches,
            "oracle_mismatches": total_oracle_mismatches,
            "anomalies": len(anomalies),
        },
        "anomalies": anomalies,
    }
    out_path = Path(args.json_out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(out, indent=2) + "\n")
    print(f"{'suite':<16} {'files':>6} {'label_mismatch':>14} "
          f"{'oracle_mismatch':>15} {'tree_ok':>7}")
    for sid, r in results.items():
        if sid == "json_testsuite":
            files = sum(c["files"] for c in r["categories"].values())
            lm = sum(len(c["mismatches"]) for c in r["categories"].values())
            om = sum(c["files"] - c["oracle_matches"]
                     for c in r["categories"].values())
        elif sid == "jsonchecker":
            files = r["pass"]["files"] + r["fail"]["files"] - len(r["excluded"])
            lm = len(r["pass"]["mismatches"]) + len(r["fail"]["mismatches"])
            om = 0
        elif sid == "json5_tests":
            files = sum(e["files"] for e in r["by_extension"].values())
            lm = 0
            om = len(r["mismatches_vs_python_strict"])
        elif sid == "json_test_data":
            files = len(r["files"])
            lm = 0
            om = sum(1 for f in r["files"].values() if not f["oracle_match"])
        else:
            files = sum(s["files"] for s in r["subdirs"].values())
            lm = sum(len(s["fail_tag_violations"]) for s in r["subdirs"].values())
            om = sum(len(s["oracle_mismatches"]) for s in r["subdirs"].values())
        print(f"{sid:<16} {files:6d} {lm:14d} {om:15d} {str(r['tree_ok']):>7}")
    print(f"summary: files={total_files} label_mismatches={total_label_mismatches} "
          f"oracle_mismatches={total_oracle_mismatches} anomalies={len(anomalies)}")
    print(f"wrote {out_path}")
    sys.exit(0 if not anomalies else 1)


if __name__ == "__main__":
    main()
