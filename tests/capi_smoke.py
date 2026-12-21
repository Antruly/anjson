#!/usr/bin/env python3
"""Smoke-test the anjson C ABI shared library through ctypes."""
import ctypes
import json
import struct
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


# --- DOM access, iterators and RFC 6901 JSON Pointer ---
c_void = ctypes.c_void_p
lib.anjson_doc_root.argtypes = [c_i64]
lib.anjson_doc_root.restype = c_void
lib.anjson_val_type.argtypes = [c_void]
lib.anjson_val_type.restype = c_u32
lib.anjson_val_is_null.argtypes = [c_void]
lib.anjson_val_is_null.restype = c_bool
lib.anjson_obj_len.argtypes = [c_void]
lib.anjson_obj_len.restype = c_i64
lib.anjson_arr_len.argtypes = [c_void]
lib.anjson_arr_len.restype = c_i64
lib.anjson_obj_get.argtypes = [c_void, c_void]
lib.anjson_obj_get.restype = c_void
lib.anjson_obj_getn.argtypes = [c_void, c_void, c_size]
lib.anjson_obj_getn.restype = c_void
lib.anjson_arr_get.argtypes = [c_void, c_size]
lib.anjson_arr_get.restype = c_void
lib.anjson_arr_get_first.argtypes = [c_void]
lib.anjson_arr_get_first.restype = c_void
lib.anjson_arr_get_last.argtypes = [c_void]
lib.anjson_arr_get_last.restype = c_void
lib.anjson_str_len.argtypes = [c_void]
lib.anjson_str_len.restype = c_i64
lib.anjson_str_data.argtypes = [c_void, c_size_p]
lib.anjson_str_data.restype = c_void
lib.anjson_str_copy.argtypes = [c_void, c_void, c_size, c_size_p]
lib.anjson_str_copy.restype = c_i64
lib.anjson_val_i64.argtypes = [c_void, c_i64]
lib.anjson_val_i64.restype = c_i64
lib.anjson_val_u64.argtypes = [c_void, c_u64]
lib.anjson_val_u64.restype = c_u64
lib.anjson_val_f64.argtypes = [c_void, c_f64]
lib.anjson_val_f64.restype = c_f64
lib.anjson_val_bool.argtypes = [c_void, c_bool]
lib.anjson_val_bool.restype = c_bool
lib.anjson_val_raw.argtypes = [c_void, c_u64]
lib.anjson_val_raw.restype = c_u64
lib.anjson_obj_iter_init.argtypes = [c_void, c_void]
lib.anjson_obj_iter_init.restype = c_bool
lib.anjson_obj_iter_has_next.argtypes = [c_void]
lib.anjson_obj_iter_has_next.restype = c_bool
lib.anjson_obj_iter_next.argtypes = [c_void]
lib.anjson_obj_iter_next.restype = c_void
lib.anjson_obj_iter_key.argtypes = [c_void, c_size_p]
lib.anjson_obj_iter_key.restype = c_void
lib.anjson_obj_iter_next_kv.argtypes = [c_void, c_void]
lib.anjson_obj_iter_next_kv.restype = c_i64
lib.anjson_obj_iter_free.argtypes = [c_void]
lib.anjson_obj_iter_free.restype = None
lib.anjson_arr_iter_init.argtypes = [c_void, c_void]
lib.anjson_arr_iter_init.restype = c_bool
lib.anjson_arr_iter_has_next.argtypes = [c_void]
lib.anjson_arr_iter_has_next.restype = c_bool
lib.anjson_arr_iter_next.argtypes = [c_void]
lib.anjson_arr_iter_next.restype = c_void
lib.anjson_arr_iter_free.argtypes = [c_void]
lib.anjson_arr_iter_free.restype = None
lib.anjson_ptr_get.argtypes = [c_i64, c_void, c_size]
lib.anjson_ptr_get.restype = c_void


def mkval(a, n):
    return lib.anjson_ptr_get(a, n, 0)


def root_of(d):
    return lib.anjson_doc_root(d)


def oget(obj, key):
    if key is None:
        return lib.anjson_obj_get(obj, None)
    kb = key if isinstance(key, bytes) else key.encode()
    a = ctypes.create_string_buffer(kb + b"\x00")
    return lib.anjson_obj_get(obj, ctypes.cast(a, c_void))


def ogetn(obj, key, n=None):
    if key is None:
        return lib.anjson_obj_getn(obj, None, 0 if n is None else n)
    kb = key if isinstance(key, bytes) else key.encode()
    if n is None:
        n = len(kb)
    a = ctypes.create_string_buffer(kb + b"\x00")
    return lib.anjson_obj_getn(obj, ctypes.cast(a, c_void), n)


def ptr_v(d, path):
    if path is None:
        return lib.anjson_ptr_get(d, None, 0)
    pb = path if isinstance(path, bytes) else path.encode()
    a = ctypes.create_string_buffer(pb + b"\x00")
    return lib.anjson_ptr_get(d, ctypes.cast(a, c_void), len(pb))


def sbytes(v):
    n = c_size(0xDEAD)
    p = lib.anjson_str_data(v, ctypes.byref(n))
    if not p:
        return None, n.value
    return ctypes.string_at(p, n.value), n.value


dom_doc_json = json.dumps({
    "obj": {"a": 1, "nested": {"k": "v"}},
    "arr": [1, "two", 3.5, True, None, [], {}, [7, {"z": 8}]],
    "empty_obj": {},
    "empty_arr": [],
    "u": "héllo 中文 😀",
    "esc": "line\nquote\"slash\\tab\t",
    "nulstr": "a\u0000b",
    "slash/key": 10,
    "tilde~key": 20,
    "quote\"key": 30,
    "back\\key": 40,
    "newline\nkey": 50,
    "空 键": 60,
    "nul\u0000key": 70,
    "long": "L" * 6000,
    "i64min": -9223372036854775808,
    "i64max": 9223372036854775807,
    "u64max": 18446744073709551615,
    "neg": -17,
    "zero": 0,
    "negzero": -0.0,
    "real": 1.5,
    "tiny": 1e-300,
    "false": False,
    "true": True,
    "null": None,
}, ensure_ascii=False, separators=(",", ":")).encode("utf-8")

ddoc, doff = parse(dom_doc_json)
check(ddoc > 0 and doff == 0, "dom doc parse")
droot = root_of(ddoc)
check(droot is not None, "doc_root non-null")
check(lib.anjson_val_type(droot) == T_OBJECT, "val_type object")
check(lib.anjson_obj_len(droot) == 26, "obj_len 26")
check(lib.anjson_val_is_null(droot) is False, "root not null")
check(lib.anjson_obj_len(None) == -1, "obj_len NULL -1")
check(lib.anjson_arr_len(None) == -1, "arr_len NULL -1")
check(lib.anjson_str_len(None) == -1, "str_len NULL -1")
check(lib.anjson_val_type(None) == T_INVALID, "val_type NULL 0")
check(lib.anjson_val_is_null(None) is False, "is_null NULL false")

obj = ogetn(droot, b"obj")
check(lib.anjson_val_type(obj) == T_OBJECT and lib.anjson_obj_len(obj) == 2,
      "obj member")
check(lib.anjson_arr_len(obj) == -1, "arr_len of object -1")
check(lib.anjson_str_len(obj) == -1, "str_len of object -1")
nested = ogetn(obj, b"nested")
check(lib.anjson_val_type(nested) == T_OBJECT, "nested object")
kv = ogetn(nested, b"k")
check(lib.anjson_val_type(kv) == T_STRING and sbytes(kv) == (b"v", 1),
      "nested string")
check(oget(obj, b"a") is not None, "obj_get cstr")
check(ogetn(obj, b"a") is not None, "obj_getn")
check(ogetn(obj, b"a", 0) is None, "obj_getn wrong len")
check(ogetn(obj, b"", 0) is None, "obj_getn empty missing")
check(oget(obj, None) is None, "obj_get NULL key")
check(ogetn(obj, b"a", 1) is not None, "obj_getn len 1")
nullkey = ctypes.create_string_buffer(b"a")
check(lib.anjson_obj_getn(obj, None, 1) is None, "obj_getn NULL key len>0")
# Root has an empty key? not in dom_doc_json; test separate
edoc, _ = parse(b'{"":42,"a":1}')
eroot = root_of(edoc)
check(ogetn(eroot, None, 0) is not None and
      lib.anjson_val_u64(ogetn(eroot, None, 0), 0) == 42,
      "obj_getn NULL/0 empty key")
check(ogetn(eroot, b"", 0) is not None, "obj_getn empty key")
check(ogetn(eroot, b"b", 1) is None, "obj_getn missing")
lib.anjson_free(edoc)

# typed getters and edge values
check(lib.anjson_val_i64(ogetn(droot, b"i64min"), 7) == -9223372036854775808,
      "i64 min")
check(lib.anjson_val_i64(ogetn(droot, b"i64max"), 7) == 9223372036854775807,
      "i64 max")
check(lib.anjson_val_u64(ogetn(droot, b"u64max"), 7) == 18446744073709551615,
      "u64 max")
check(lib.anjson_val_i64(ogetn(droot, b"u64max"), -99) == -99,
      "i64 overflow fallback")
check(lib.anjson_val_u64(ogetn(droot, b"neg"), 99) == 99,
      "u64 negative fallback")
check(lib.anjson_val_i64(ogetn(droot, b"neg"), 0) == -17, "neg i64")
check(lib.anjson_val_i64(ogetn(droot, b"real"), 99) == 99,
      "i64 real fallback")
check(abs(lib.anjson_val_f64(ogetn(droot, b"real"), 0.0) - 1.5) < 1e-12,
      "real f64")
check(abs(lib.anjson_val_f64(ogetn(droot, b"obj"), 2.25) - 2.25) < 1e-12,
      "f64 mismatch fallback")
check(abs(lib.anjson_val_f64(ogetn(droot, b"neg"), 0.0) + 17.0) < 1e-12,
      "int to f64")
check(lib.anjson_val_bool(ogetn(droot, b"true"), False) is True, "bool true")
check(lib.anjson_val_bool(ogetn(droot, b"false"), True) is False, "bool false")
check(lib.anjson_val_bool(ogetn(droot, b"null"), True) is True,
      "bool mismatch fallback")
nv = ogetn(droot, b"null")
check(nv is not None and lib.anjson_val_is_null(nv) is True, "null handle")
check(lib.anjson_val_u64(nv, 123) == 123, "u64 null fallback")
raw_real = lib.anjson_val_raw(ogetn(droot, b"real"), 0)
check(raw_real == int.from_bytes(struct.pack("<d", 1.5), "little"),
      "val_raw real IEEE bits")
check(lib.anjson_val_raw(ogetn(droot, b"i64min"), 0) ==
      (-9223372036854775808) & 0xFFFFFFFFFFFFFFFF, "val_raw int bits")
check(lib.anjson_val_raw(ogetn(droot, b"true"), 0) == 1, "val_raw bool")
check(lib.anjson_val_raw(nv, 0) == 0, "val_raw null")
check(lib.anjson_val_raw(ogetn(droot, b"u"), 55) == 55, "val_raw mismatch")
for badv in [None]:
    check(lib.anjson_val_i64(badv, 11) == 11, "i64 NULL fallback")
    check(lib.anjson_val_u64(badv, 12) == 12, "u64 NULL fallback")
    check(abs(lib.anjson_val_f64(badv, 3.5) - 3.5) < 1e-12, "f64 NULL fallback")
    check(lib.anjson_val_bool(badv, True) is True, "bool NULL fallback")
    check(lib.anjson_val_raw(badv, 77) == 77, "raw NULL fallback")

# strings: unicode, escaped, embedded NUL, long, borrowed data and copy semantics
for key, want in [(b"u", "héllo 中文 😀".encode()),
                  (b"esc", b"line\nquote\"slash\\tab\t"),
                  (b"nulstr", b"a\x00b"),
                  (b"long", b"L" * 6000)]:
    sv = ogetn(droot, key)
    check(lib.anjson_val_type(sv) == T_STRING, f"string type {key}")
    check(lib.anjson_str_len(sv) == len(want), f"str_len {key}")
    got, n = sbytes(sv)
    check(got == want and n == len(want), f"str_data {key}")
    # copy with NUL room
    buf = (ctypes.c_ubyte * (len(want) + 1))()
    ctypes.memset(buf, 0xAA, len(want) + 1)
    on = c_size(0xDEAD)
    rc = lib.anjson_str_copy(sv, buf, len(want) + 1, ctypes.byref(on))
    check(rc == ANJSON_OK and on.value == len(want) and bytes(buf[:len(want)]) == want
          and buf[len(want)] == 0, f"str_copy NUL {key}")
    # exact cap (no NUL)
    buf2 = (ctypes.c_ubyte * max(1, len(want)))()
    ctypes.memset(buf2, 0xAA, max(1, len(want)))
    rc = lib.anjson_str_copy(sv, buf2, len(want), ctypes.byref(on))
    check(rc == ANJSON_OK and on.value == len(want) and bytes(buf2) == want,
          f"str_copy exact {key}")
    # size query
    on = c_size(0xDEAD)
    rc = lib.anjson_str_copy(sv, None, 0, ctypes.byref(on))
    check((rc == ANJSON_OK and on.value == 0) if len(want) == 0 else
          (rc == ERR_BUFFER_TOO_SMALL and on.value == len(want)),
          f"str_copy size query {key}")
    # too small
    on = c_size(0xDEAD)
    rc = lib.anjson_str_copy(sv, buf, max(0, len(want) - 1), ctypes.byref(on))
    check((rc == ERR_BUFFER_TOO_SMALL and on.value == len(want))
          if len(want) > 0 else rc == ANJSON_OK,
          f"str_copy too small {key}")
# empty string
ev_doc, _ = parse(b'{"s":""}')
ev = ogetn(root_of(ev_doc), b"s")
check(lib.anjson_str_len(ev) == 0 and sbytes(ev) == (b"", 0), "empty string data")
on = c_size(0xDEAD)
rc = lib.anjson_str_copy(ev, None, 0, ctypes.byref(on))
check(rc == ANJSON_OK and on.value == 0, "empty string size query ok")
buf = (ctypes.c_ubyte * 1)()
buf[0] = 0xAA
rc = lib.anjson_str_copy(ev, buf, 1, ctypes.byref(on))
check(rc == ANJSON_OK and on.value == 0 and buf[0] == 0, "empty string NUL")
lib.anjson_free(ev_doc)
# string error semantics
on = c_size(0xDEAD)
check(lib.anjson_str_copy(ogetn(droot, b"obj"), buf, 1, ctypes.byref(on)) ==
      ERR_MISSING and on.value == 0, "str_copy non-string")
check(lib.anjson_str_copy(None, buf, 1, ctypes.byref(on)) == ERR_MISSING,
      "str_copy NULL val")
check(lib.anjson_str_copy(ogetn(droot, b"u"), buf, 1, None) ==
      ERR_INVALID_ARGUMENT, "str_copy out_len NULL")
on = c_size(0xDEAD)
check(lib.anjson_str_copy(ogetn(droot, b"u"), None, 1, ctypes.byref(on)) ==
      ERR_INVALID_ARGUMENT and on.value == 0, "str_copy out NULL cap>0")
on = c_size(0xDEAD)
check(lib.anjson_str_data(ogetn(droot, b"obj"), ctypes.byref(on)) is None and
      on.value == 0, "str_data non-string NULL")
check(lib.anjson_str_data(None, None) is None, "str_data NULL val/outlen")

# escaped / unicode keys via obj_getn and pointer
key_cases = [
    ("slash/key", b"slash/key", 10),
    ("tilde~key", b"tilde~key", 20),
    ('quote"key', b'quote"key', 30),
    ("back\\key", b"back\\key", 40),
    ("newline\nkey", b"newline\nkey", 50),
    ("空 键", "空 键".encode(), 60),
    ("nul\x00key", b"nul\x00key", 70),
]
for textual, raw, want in key_cases:
    v = ogetn(droot, raw)
    check(v is not None and lib.anjson_val_u64(v, 0) == want,
          f"unicode/escaped key obj_getn {textual!r}")
    ptrpath = b"/" + raw.replace(b"~", b"~0").replace(b"/", b"~1")
    pv = ptr_v(ddoc, ptrpath)
    check(pv is not None and lib.anjson_val_u64(pv, 0) == want,
          f"unicode/escaped key pointer {textual!r}")

# arrays, nested containers, empty containers
arrv = ogetn(droot, b"arr")
check(lib.anjson_arr_len(arrv) == 8, "arr_len 8")
check(lib.anjson_val_type(lib.anjson_arr_get_first(arrv)) == T_INT,
      "arrv first int")
check(lib.anjson_val_type(lib.anjson_arr_get_last(arrv)) == T_ARRAY,
      "arrv last array")
check(lib.anjson_val_type(lib.anjson_arr_get(arrv, 0)) == T_INT, "arrv 0")
check(lib.anjson_val_type(lib.anjson_arr_get(arrv, 1)) == T_STRING, "arrv 1")
check(lib.anjson_val_type(lib.anjson_arr_get(arrv, 2)) == T_REAL, "arrv 2")
check(lib.anjson_val_type(lib.anjson_arr_get(arrv, 3)) == T_BOOL, "arrv 3")
check(lib.anjson_val_is_null(lib.anjson_arr_get(arrv, 4)) is True, "arrv 4 null")
check(lib.anjson_arr_len(lib.anjson_arr_get(arrv, 5)) == 0 and
      lib.anjson_val_type(lib.anjson_arr_get(arrv, 5)) == T_ARRAY,
      "arrv 5 empty arrv")
check(lib.anjson_obj_len(lib.anjson_arr_get(arrv, 6)) == 0 and
      lib.anjson_val_type(lib.anjson_arr_get(arrv, 6)) == T_OBJECT,
      "arrv 6 empty obj")
sub = lib.anjson_arr_get(arrv, 7)
check(lib.anjson_arr_len(sub) == 2 and
      lib.anjson_val_u64(lib.anjson_arr_get(sub, 0), 0) == 7 and
      lib.anjson_val_u64(ogetn(lib.anjson_arr_get(sub, 1), b"z"), 0) == 8,
      "arrv 7 nested")
check(lib.anjson_arr_get(arrv, 8) is None, "arrv out of range")
check(lib.anjson_arr_get(arrv, 999999) is None, "arrv huge index")
check(lib.anjson_arr_get(None, 0) is None, "arr_get NULL")
check(lib.anjson_arr_get_first(None) is None, "arr_first NULL")
check(lib.anjson_arr_get_last(None) is None, "arr_last NULL")
check(lib.anjson_arr_get(obj, 0) is None, "arr_get on object")
check(lib.anjson_arr_get_first(ogetn(droot, b"empty_arr")) is None,
      "empty arrv first None")
check(lib.anjson_arr_get_last(ogetn(droot, b"empty_arr")) is None,
      "empty arrv last None")
# container-skipping sibling traversal
skip_doc, _ = parse(b'[{"a":1},[2,3],4,{"b":[5,6]},7]')
sroot = root_of(skip_doc)
sarr = lib.anjson_arr_get(sroot, 0) if lib.anjson_val_type(sroot) == T_ARRAY else sroot
check(lib.anjson_arr_len(sroot) == 5, "skip arrv len")
check(lib.anjson_val_u64(ogetn(lib.anjson_arr_get(sroot, 0), b"a"), 0) == 1,
      "skip idx 0 object")
check(lib.anjson_val_u64(lib.anjson_arr_get(lib.anjson_arr_get(sroot, 1), 1), 0) == 3,
      "skip idx 1 nested arrv")
check(lib.anjson_val_u64(lib.anjson_arr_get(sroot, 2), 0) == 4, "skip idx 2 int")
check(lib.anjson_val_u64(lib.anjson_arr_get(
    ogetn(lib.anjson_arr_get(sroot, 3), b"b"), 0), 0) == 5, "skip idx 3 obj")
check(lib.anjson_val_u64(lib.anjson_arr_get(sroot, 4), 0) == 7, "skip idx 4 int")
check(lib.anjson_val_u64(ptr_v(skip_doc, "/3/b/1"), 0) == 6, "skip ptr idx 3")
lib.anjson_free(skip_doc)

# duplicate keys: first wins in lookup, iterator preserves both in order
dup_doc, _ = parse(b'{"a":1,"b":2,"a":3,"a":4,"c":5}')
dup_root = root_of(dup_doc)
check(lib.anjson_obj_len(dup_root) == 5, "duplicate obj len 5")
check(lib.anjson_val_u64(ogetn(dup_root, b"a"), 0) == 1, "duplicate first wins")
check(lib.anjson_val_u64(ptr_v(dup_doc, "/a"), 0) == 1, "ptr duplicate first")
it = (ctypes.c_uint64 * 8)()
check(lib.anjson_obj_iter_init(dup_root, it) is True, "dup obj iter init")
dup_seen = []
while True:
    entry = (ctypes.c_uint64 * 4)()
    rc = lib.anjson_obj_iter_next_kv(it, ctypes.byref(entry))
    if rc == 0:
        break
    check(rc == 1, "dup iter rc")
    kp, kl, vp = entry[0], entry[1], entry[2]
    dup_seen.append((ctypes.string_at(kp, kl), lib.anjson_val_u64(vp, 0)))
check(dup_seen == [(b"a", 1), (b"b", 2), (b"a", 3), (b"a", 4), (b"c", 5)],
      "duplicate iterator order/values")
# frame the hidden duplicate via pointer? both libs use first for /a; iteration sees all
lib.anjson_free(dup_doc)

# object iterator: full traversal, key/val order, next + key variant, empty/invalid
it = (ctypes.c_uint64 * 8)()
check(lib.anjson_obj_iter_init(droot, it) is True, "obj iter init")
check(lib.anjson_obj_iter_has_next(it) is True, "obj iter has next")
expected_keys = list(json.loads(dom_doc_json.decode("utf-8")).keys())
got_keys = []
count = 0
while lib.anjson_obj_iter_has_next(it):
    v = lib.anjson_obj_iter_next(it)
    check(v is not None, "obj iter next non-null")
    kn = c_size(0xDEAD)
    kp = lib.anjson_obj_iter_key(it, ctypes.byref(kn))
    check(bool(kp), "obj iter key non-null")
    got_keys.append(ctypes.string_at(kp, kn.value))
    count += 1
    check(lib.anjson_val_type(v) != T_INVALID, "obj iter val type")
lib.anjson_obj_iter_free(it)
check(count == 26 and got_keys == [k.encode("utf-8") for k in expected_keys],
      "obj iterator full order/count")
# exact empty/invalid iterator behavior
empty_it = (ctypes.c_uint64 * 8)()
check(lib.anjson_obj_iter_init(ogetn(droot, b"empty_obj"), empty_it) is True,
      "empty obj iter init true")
check(lib.anjson_obj_iter_has_next(empty_it) is False, "empty obj has_next false")
check(lib.anjson_obj_iter_next(empty_it) is None, "empty obj next None")
check(lib.anjson_obj_iter_init(obj, empty_it) is True, "reinit obj")
check(lib.anjson_obj_iter_init(arrv, empty_it) is False, "obj init non-object false")
check(lib.anjson_obj_iter_init(None, empty_it) is False, "obj init NULL false")
check(lib.anjson_obj_iter_init(droot, None) is False, "obj init iter NULL false")
check(lib.anjson_obj_iter_next(None) is None, "obj next NULL iter")
check(lib.anjson_obj_iter_key(None, None) is None, "obj key NULL iter")
check(lib.anjson_obj_iter_next_kv(None, None) == -1, "obj kv invalid args")
lib.anjson_obj_iter_free(empty_it)
check(lib.anjson_obj_iter_has_next(None) is False, "obj has_next NULL")

# array iterator full traversal
ait = (ctypes.c_uint64 * 8)()
check(lib.anjson_arr_iter_init(arrv, ait) is True, "arrv iter init")
check(lib.anjson_arr_iter_has_next(ait) is True, "arrv iter has_next")
arr_types = []
arr_vals = []
while lib.anjson_arr_iter_has_next(ait):
    v = lib.anjson_arr_iter_next(ait)
    check(v is not None, "arrv next non-null")
    arr_types.append(lib.anjson_val_type(v))
    if arr_types[-1] == T_INT:
        arr_vals.append(lib.anjson_val_u64(v, 0))
    else:
        arr_vals.append(None)
check(arr_types == [T_INT, T_STRING, T_REAL, T_BOOL, T_NULL, T_ARRAY,
                    T_OBJECT, T_ARRAY], "arrv iterator types/order")
check(lib.anjson_arr_iter_next(ait) is None, "arrv iter end NULL")
lib.anjson_arr_iter_free(ait)
empty_ait = (ctypes.c_uint64 * 8)()
check(lib.anjson_arr_iter_init(ogetn(droot, b"empty_arr"), empty_ait) is True,
      "empty arrv init true")
check(lib.anjson_arr_iter_has_next(empty_ait) is False, "empty arrv has_next false")
check(lib.anjson_arr_iter_next(empty_ait) is None, "empty arrv next None")
check(lib.anjson_arr_iter_init(obj, empty_ait) is False, "arrv init non-array false")
check(lib.anjson_arr_iter_init(None, empty_ait) is False, "arrv init NULL false")
check(lib.anjson_arr_iter_next(None) is None, "arrv next NULL iter")
check(lib.anjson_arr_iter_has_next(None) is False, "arrv has_next NULL")
lib.anjson_arr_iter_free(empty_ait)

# JSON Pointer: root/escapes/arrays/boundaries/errors
check(ptr_v(ddoc, "") is droot or lib.anjson_val_type(ptr_v(ddoc, "")) == T_OBJECT,
      "ptr empty root")
check(lib.anjson_val_type(lib.anjson_ptr_get(ddoc, None, 0)) == T_OBJECT,
      "ptr NULL/0 root")
check(ptr_v(ddoc, "/obj/a") is not None and
      lib.anjson_val_u64(ptr_v(ddoc, "/obj/a"), 0) == 1, "ptr nested")
check(sbytes(ptr_v(ddoc, "/obj/nested/k")) == (b"v", 1), "ptr nested string")
check(lib.anjson_arr_len(ptr_v(ddoc, "/arr")) == 8, "ptr arr")
check(lib.anjson_val_u64(ptr_v(ddoc, "/arr/0"), 0) == 1, "ptr arr 0")
check(sbytes(ptr_v(ddoc, "/arr/1")) == (b"two", 3), "ptr arr 1 str")
check(lib.anjson_val_type(ptr_v(ddoc, "/arr/7/1")) == T_OBJECT, "ptr arr nested obj")
check(lib.anjson_val_u64(ptr_v(ddoc, "/arr/7/1/z"), 0) == 8, "ptr deep arr")
check(lib.anjson_val_is_null(ptr_v(ddoc, "/null")) is True, "ptr to null nonnull")
check(ptr_v(ddoc, "/null") is not None, "ptr null value handle non-null")
check(ptr_v(ddoc, "/missing") is None, "ptr missing")
check(ptr_v(ddoc, "/obj/missing") is None, "ptr nested missing")
check(ptr_v(ddoc, "/obj/a/x") is None, "ptr type mismatch scalar")
check(ptr_v(ddoc, "/obj/0") is None, "ptr index into object missing")
check(ptr_v(ddoc, "/arr/a") is None, "ptr nonnumeric array")
check(ptr_v(ddoc, "/arr/-1") is None, "ptr negative array")
check(ptr_v(ddoc, "/arr/-") is None, "ptr dash array")
check(ptr_v(ddoc, "/arr/+1") is None, "ptr plus array")
check(ptr_v(ddoc, "/arr/01") is None, "ptr leading zero array")
check(ptr_v(ddoc, "/arr/00") is None, "ptr double zero array")
check(ptr_v(ddoc, "/arr/8") is None, "ptr out of range array")
check(ptr_v(ddoc, "/arr/999999999999999999999999") is None, "ptr overflow array")
check(ptr_v(ddoc, "/arr/") is None, "ptr empty array token")
check(ptr_v(ddoc, b"/esc") is not None, "ptr escaped value")
check(ptr_v(ddoc, b"/slash~1key") is not None and
      lib.anjson_val_u64(ptr_v(ddoc, b"/slash~1key"), 0) == 10, "ptr ~1")
check(ptr_v(ddoc, b"/tilde~0key") is not None and
      lib.anjson_val_u64(ptr_v(ddoc, b"/tilde~0key"), 0) == 20, "ptr ~0")
check(ptr_v(ddoc, b"/slash~01key") is None, "ptr ~01 left-to-right")
check(ptr_v(ddoc, b"/a~2b") is None, "ptr invalid escape ~2")
check(ptr_v(ddoc, b"/tilde~") is None, "ptr trailing tilde")
check(ptr_v(ddoc, b"noslash") is None, "ptr no leading slash")
check(ptr_v(ddoc, b"obj/a") is None, "ptr relative no slash")
check(lib.anjson_ptr_get(0, None, 0) is None, "ptr invalid doc 0")
check(lib.anjson_ptr_get(-1, None, 0) is None, "ptr invalid doc -1")
check(lib.anjson_ptr_get(ddoc, None, 1) is None, "ptr NULL len>0")
check(ptr_v(ddoc, b"//") is None, "ptr double slash missing")
# embedded NUL key/pointer
nulpath = b"/nul\x00key"
check(ptr_v(ddoc, nulpath) is not None and
      lib.anjson_val_u64(ptr_v(ddoc, nulpath), 0) == 70, "ptr NUL token key")
# long path > cache size
long_doc, _ = parse(b'{"' + b"k" * 80 + b'":{"v":9}}')
long_path = b"/" + b"k" * 80 + b"/v"
check(lib.anjson_val_u64(ptr_v(long_doc, long_path), 0) == 9,
      "long pointer > cache line")
lib.anjson_free(long_doc)
# many paths force cache collisions/eviction; every lookup must stay exact
many = {f"k{i}": i for i in range(300)}
many_json = json.dumps(many, separators=(",", ":")).encode()
mdoc, _ = parse(many_json)
for rep in range(3):
    for i in range(300):
        v = ptr_v(mdoc, f"/k{i}")
        check(v is not None and lib.anjson_val_u64(v, 0) == i,
              f"ptr eviction {rep}/{i}")
    check(ptr_v(mdoc, "/k0x") is None, "ptr eviction miss")
lib.anjson_free(mdoc)
# root scalar pointer behavior
for lit, ty in [(b"null", T_NULL), (b"true", T_BOOL), (b"123", T_INT),
                (b"1.5", T_REAL), (b'"x"', T_STRING), (b"[]", T_ARRAY),
                (b"{}", T_OBJECT)]:
    sd, _ = parse(lit)
    r = root_of(sd)
    check(r is not None and lib.anjson_val_type(r) == ty, f"scalar root {lit}")
    check(lib.anjson_val_type(ptr_v(sd, "")) == ty, f"scalar ptr root {lit}")
    check(ptr_v(sd, "/x") is None, f"scalar ptr child miss {lit}")
    if ty == T_ARRAY:
        check(ptr_v(sd, "/0") is None, "empty arr ptr 0 miss")
    if ty == T_OBJECT:
        check(ptr_v(sd, "/") is None, "empty obj ptr empty key miss")
    lib.anjson_free(sd)
# pointer escaping matched decoded key with ~1/~0 and ~01 literal
esc_doc, _ = parse(b'{"a/b":1,"m~n":2,"~1":3,"~0":4,"":5,"a":{"b":[6,7]}}')
check(lib.anjson_val_u64(ptr_v(esc_doc, "/a~1b"), 0) == 1, "esc doc a/b")
check(lib.anjson_val_u64(ptr_v(esc_doc, "/m~0n"), 0) == 2, "esc doc m~n")
check(lib.anjson_val_u64(ptr_v(esc_doc, "/~01"), 0) == 3, "esc doc ~1")
check(lib.anjson_val_u64(ptr_v(esc_doc, "/~00"), 0) == 4, "esc doc ~0")
check(lib.anjson_val_u64(ptr_v(esc_doc, "/"), 0) == 5, "esc doc empty key")
check(lib.anjson_val_u64(ptr_v(esc_doc, "/a/b/1"), 0) == 7, "esc doc nested")
check(ptr_v(esc_doc, "/") is not None, "esc doc empty key ptr")
lib.anjson_free(esc_doc)

lib.anjson_free(ddoc)
# value handles are invalidated by free; just exercise free of docs with
# materialized strings/keys/proxy pools and pointer cache
gc_doc, _ = parse(b'{"k\\u0065y":"v\\n1","z":[1,2,3]}')
gv = root_of(gc_doc)
check(sbytes(ogetn(gv, b"key")) == (b"v\n1", 3), "materialized gc doc")
it = (ctypes.c_uint64 * 8)()
lib.anjson_obj_iter_init(gv, it)
entry = (ctypes.c_uint64 * 4)()
while lib.anjson_obj_iter_next_kv(it, ctypes.byref(entry)) == 1:
    pass
lib.anjson_ptr_get(gc_doc, b"/z/1", 5)
lib.anjson_free(gc_doc)
# fast-parser document (small ASCII) with escaped value string
fdoc, _ = parse(b'{"a":"x\\ny","b":["z",1],"c":{"d":true}}')
froot = root_of(fdoc)
check(sbytes(ogetn(froot, b"a")) == (b"x\ny", 3), "fast parser escaped value str")
fit = (ctypes.c_uint64 * 8)()
check(lib.anjson_obj_iter_init(froot, fit) is True, "fast parser iter init")
fkeys = []
fentry = (ctypes.c_uint64 * 4)()
while lib.anjson_obj_iter_next_kv(fit, ctypes.byref(fentry)) == 1:
    fkeys.append(ctypes.string_at(fentry[0], fentry[1]))
check(fkeys == [b"a", b"b", b"c"], "fast parser iter keys")
check(lib.anjson_val_type(ptr_v(fdoc, "/c/d")) == T_BOOL, "fast parser ptr")
lib.anjson_free(fdoc)
print("dom/iter/pointer: access/identifiers/iterators/RFC6901 ok")
print(f"capi_smoke ok ({checks} checks)")
