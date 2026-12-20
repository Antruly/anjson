#!/usr/bin/env python3
"""Verify anjson escaping and literal serialization on both backends."""
import os, subprocess, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
ANLANG = Path(os.environ.get("ANLANGC", "/home/zwy/projects/anjson-refs/toolchain/anlangc"))
STD = Path(os.environ.get("ANLANG_STD", "/home/zwy/projects/anjson-refs/toolchain/std"))
if not ANLANG.exists():
    raise SystemExit(f"anlangc missing: {ANLANG}; set ANLANGC or run make test")
ENV = dict(os.environ)
ENV.setdefault("ANLANG_INCLUDE_PATH", str(STD))
tmp = Path(tempfile.mkdtemp(prefix="uvjson-"))
src = tmp / "json.anl"
src.write_text(f'''(anl 1 (module jsontest)
  (import "{ROOT}/src/anjson.anl" (only escape quote u64_literal i64_literal bool_literal null_literal valid validate))
  (import "{STD}/string.anl" (only println_string))
  (import "{STD}/io.anl" (only println_bool println_i64))
  (fn main (params) (ret u32) (effects io alloc)
    (call println_string (call quote "a\\"b\\\\c"))
    (call println_string (call escape "plain text"))
    (call println_string (call u64_literal (const u64 123)))
    (call println_string (call i64_literal (const i64 -7)))
    (call println_string (call bool_literal (const bool true)))
    (call println_string (call null_literal))
    (call println_bool (call valid "{{\\"a\\":1,\\"b\\":[true,false,null,\\"x\\"],\\"c\\":{{\\"k\\":-3.14e+2}}}}"))
    (call println_bool (call valid "[]"))
    (call println_bool (call valid "{{}}"))
    (call println_bool (call valid "123"))
    (call println_bool (call valid "-0.5"))
    (call println_bool (call valid "[1,]"))
    (call println_bool (call valid "{{\\"a\\":1,}}"))
    (call println_bool (call valid "01"))
    (call println_bool (call valid "1."))
    (call println_bool (call valid "1e"))
    (call println_bool (call valid "\\"unterminated"))
    (call println_bool (call valid "[1 2]"))
    (call println_i64 (call validate "[1,]"))
    (return (const u32 0))))
''')
expected = b"\"a\\\"b\\\\c\"\nplain text\n123\n-7\ntrue\nnull\ntrue\ntrue\ntrue\ntrue\ntrue\nfalse\nfalse\nfalse\nfalse\nfalse\nfalse\nfalse\n4\n"
ri = subprocess.run([str(ANLANG), "run", str(src)], cwd=str(ROOT), stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=ENV)
out = ri.stdout
if out == expected + b"0\n": out = expected
exe = tmp / "json"
rb = subprocess.run([str(ANLANG), "build", str(src), "-o", str(exe)], cwd=str(ROOT), stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=ENV)
if ri.returncode != 0 or rb.returncode != 0:
    print(ri.stderr.decode()); print(rb.stderr.decode()); sys.exit(1)
rn = subprocess.run([str(exe)], cwd=str(ROOT), stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=ENV)
if rn.returncode != 0 or out != expected or rn.stdout != expected:
    print("interp:", out); print("native:", rn.stdout); print("expected:", expected); sys.exit(1)
print("json smoke ok")
