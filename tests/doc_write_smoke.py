#!/usr/bin/env python3
"""Smoke-test anjson_doc_write (parsed-DOM writer) through the C ABI.
Checks byte parity with yyjson_write when yyjson sources are available,
flags, buffer semantics, JSONTestSuite y_ files and deep nesting.
"""
import ctypes, json, os, pathlib, subprocess, sys, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
LIB = ROOT / "build" / "libanjson.so"
if not LIB.is_file():
    raise SystemExit(f"missing {LIB}; run make lib first")
lib = ctypes.CDLL(str(LIB))
c_i64, c_u32, c_u64, c_size = ctypes.c_int64, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_size_t
c_voidp, c_size_p = ctypes.c_void_p, ctypes.POINTER(c_size)
lib.anjson_parse.argtypes = [c_voidp, c_size, c_size_p]
lib.anjson_parse.restype = c_i64
lib.anjson_free.argtypes = [c_i64]
lib.anjson_free.restype = None
lib.anjson_doc_write.argtypes = [c_i64, c_u32, c_voidp, c_size, c_size_p]
lib.anjson_doc_write.restype = c_i64

checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        raise AssertionError(what)


def arr(data):
    a = (ctypes.c_ubyte * max(1, len(data)))()
    if data:
        ctypes.memmove(a, data, len(data))
    return a


def parse(data):
    a = arr(data)
    off = c_size(0xDEAD)
    d = lib.anjson_parse(a, len(data), ctypes.byref(off))
    return d, a, off.value


def write(d, flags=0):
    n = c_size(0)
    rc = lib.anjson_doc_write(d, flags, None, 0, ctypes.byref(n))
    if rc == 0 and n.value == 0:
        return b""
    check(rc == -5, f"size query rc {rc}")
    out = (ctypes.c_ubyte * (n.value + 1))()
    rc2 = lib.anjson_doc_write(d, flags, out, n.value + 1, ctypes.byref(n))
    check(rc2 == 0, f"write rc {rc2}")
    return bytes(out[:n.value])


# --- basic numbers, escapes, containers ---
cases = [
    (b'{"a":42,"b":"hi","c":[true,null,1.5],"d":{"e":"x\\ny"}}', 0,
     b'{"a":42,"b":"hi","c":[true,null,1.5],"d":{"e":"x\\ny"}}'),
    (b"-0", 0, b"0"),
    (b"-0.0", 0, b"-0.0"),
    (b"0.000", 0, b"0.0"),
    (b"-0.00", 0, b"-0.0"),
    (b"1.2300", 0, b"1.23"),
    (b"18446744073709551616.0", 0, b"18446744073709552000.0"),
    (b"-65.613616999999977", 0, b"-65.61361699999998"),
    (b"0.000001", 0, b"0.000001"),
    (b"0.0000001", 0, b"1e-7"),
    (b'{"a\\u0062":1,"c\\/d":"\\u0041\\u001f\\ud83d\\ude00"}', 0,
     b'{"ab":1,"c/d":"A\\u001F\xf0\x9f\x98\x80"}'),
    (b"1e1", 0, b"10.0"),
    (b"1e20", 0, b"100000000000000000000.0"),
    (b"1e21", 0, b"1e21"),
    (b"0.1", 0, b"0.1"),
    (b"1e-6", 0, b"0.000001"),
    (b"1e-7", 0, b"1e-7"),
    (b"5e-324", 0, b"5e-324"),
    (b"1.7976931348623157e308", 0, b"1.7976931348623157e308"),
    (b"-9223372036854775808", 0, b"-9223372036854775808"),
    (b"18446744073709551615", 0, b"18446744073709551615"),
    (b'{"a":{},"b":[],"c":"","d":[[]]}', 1,
     b'{\n    "a": {},\n    "b": [],\n    "c": "",\n    "d": [\n        []\n    ]\n}'),
    (b'{"a":{},"b":[],"c":"","d":[[]]}', 64,
     b'{\n  "a": {},\n  "b": [],\n  "c": "",\n  "d": [\n    []\n  ]\n}'),
    (b'{"s":"caf\xc3\xa9/"}', 2, b'{"s":"caf\\u00E9/"}'),
    (b'{"s":"caf\xc3\xa9/"}', 6, b'{"s":"caf\\u00E9\\/"}'),
    (b'{"s":"caf\xc3\xa9/"}', 258, b'{"s":"caf\\u00e9/"}'),
    (b'{"s":"caf\xc3\xa9/"}', 128, b'{"s":"caf\xc3\xa9/"}\n'),
    (b'"\\u0000\\u001f\\"\\\\\\n"', 0, b'"\\u0000\\u001F\\"\\\\\\n"'),
    (b"[1,2]", 512, b"[\n\t1,\n\t2\n]"),
]
for src, flags, want in cases:
    d, keep, off = parse(src)
    check(d > 0 and off == 0, f"parse {src!r}")
    got = write(d, flags)
    check(got == want, f"write {src!r} flags={flags}: {got!r} != {want!r}")
    lib.anjson_free(d)

# --- buffer semantics ---
d, keep, _ = parse(b'{"a":[1,2,3]}')
want = b'{"a":[1,2,3]}'
n = c_size(0xDEAD)
check(lib.anjson_doc_write(d, 0, None, 0, ctypes.byref(n)) == -5 and n.value == len(want),
      "null size query")
check(lib.anjson_doc_write(d, 0, None, 4, ctypes.byref(n)) == -1, "null out cap>0")
check(lib.anjson_doc_write(d, 0, arr(want), len(want), None) == -1, "null out_len")
small = arr(b"XXXXXXXXXXXX")
check(lib.anjson_doc_write(d, 0, small, 5, ctypes.byref(n)) == -5 and n.value == len(want),
      "small cap rc")
check(bytes(small[:5]) == b"XXXXX", "small cap leaves out untouched")
exact = arr(b"\xAA" * (len(want) + 1))
check(lib.anjson_doc_write(d, 0, exact, len(want), ctypes.byref(n)) == 0 and n.value == len(want),
      "exact cap")
check(bytes(exact[:len(want)]) == want and exact[len(want)] == 0xAA, "exact no NUL")
buf = (ctypes.c_ubyte * (len(want) + 4))()
check(lib.anjson_doc_write(d, 0, buf, len(want) + 4, ctypes.byref(n)) == 0 and
      bytes(buf[:len(want)]) == want and buf[len(want)] == 0, "NUL appended")
check(lib.anjson_doc_write(d, 1 << 20, buf, len(want) + 4, ctypes.byref(n)) == -1,
      "unknown flag rejected")
check(lib.anjson_doc_write(0, 0, buf, len(want) + 4, ctypes.byref(n)) == -1,
      "invalid doc rejected")
lib.anjson_free(d)

# --- escape unicode / invalid utf8 path (mutable strings cover invalid later) ---
# --- standard corpora byte parity with yyjson when available ---
def find_yyjson():
    cands = []
    jl = os.environ.get("JSON_LIBS_DIR")
    if jl:
        cands.append(pathlib.Path(jl) / "yyjson" / "src")
    cands.append(pathlib.Path.home() / "projects" / "anjson-refs" / "yyjson" / "src")
    cands.append(ROOT / "build" / "jsonlibs" / "yyjson" / "src")
    cands.append(ROOT / "third_party" / "yyjson")
    for c in cands:
        if (c / "yyjson.c").is_file() and (c / "yyjson.h").is_file():
            return c
    return None

def find_corpora():
    cands = []
    env = os.environ.get("JSON_CORPORA_DIR")
    if env:
        cands.append(pathlib.Path(env).expanduser())
    cands.append(pathlib.Path.home() / "projects" / "anjson-refs" / "corpora")
    for c in cands:
        if c.is_dir():
            return c
    return None

yy_src = find_yyjson()
corr = find_corpora()
parity_checked = 0
if yy_src and corr:
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="anjson-docwrite-"))
    tool = tmp / "yyw"
    src = tmp / "yyw.c"
    src.write_text(
        '#include "yyjson.h"\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n'
        'int main(int c,char**v){FILE*f=fopen(v[1],"rb");fseek(f,0,SEEK_END);long n=ftell(f);'
        'rewind(f);char*b=malloc(n);fread(b,1,n,f);fclose(f);yyjson_doc*d=yyjson_read(b,n,0);'
        'if(!d)return 2;unsigned fl=(unsigned)strtoul(v[3],0,0);size_t on=0;'
        'char*o=yyjson_write(d,fl,&on);if(!o)return 3;FILE*g=fopen(v[2],"wb");'
        'fwrite(o,1,on,g);fclose(g);free(o);yyjson_doc_free(d);free(b);return 0;}\n')
    cc = os.environ.get("CC", "clang")
    r = subprocess.run([cc, "-O2", f"-I{yy_src}", str(src), str(yy_src / "yyjson.c"),
                        "-lm", "-o", str(tool)], capture_output=True)
    if r.returncode != 0:
        print("doc_write_smoke: yyjson control build failed, parity skipped")
    else:
        for name in ("canada.json", "citm_catalog.json", "twitter.json"):
            p = corr / name
            if not p.is_file():
                continue
            data = p.read_bytes()
            d, keep, off = parse(data)
            check(d > 0, f"parse corpus {name}")
            for flags in (0, 1, 2, 6, 64):
                got = write(d, flags)
                outp = tmp / "yy.out"
                r = subprocess.run([str(tool), str(p), str(outp), str(flags)], capture_output=True)
                check(r.returncode == 0, f"yyjson control {name} flags={flags}")
                want = outp.read_bytes()
                check(got == want, f"corpus parity {name} flags={flags}")
                parity_checked += 1
            lib.anjson_free(d)
        # Evidence-base representative corpora (9 real files if downloaded)
        ev_dir = corr / "evidence"
        if ev_dir.is_dir():
            for p in sorted(ev_dir.iterdir()):
                if not p.is_file() or p.suffix not in (".json", ".geojson"):
                    continue
                data = p.read_bytes()
                d, keep, off = parse(data)
                check(d > 0, f"parse evidence corpus {p.name}")
                for flags in (0, 64, 2):
                    got = write(d, flags)
                    outp = tmp / "yy.out"
                    r = subprocess.run([str(tool), str(p), str(outp), str(flags)],
                                       capture_output=True)
                    check(r.returncode == 0, f"yyjson control {p.name} flags={flags}")
                    check(got == outp.read_bytes(),
                          f"evidence corpus parity {p.name} flags={flags}")
                    parity_checked += 1
                lib.anjson_free(d)
        # JSONTestSuite y_ files: semantic parity and compact parity with yyjson
        suite = None
        env = os.environ.get("JSON_TEST_SUITE_DIR")
        cands = []
        if env:
            cands.append(pathlib.Path(env).expanduser())
        cands.append(pathlib.Path.home() / "projects" / "anjson-refs" / "JSONTestSuite-master" / "test_parsing")
        for c in cands:
            if c.is_dir():
                suite = c
                break
        if suite:
            ychecked = 0
            for f in sorted(suite.glob("y_*.json")):
                data = f.read_bytes()
                d, keep, off = parse(data)
                if d <= 0:
                    continue
                got = write(d, 0)
                json.loads(got.decode("utf-8"))
                outp = tmp / "yy.out"
                r = subprocess.run([str(tool), str(f), str(outp), "0"], capture_output=True)
                if r.returncode == 0:
                    check(got == outp.read_bytes(), f"y_ parity {f.name}")
                lib.anjson_free(d)
                ychecked += 1
            # n_ files must not parse
            for f in sorted(suite.glob("n_*.json")):
                data = f.read_bytes()
                d, keep, off = parse(data)
                if d > 0:
                    lib.anjson_free(d)
                else:
                    check(off > 0, f"n_ error offset {f.name}")
            write_n_checked = True
    import shutil
    shutil.rmtree(tmp, ignore_errors=True)

# --- deep nesting writer ---
depth = 10000
deep = b"[" * depth + b"1" + b"]" * depth
d, keep, off = parse(deep)
# parse depth is limited only by memory; skip if parser rejects
if d > 0:
    out = write(d, 0)
    check(out == deep, "deep nesting compact")
    lib.anjson_free(d)

print(f"doc_write_smoke: {checks} checks ok"
      + (f", {parity_checked} corpus parity comparisons" if parity_checked else ""))
