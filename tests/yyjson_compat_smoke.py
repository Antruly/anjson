#!/usr/bin/env python3
"""Build, compile and run the yyjson-compatible C API smoke test."""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
LIB = BUILD / "libanjson_yyjson.so"
HEADER = ROOT / "compat" / "yyjson" / "yyjson.h"
SRC = ROOT / "tests" / "yyjson_compat_c_smoke.c"
OUT = BUILD / "yyjson_compat_c_smoke"

EXPECTED_SYMBOLS = {
    "yyjson_read", "yyjson_doc_free", "yyjson_doc_get_root",
    "yyjson_obj_get", "yyjson_obj_getn", "yyjson_arr_get",
    "yyjson_arr_get_first", "yyjson_arr_get_last", "yyjson_obj_size",
    "yyjson_arr_size", "yyjson_is_null", "yyjson_is_true",
    "yyjson_is_false", "yyjson_is_bool", "yyjson_is_int", "yyjson_is_sint",
    "yyjson_is_uint", "yyjson_is_real", "yyjson_is_str", "yyjson_is_arr",
    "yyjson_is_obj", "yyjson_is_num", "yyjson_get_type",
    "yyjson_get_subtype", "yyjson_get_len", "yyjson_get_int",
    "yyjson_get_sint", "yyjson_get_uint", "yyjson_get_real",
    "yyjson_get_bool", "yyjson_get_str", "yyjson_equals_str",
    "yyjson_equals_strn",
}


def run(cmd, **kwargs):
    print("+", " ".join(map(str, cmd)))
    return subprocess.run(cmd, cwd=str(ROOT), **kwargs)


def main():
    if not LIB.is_file():
        if run(["make", "yyjson-compat"]).returncode != 0:
            raise SystemExit("failed to build libanjson_yyjson.so")
    if not LIB.is_file():
        raise SystemExit(f"missing {LIB}")
    if not HEADER.is_file():
        raise SystemExit(f"missing {HEADER}")

    # Verify the exported dynamic symbol surface is exactly the subset.
    nm = run(["nm", "-D", "--defined-only", str(LIB)],
             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if nm.returncode != 0:
        raise SystemExit("nm failed on libanjson_yyjson.so")
    got = set()
    for line in nm.stdout.decode().splitlines():
        parts = line.split()
        if parts and parts[-1].startswith("yyjson_"):
            got.add(parts[-1])
    missing = sorted(EXPECTED_SYMBOLS - got)
    extra = sorted(got - EXPECTED_SYMBOLS)
    if missing or extra:
        raise SystemExit(f"symbol mismatch: missing={missing} extra={extra}")

    cc = os.environ.get("CC", "clang")
    BUILD.mkdir(exist_ok=True)
    cmd = [
        cc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
        f"-I{ROOT / 'compat' / 'yyjson'}", str(SRC),
        "-L", str(BUILD), "-lanjson_yyjson",
        f"-Wl,-rpath,{BUILD}", "-lm", "-o", str(OUT),
    ]
    if run(cmd).returncode != 0:
        raise SystemExit("C smoke compile failed")
    proc = run([str(OUT)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    sys.stdout.write(proc.stdout.decode())
    sys.stderr.write(proc.stderr.decode())
    if proc.returncode != 0:
        raise SystemExit(f"C smoke failed with exit code {proc.returncode}")
    text = proc.stdout.decode()
    if "yyjson_compat_c_smoke:" not in text or "checks ok" not in text:
        raise SystemExit("C smoke did not report checks ok")
    print(f"yyjson_compat_smoke: {len(got)} exported symbols ok")


if __name__ == "__main__":
    main()
