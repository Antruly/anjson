#!/usr/bin/env python3
"""Smoke-test the anjson C ABI shared library through ctypes."""
import ctypes
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "build" / "libanjson.so"
if not LIB.is_file():
    raise SystemExit(f"missing {LIB}; run make lib first")

lib = ctypes.CDLL(str(LIB))

c_i64 = ctypes.c_int64
c_u64 = ctypes.c_uint64
c_u32 = ctypes.c_uint32
c_f64 = ctypes.c_double
c_bool = ctypes.c_bool
c_size = ctypes.c_size_t
c_voidp = ctypes.c_void_p
c_size_p = ctypes.POINTER(c_size)

lib.anjson_parse.argtypes = [c_voidp, c_size, c_size_p]
lib.anjson_parse.restype = c_i64
lib.anjson_free.argtypes = [c_i64]
lib.anjson_free.restype = None
lib.anjson_type.argtypes = [c_i64]
lib.anjson_type.restype = c_u32
lib.anjson_path_type.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_path_type.restype = c_u32
lib.anjson_path_len.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_path_len.restype = c_i64
lib.anjson_path_u64.argtypes = [c_i64, c_voidp, c_size, c_u64]
lib.anjson_path_u64.restype = c_u64
lib.anjson_path_i64.argtypes = [c_i64, c_voidp, c_size, c_i64]
lib.anjson_path_i64.restype = c_i64
lib.anjson_path_f64.argtypes = [c_i64, c_voidp, c_size, c_f64]
lib.anjson_path_f64.restype = c_f64
lib.anjson_path_bool.argtypes = [c_i64, c_voidp, c_size, c_bool]
lib.anjson_path_bool.restype = c_bool
lib.anjson_path_string.argtypes = [c_i64, c_voidp, c_size, c_voidp, c_size, c_size_p]
lib.anjson_path_string.restype = c_i64
lib.anjson_validate.argtypes = [c_voidp, c_size, c_size_p]
lib.anjson_validate.restype = c_i64
lib.anjson_minify.argtypes = [c_voidp, c_size, c_voidp, c_size, c_size_p]
lib.anjson_minify.restype = c_i64

ANJSON_OK = 0
ERR_INVALID_ARGUMENT = -1
ERR_NO_MEMORY = -2
ERR_MISSING = -3
ERR_PARSE = -4
ERR_BUFFER_TOO_SMALL = -5

T_INVALID = 0
T_NULL = 1
T_BOOL = 2
T_INT = 3
T_REAL = 4
T_STRING = 5
T_ARRAY = 6
T_OBJECT = 7

checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        raise AssertionError(what)


def arr(data: bytes):
    """Copy bytes into a ctypes array (kept alive by the caller)."""
    a = (ctypes.c_ubyte * max(1, len(data)))()
    if data:
        ctypes.memmove(a, data, len(data))
    return a


def parse(data: bytes):
    b = arr(data)
    off = c_size(0xDEADBEEF)
    doc = lib.anjson_parse(b, len(data), ctypes.byref(off))
    return doc, off.value


def path_ptr(p):
    if p is None:
        return None, 0
    a = arr(p)
    return a, len(p)


def ptype(doc, p):
    a, n = path_ptr(p)
    return lib.anjson_path_type(doc, a, n)


def plen(doc, p):
    a, n = path_ptr(p)
    return lib.anjson_path_len(doc, a, n)


def pu64(doc, p, fb):
    a, n = path_ptr(p)
    return lib.anjson_path_u64(doc, a, n, fb)


def pi64(doc, p, fb):
    a, n = path_ptr(p)
    return lib.anjson_path_i64(doc, a, n, fb)


def pf64(doc, p, fb):
    a, n = path_ptr(p)
    return lib.anjson_path_f64(doc, a, n, fb)


def pbool(doc, p, fb):
    a, n = path_ptr(p)
    return lib.anjson_path_bool(doc, a, n, fb)


def pstring(doc, p, cap, out_null_query=False):
    a, n = path_ptr(p)
    out_len = c_size(0xDEADBEEF)
    if out_null_query:
        rc = lib.anjson_path_string(doc, a, n, None, cap, ctypes.byref(out_len))
        return rc, out_len.value, None
    buf = (ctypes.c_ubyte * max(1, cap + 1))()
    ctypes.memset(buf, 0xAA, max(1, cap + 1))
    rc = lib.anjson_path_string(doc, a, n, buf, cap, ctypes.byref(out_len))
    return rc, out_len.value, bytes(buf)


def make_doc_34k():
    arr_items = []
    for i in range(250):
        arr_items.append({
            "id": i, "name": f"item-{i:04d}", "active": (i % 2 == 0),
            "score": round(i * 1.25, 2),
            "tags": ["alpha", "beta", "gamma"],
            "meta": {"x": i * 3, "ok": True, "note": "json-bench"},
        })
    doc = {"items": arr_items, "count": len(arr_items), "ok": True}
    return json.dumps(doc, separators=(",", ":")).encode("utf-8")


SMALL = b'{"a":42,"b":"hi","c":[true,null,1.5],"d":{"e":"x\\ny"}}'

# --- parse / root type ---
doc, off = parse(SMALL)
check(doc > 0, "small parse returns handle")
check(off == 0, "small parse error_offset=0")
check(lib.anjson_type(doc) == T_OBJECT, "root type object")
print(f"parse small: handle_ok={doc > 0} error_offset={off} root_type={lib.anjson_type(doc)}")

# parse failure and invalid arguments
bad_doc, parse_bad_off = parse(b"[1,]")
check(bad_doc == 0 and parse_bad_off == 4, "parse invalid JSON offset")
bad_off = c_size(0xDEAD)
check(lib.anjson_parse(None, 2, ctypes.byref(bad_off)) == 0 and bad_off.value == 0,
      "parse NULL len>0 invalid")
empty_parse_off = c_size(0xDEAD)
check(lib.anjson_parse(None, 0, ctypes.byref(empty_parse_off)) == 0 and
      empty_parse_off.value == 1, "parse empty offset 1")
ok_doc = lib.anjson_parse(arr(b"{}"), 2, None)
check(ok_doc > 0, "parse NULL error_offset ok")
lib.anjson_free(ok_doc)
print(f"parse failure: handle=0 error_offset={parse_bad_off} invalid_arg=0/0 empty=1")

# --- path_type ---
check(ptype(doc, b"") == T_OBJECT, "path_type root empty path")
check(lib.anjson_path_type(doc, None, 0) == T_OBJECT, "path_type root NULL path")
check(ptype(doc, b"a") == T_INT, "path_type a int")
check(ptype(doc, b"b") == T_STRING, "path_type b string")
check(ptype(doc, b"c") == T_ARRAY, "path_type c array")
check(ptype(doc, b"c/0") == T_BOOL, "path_type c/0 bool")
check(ptype(doc, b"c/1") == T_NULL, "path_type c/1 null")
check(ptype(doc, b"c/2") == T_REAL, "path_type c/2 real")
check(ptype(doc, b"d/e") == T_STRING, "path_type d/e string")
check(ptype(doc, b"missing") == T_INVALID, "path_type missing invalid")
check(lib.anjson_path_type(doc, None, 1) == T_INVALID, "path_type NULL+len invalid")
check(lib.anjson_path_type(0, arr(b"a"), 1) == T_INVALID, "path_type doc=0 invalid")

# --- path_len ---
check(plen(doc, b"") == 4, "root len 4")
check(plen(doc, b"c") == 3, "c len 3")
check(plen(doc, b"d") == 1, "d len 1")
check(plen(doc, b"a") == -1, "a len -1")
check(plen(doc, b"missing") == -1, "missing len -1")
check(lib.anjson_path_len(doc, None, 1) == -1, "NULL+len path_len -1")

# --- typed lookups ---
check(pu64(doc, b"a", 99) == 42, "path_u64 a")
check(pu64(doc, b"missing", 99) == 99, "path_u64 missing fallback")
check(pu64(doc, b"b", 99) == 99, "path_u64 type mismatch fallback")
check(pi64(doc, b"a", -7) == 42, "path_i64 a")
check(pi64(doc, b"missing", -7) == -7, "path_i64 missing fallback")
check(pi64(doc, b"b", -7) == -7, "path_i64 mismatch fallback")
check(abs(pf64(doc, b"c/2", 0.0) - 1.5) < 1e-12, "path_f64 c/2")
check(abs(pf64(doc, b"missing", 2.5) - 2.5) < 1e-12, "path_f64 fallback")
check(abs(pf64(doc, b"c/0", 2.5) - 2.5) < 1e-12, "path_f64 mismatch")
check(pbool(doc, b"c/0", False) is True, "path_bool true")
check(pbool(doc, b"c/2", False) is False, "path_bool mismatch fallback")
check(lib.anjson_path_u64(0, arr(b"a"), 1, 55) == 55, "doc=0 u64 fallback")
check(lib.anjson_path_f64(0, None, 0, 1.25) == 1.25, "doc=0 f64 fallback")
print("queries: path_type/len/u64/i64/f64/bool ok")

# --- path_string semantics ---
rc, n, buf = pstring(doc, b"d/e", 4)
check(rc == ANJSON_OK and n == 3, "d/e decoded length")
check(buf[:3] == b"x\ny" and buf[3] == 0, "d/e decoded value + NUL")
rc, n, buf = pstring(doc, b"d/e", 3)
check(rc == ANJSON_OK and n == 3, "d/e exact cap")
check(buf[:3] == b"x\ny" and buf[3] == 0xAA, "d/e exact cap no NUL write")
rc, n, buf = pstring(doc, b"d/e", 2)
check(rc == ERR_BUFFER_TOO_SMALL and n == 3, "d/e too small reports required")
check(buf[:2] == b"\xAA\xAA", "d/e too small leaves out untouched")
rc, n, _ = pstring(doc, b"d/e", 0, out_null_query=True)
check(rc == ERR_BUFFER_TOO_SMALL and n == 3, "d/e NULL query reports length")
rc, n, buf = pstring(doc, b"b", 3)
check(rc == ANJSON_OK and n == 2 and buf[:3] == b"hi\x00", "b with NUL")
rc, n, buf = pstring(doc, b"b", 2)
check(rc == ANJSON_OK and n == 2 and buf[:3] == b"hi\xAA", "b exact cap no NUL")
rc, n, buf = pstring(doc, b"a", 8)
check(rc == ERR_MISSING and n == 0 and buf[:8] == b"\xAA" * 8, "non-string missing")
rc, n, buf = pstring(doc, b"missing", 8)
check(rc == ERR_MISSING and n == 0 and buf[:8] == b"\xAA" * 8, "missing path")
# root path on a root string document
root_doc, _ = parse(b'"root"')
rc, n, buf = pstring(root_doc, None, 5)
check(rc == ANJSON_OK and n == 4 and buf[:5] == b"root\x00", "root path NULL,0")
rc, n, buf = pstring(root_doc, b"", 4)
check(rc == ANJSON_OK and n == 4 and buf[:4] == b"root" and buf[4] == 0xAA, "root empty path exact")
lib.anjson_free(root_doc)
# empty string
empty_doc, _ = parse(b'{"empty":"","neg":-17,"u":18446744073709551615}')
rc, n, _ = pstring(empty_doc, b"empty", 0, out_null_query=True)
check(rc == ANJSON_OK and n == 0, "empty string NULL query ok")
rc, n, buf = pstring(empty_doc, b"empty", 1)
check(rc == ANJSON_OK and n == 0 and buf[0] == 0, "empty string writes NUL")
rc, n, buf = pstring(empty_doc, b"empty", 0)
check(rc == ANJSON_OK and n == 0 and buf[0] == 0xAA, "empty string cap 0 ok")
check(pi64(empty_doc, b"neg", 0) == -17, "negative i64")
check(pu64(empty_doc, b"u", 0) == 18446744073709551615, "max u64")
# invalid argument edges
a = arr(b"b")
out_len = c_size(0xDEAD)
rc = lib.anjson_path_string(doc, a, 1, None, 1, ctypes.byref(out_len))
check(rc == ERR_INVALID_ARGUMENT and out_len.value == 0, "out NULL cap>0 invalid")
out_len = c_size(0xDEAD)
buf = (ctypes.c_ubyte * 8)()
rc = lib.anjson_path_string(doc, a, 1, buf, 8, None)
check(rc == ERR_INVALID_ARGUMENT, "out_len NULL invalid")
out_len = c_size(0xDEAD)
buf = (ctypes.c_ubyte * 8)()
rc = lib.anjson_path_string(doc, None, 1, buf, 8, ctypes.byref(out_len))
check(rc == ERR_INVALID_ARGUMENT and out_len.value == 0, "path NULL len>0 invalid")
out_len = c_size(0xDEAD)
buf = (ctypes.c_ubyte * 8)()
rc = lib.anjson_path_string(0, a, 1, buf, 8, ctypes.byref(out_len))
check(rc == ERR_INVALID_ARGUMENT and out_len.value == 0, "doc=0 invalid")
out_len = c_size(0xDEAD)
buf = (ctypes.c_ubyte * 8)()
ctypes.memset(buf, 0xAA, 8)
rc = lib.anjson_path_string(doc, a, 1, buf, 0, ctypes.byref(out_len))
check(rc == ERR_BUFFER_TOO_SMALL and out_len.value == 2 and buf[0] == 0xAA, "cap 0 nonempty too small")
print("path_string: escape decode/exact-cap/NUL/too-small/missing/empty/root/NULL ok")
lib.anjson_free(empty_doc)

# --- validate ---
v = arr(b'{"a":1}')
off = c_size(0xDEAD)
rc = lib.anjson_validate(v, 7, ctypes.byref(off))
check(rc == 0 and off.value == 0, "validate valid")
bad = arr(b"[1,]")
off = c_size(0xDEAD)
rc = lib.anjson_validate(bad, 4, ctypes.byref(off))
check(rc == 4 and off.value == 4, "validate invalid offset")
empty = arr(b"")
off = c_size(0xDEAD)
rc = lib.anjson_validate(empty, 0, ctypes.byref(off))
check(rc == 1 and off.value == 1, "validate empty offset 1")
off = c_size(0xDEAD)
rc = lib.anjson_validate(None, 2, ctypes.byref(off))
check(rc == 0 and off.value == 0, "validate NULL len>0 invalid")
rc = lib.anjson_validate(v, 7, None)
check(rc == 0, "validate NULL error_offset ok")
print(f"validate: valid=0 invalid={lib.anjson_validate(bad, 4, ctypes.byref(c_size()))} NULL_len>0=0")

# --- minify ---
src_min = b'{ "a" : 42 , "b" : " h i " }'
expected_min = b'{"a":42,"b":" h i "}'
m = arr(src_min)
out_len = c_size(0xDEAD)
rc = lib.anjson_minify(m, len(src_min), None, 0, ctypes.byref(out_len))
check(rc == ERR_BUFFER_TOO_SMALL and out_len.value == len(expected_min), "minify NULL size query")
out_len = c_size(0xDEAD)
out = (ctypes.c_ubyte * (len(expected_min) - 1))()
ctypes.memset(out, 0xAA, len(expected_min) - 1)
rc = lib.anjson_minify(m, len(src_min), out, len(expected_min) - 1, ctypes.byref(out_len))
check(rc == ERR_BUFFER_TOO_SMALL and out_len.value == len(expected_min), "minify too small")
check(bytes(out) == b"\xAA" * (len(expected_min) - 1), "minify too small untouched")
out_len = c_size(0xDEAD)
out = (ctypes.c_ubyte * len(expected_min))()
ctypes.memset(out, 0xAA, len(expected_min))
rc = lib.anjson_minify(m, len(src_min), out, len(expected_min), ctypes.byref(out_len))
check(rc == ANJSON_OK and out_len.value == len(expected_min), "minify exact cap")
check(bytes(out) == expected_min, "minify exact cap bytes")
out_len = c_size(0xDEAD)
out = (ctypes.c_ubyte * (len(expected_min) + 1))()
rc = lib.anjson_minify(m, len(src_min), out, len(expected_min) + 1, ctypes.byref(out_len))
check(rc == ANJSON_OK and out_len.value == len(expected_min), "minify with NUL cap")
check(bytes(out) == expected_min + b"\x00", "minify NUL terminator")
# already-minified input exercises the zero-copy minify path
already = b'{"a":1}'
om = arr(already)
out_len = c_size(0xDEAD)
out = (ctypes.c_ubyte * (len(already) + 1))()
rc = lib.anjson_minify(om, len(already), out, len(already) + 1, ctypes.byref(out_len))
check(rc == ANJSON_OK and out_len.value == len(already) and bytes(out) == already + b"\x00",
      "minify already-minified")
# invalid JSON
bad = arr(b"[1,]")
out_len = c_size(0xDEAD)
out = (ctypes.c_ubyte * 8)()
rc = lib.anjson_minify(bad, 4, out, 8, ctypes.byref(out_len))
check(rc == ERR_PARSE and out_len.value == 0, "minify invalid JSON parse error")
# invalid args
out_len = c_size(0xDEAD)
rc = lib.anjson_minify(m, len(src_min), out, 8, None)
check(rc == ERR_INVALID_ARGUMENT, "minify out_len NULL")
out_len = c_size(0xDEAD)
rc = lib.anjson_minify(None, 2, out, 8, ctypes.byref(out_len))
check(rc == ERR_INVALID_ARGUMENT and out_len.value == 0, "minify data NULL")
out_len = c_size(0xDEAD)
rc = lib.anjson_minify(m, len(src_min), None, 8, ctypes.byref(out_len))
check(rc == ERR_INVALID_ARGUMENT and out_len.value == 0, "minify out NULL cap>0")
print(f"minify: ok={len(expected_min)} bytes, invalid_json={lib.anjson_minify(bad, 4, out, 8, ctypes.byref(c_size()))}, too_small={ERR_BUFFER_TOO_SMALL}")

# --- 34KB document ---
big = make_doc_34k()
check(len(big) > 30000, "34KB document size")
bdoc, boff = parse(big)
check(bdoc > 0 and boff == 0, "34KB parse")
check(lib.anjson_type(bdoc) == T_OBJECT, "34KB root object")
check(plen(bdoc, b"items") == 250, "34KB items len 250")
check(plen(bdoc, b"items/0/tags") == 3, "34KB tags len 3")
check(pu64(bdoc, b"items/249/id", 0) == 249, "34KB items/249/id")
check(pi64(bdoc, b"count", 0) == 250, "34KB count")
check(abs(pf64(bdoc, b"items/3/score", 0.0) - 3.75) < 1e-12, "34KB score")
check(pbool(bdoc, b"items/0/active", False) is True, "34KB active true")
check(pbool(bdoc, b"items/1/active", True) is False, "34KB active false")
check(pbool(bdoc, b"ok", False) is True, "34KB ok true")
rc, n, buf = pstring(bdoc, b"items/249/name", 16)
check(rc == ANJSON_OK and n == 9 and bytes(buf[:10]) == b"item-0249\x00", "34KB name")
rc, n, buf = pstring(bdoc, b"items/0/meta/note", 16)
check(rc == ANJSON_OK and n == 10 and bytes(buf[:11]) == b"json-bench\x00", "34KB note")
print(f"34KB: parsed bytes={len(big)} items={plen(bdoc, b'items')} id249={pu64(bdoc, b'items/249/id', 0)} score3={pf64(bdoc, b'items/3/score', 0.0)} active1={pbool(bdoc, b'items/1/active', True)}")

# --- free ---
lib.anjson_free(doc)
lib.anjson_free(bdoc)
lib.anjson_free(0)
lib.anjson_free(-1)
check(lib.anjson_type(0) == 0, "type(0) invalid")
print("free: valid/0/-1 no crash")

# --- parse/free/query loop ---
loop = 500
for i in range(loop):
    d, o = parse(SMALL)
    if d <= 0 or o != 0:
        raise AssertionError(f"loop parse failed at {i}")
    if ptype(d, b"c/2") != T_REAL or pu64(d, b"a", 0) != 42:
        raise AssertionError(f"loop query failed at {i}")
    if pstring(d, b"d/e", 3)[0] != ANJSON_OK:
        raise AssertionError(f"loop path_string failed at {i}")
    lib.anjson_free(d)
print(f"loop: {loop} parse/query/free cycles ok")

print(f"capi_smoke ok ({checks} checks)")
