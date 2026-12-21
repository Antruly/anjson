#!/usr/bin/env python3
"""Smoke-test the anjson_mut_* mutable DOM C ABI via ctypes."""
import ctypes, math
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "build" / "libanjson.so"
if not LIB.is_file():
    raise SystemExit(f"missing {LIB}; run make lib first")
lib = ctypes.CDLL(str(LIB))
i64, u64, u32, f64, cbool = ctypes.c_int64, ctypes.c_uint64, ctypes.c_uint32, ctypes.c_double, ctypes.c_bool
size, vp, sizep = ctypes.c_size_t, ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)
SIG = {
    "anjson_mut_new": ([], i64), "anjson_mut_free": ([i64], None),
    "anjson_mut_parse": ([vp, size, sizep], i64),
    "anjson_mut_write": ([i64, u32, vp, size, sizep], i64),
    "anjson_mut_get_root": ([i64], i64), "anjson_mut_set_root": ([i64, i64], i64),
    "anjson_mut_new_null": ([i64], i64), "anjson_mut_new_bool": ([i64, cbool], i64),
    "anjson_mut_new_i64": ([i64, i64], i64), "anjson_mut_new_u64": ([i64, u64], i64),
    "anjson_mut_new_f64": ([i64, f64], i64), "anjson_mut_new_strn": ([i64, vp, size], i64),
    "anjson_mut_new_obj": ([i64], i64), "anjson_mut_new_arr": ([i64], i64),
    "anjson_mut_obj_get": ([i64, vp, size], i64),
    "anjson_mut_obj_get_ptr": ([i64, vp, size], i64),
    "anjson_mut_obj_add": ([i64, vp, size, i64], i64),
    "anjson_mut_obj_put": ([i64, vp, size, i64], i64),
    "anjson_mut_obj_remove": ([i64, vp, size], i64),
    "anjson_mut_put_null": ([i64, i64, vp, size], i64),
    "anjson_mut_put_bool": ([i64, i64, vp, size, cbool], i64),
    "anjson_mut_put_i64": ([i64, i64, vp, size, i64], i64),
    "anjson_mut_put_u64": ([i64, i64, vp, size, u64], i64),
    "anjson_mut_put_f64": ([i64, i64, vp, size, f64], i64),
    "anjson_mut_put_string": ([i64, i64, vp, size, vp, size], i64),
    "anjson_mut_put_obj": ([i64, i64, vp, size], i64),
    "anjson_mut_put_arr": ([i64, i64, vp, size], i64),
    "anjson_mut_obj_add_null": ([i64, i64, vp, size], i64),
    "anjson_mut_obj_add_bool": ([i64, i64, vp, size, cbool], i64),
    "anjson_mut_obj_add_i64": ([i64, i64, vp, size, i64], i64),
    "anjson_mut_obj_add_u64": ([i64, i64, vp, size, u64], i64),
    "anjson_mut_obj_add_f64": ([i64, i64, vp, size, f64], i64),
    "anjson_mut_obj_add_string": ([i64, i64, vp, size, vp, size], i64),
    "anjson_mut_obj_add_obj": ([i64, i64, vp, size], i64),
    "anjson_mut_obj_add_arr": ([i64, i64, vp, size], i64),
    "anjson_mut_arr_get": ([i64, i64], i64),
    "anjson_mut_arr_append": ([i64, i64], i64),
    "anjson_mut_arr_set": ([i64, i64, i64], i64),
    "anjson_mut_arr_remove": ([i64, i64], i64),
    "anjson_mut_arr_insert": ([i64, i64, i64], i64),
    "anjson_mut_arr_add_null": ([i64, i64], i64),
    "anjson_mut_arr_add_bool": ([i64, i64, cbool], i64),
    "anjson_mut_arr_add_i64": ([i64, i64, i64], i64),
    "anjson_mut_arr_add_u64": ([i64, i64, u64], i64),
    "anjson_mut_arr_add_f64": ([i64, i64, f64], i64),
    "anjson_mut_arr_add_string": ([i64, i64, vp, size], i64),
    "anjson_mut_arr_add_obj": ([i64, i64], i64),
    "anjson_mut_arr_add_arr": ([i64, i64], i64),
    "anjson_mut_get_type": ([i64], u32), "anjson_mut_get_len": ([i64], i64),
    "anjson_mut_get_string": ([i64, vp, size, sizep], i64),
    "anjson_mut_get_number": ([i64, vp], i64),
    "anjson_mut_get_i64": ([i64, i64], i64),
    "anjson_mut_get_u64": ([i64, u64], u64),
    "anjson_mut_get_f64": ([i64, f64], f64),
    "anjson_mut_get_bool": ([i64, cbool], cbool),
    "anjson_mut_deep_copy": ([i64, i64], i64),
    "anjson_mut_mem_copy": ([i64, i64], i64),
}
for _n, (_a, _r) in SIG.items():
    _f = getattr(lib, _n)
    _f.argtypes = _a
    _f.restype = _r
checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        raise AssertionError(what)


def buf(b):
    a = (ctypes.c_ubyte * max(1, len(b)))()
    if b:
        ctypes.memmove(a, b, len(b))
    return a


def sbuf(s):
    if isinstance(s, str):
        s = s.encode()
    return buf(s)


def write(d, flags=0):
    n = size(0)
    rc = lib.anjson_mut_write(d, flags, None, 0, ctypes.byref(n))
    if rc == 0:
        return 0, b""
    if rc != -5:
        return rc, None
    out = (ctypes.c_ubyte * (n.value + 1))()
    rc2 = lib.anjson_mut_write(d, flags, out, n.value + 1, ctypes.byref(n))
    return rc2, bytes(out[:n.value])


def parse(b):
    a = buf(b)
    off = size(0xDEAD)
    d = lib.anjson_mut_parse(a, len(b), ctypes.byref(off))
    return d, a, off.value


# ---- constructors, object/array access and mutation ----
d = lib.anjson_mut_new()
check(d > 0, "mut_new")
pnull = lib.anjson_mut_new_null(d)
pbool = lib.anjson_mut_new_bool(d, True)
pi = lib.anjson_mut_new_i64(d, -9223372036854775808)
pu = lib.anjson_mut_new_u64(d, 18446744073709551615)
pf = lib.anjson_mut_new_f64(d, 1.5)
ps = lib.anjson_mut_new_strn(d, buf(b"h\xc3\xa9\n"), 4)
po = lib.anjson_mut_new_obj(d)
pa = lib.anjson_mut_new_arr(d)
check(all(x > 0 for x in (pnull, pbool, pi, pu, pf, ps, po, pa)), "constructors")
check(lib.anjson_mut_get_type(pnull) == 1 and lib.anjson_mut_get_type(pbool) == 2, "types scalar")
check(lib.anjson_mut_get_type(pi) == 3 and lib.anjson_mut_get_type(pu) == 3, "types ints")
check(lib.anjson_mut_get_type(pf) == 4 and lib.anjson_mut_get_type(ps) == 5, "types real/str")
check(lib.anjson_mut_get_type(po) == 7 and lib.anjson_mut_get_type(pa) == 6, "types containers")
check(lib.anjson_mut_get_len(ps) == 4 and lib.anjson_mut_get_len(po) == 0 and lib.anjson_mut_get_len(pa) == 0, "lens")
check(lib.anjson_mut_get_i64(pi, 7) == -9223372036854775808, "i64 min")
check(lib.anjson_mut_get_u64(pu, 0) == 18446744073709551615, "u64 max")
check(lib.anjson_mut_get_f64(pf, 0.0) == 1.5, "f64 getter")
check(lib.anjson_mut_get_f64(pi, 0.0) == float(-9223372036854775808), "f64 from i64")
check(lib.anjson_mut_get_bool(pbool, False) is True, "bool getter")
num = ctypes.c_double(0.0)
check(lib.anjson_mut_get_number(pf, ctypes.byref(num)) == 0 and num.value == 1.5, "get_number real")
check(lib.anjson_mut_get_number(pnull, ctypes.byref(num)) == -3, "get_number mismatch")
# string buffer semantics
out = (ctypes.c_ubyte * 16)()
n = size(0)
check(lib.anjson_mut_get_string(ps, None, 0, ctypes.byref(n)) == -5 and n.value == 4, "get_string size")
check(lib.anjson_mut_get_string(ps, out, 3, ctypes.byref(n)) == -5 and n.value == 4, "get_string small")
memsetout = (ctypes.c_ubyte * 8)(*([0xAA] * 8))
check(lib.anjson_mut_get_string(ps, memsetout, 4, ctypes.byref(n)) == 0 and
      bytes(memsetout[:4]) == b"h\xc3\xa9\n" and memsetout[4] == 0xAA, "get_string exact")
check(lib.anjson_mut_get_string(ps, memsetout, 8, ctypes.byref(n)) == 0 and
      bytes(memsetout[:4]) == b"h\xc3\xa9\n" and memsetout[4] == 0, "get_string NUL")

root = lib.anjson_mut_new_obj(d)
check(lib.anjson_mut_set_root(d, root) == 0, "set_root")
check(lib.anjson_mut_set_root(d, 0) == -1, "set_root null rejected")
# put_* replaces appending at end
check(lib.anjson_mut_put_i64(d, root, sbuf(b"a"), 1, 42) == 0, "put_i64")
check(lib.anjson_mut_put_string(d, root, sbuf(b"s"), 1, sbuf("hi\n"), 3) == 0, "put_string")
check(lib.anjson_mut_put_bool(d, root, sbuf(b"b"), 1, True) == 0, "put_bool")
check(lib.anjson_mut_put_null(d, root, sbuf(b"n"), 1) == 0, "put_null")
check(lib.anjson_mut_put_u64(d, root, sbuf(b"u"), 1, 18446744073709551615) == 0, "put_u64")
check(lib.anjson_mut_put_f64(d, root, sbuf(b"f"), 1, 0.1) == 0, "put_f64")
arr = lib.anjson_mut_put_arr(d, root, sbuf(b"arr"), 3)
check(arr > 0, "put_arr")
obj2 = lib.anjson_mut_put_obj(d, root, sbuf(b"o"), 1)
check(obj2 > 0, "put_obj")
for i in range(4):
    check(lib.anjson_mut_arr_add_i64(d, arr, i * 10) == 0, f"arr_add_i64 {i}")
check(lib.anjson_mut_arr_add_string(d, arr, sbuf(b"tag"), 3) == 0, "arr_add_string")
check(lib.anjson_mut_arr_add_bool(d, arr, False) == 0, "arr_add_bool")
check(lib.anjson_mut_arr_add_null(d, arr) == 0, "arr_add_null")
check(lib.anjson_mut_arr_add_f64(d, arr, 2.5) == 0, "arr_add_f64")
inner = lib.anjson_mut_arr_add_arr(d, arr)
check(inner > 0 and lib.anjson_mut_arr_add_i64(d, inner, 7) == 0, "arr_add_arr")
innero = lib.anjson_mut_arr_add_obj(d, arr)
check(innero > 0 and lib.anjson_mut_obj_add_i64(d, innero, sbuf(b"k"), 1, 3) == 0, "arr_add_obj")
check(lib.anjson_mut_put_string(d, obj2, sbuf(b"x"), 1, sbuf("v"), 1) == 0, "nested put")
want = (b'{"a":42,"s":"hi\\n","b":true,"n":null,"u":18446744073709551615,'
        b'"f":0.1,"arr":[0,10,20,30,"tag",false,null,2.5,[7],{"k":3}],"o":{"x":"v"}}')
rc, got = write(d)
check(rc == 0 and got == want, f"mutable compact: {got!r}")
# pretty / flags
rc, got = write(d, 64)
check(rc == 0 and got.startswith(b'{\n  "a": 42,\n') and got.endswith(b"\n}"), "pretty two spaces")
rc, got = write(d, 128)
check(rc == 0 and got == want + b"\n", "newline at end")
rc, got = write(d, 512)
check(rc == 0 and b'\n\t"a": 42,\n' in got, "tabs indent")
# escape unicode on private doc
du = lib.anjson_mut_new()
ru = lib.anjson_mut_new_obj(du); lib.anjson_mut_set_root(du, ru)
lib.anjson_mut_put_string(du, ru, sbuf(b"u"), 1, sbuf("café/"), len("café/".encode()))
rc, got = write(du, 2)
check(rc == 0 and got == b'{"u":"caf\\u00E9/"}', f"escape unicode {got!r}")
rc, got = write(du, 6)
check(rc == 0 and got == b'{"u":"caf\\u00E9\\/"}', "escape unicode+slash")
rc, got = write(du, 258)
check(rc == 0 and got == b'{"u":"caf\\u00e9/"}', "lowercase hex")
lib.anjson_mut_free(du)

# get / get_ptr / duplicate add / put semantics / remove
a_val = lib.anjson_mut_obj_get(root, sbuf(b"a"), 1)
check(a_val > 0 and lib.anjson_mut_obj_get_ptr(root, sbuf(b"a"), 1) == a_val, "obj_get/get_ptr")
check(lib.anjson_mut_get_i64(a_val, -1) == 42, "get_i64")
check(lib.anjson_mut_obj_get(root, sbuf(b"missing"), 7) == 0, "obj_get missing")
# duplicate keys via add (generic + convenience)
v1 = lib.anjson_mut_new_i64(d, 1)
v2 = lib.anjson_mut_new_i64(d, 2)
check(lib.anjson_mut_obj_add(root, sbuf(b"dup"), 3, v1) == 0, "obj_add 1")
check(lib.anjson_mut_obj_add_i64(d, root, sbuf(b"dup"), 3, 2) == 0, "obj_add_i64 2")
rc, got = write(d)
check(rc == 0 and got.endswith(b',"dup":1,"dup":2}'), "duplicate keys preserved")
removed = lib.anjson_mut_obj_remove(root, sbuf(b"dup"), 3)
check(removed == v1, "remove returns first duplicate")
rc, got = write(d)
check(rc == 0 and b'"dup"' not in got, "remove removes all duplicates")
# put replaces and moves key to end
check(lib.anjson_mut_put_i64(d, root, sbuf(b"a"), 1, 43) == 0, "put replaces")
rc, got = write(d)
check(rc == 0 and got.startswith(b'{"s":"hi\\n"') and got.endswith(b',"a":43}'), "put moves to end")
# put val 0 removes (generic obj_put)
check(lib.anjson_mut_obj_put(root, sbuf(b"a"), 1, 0) == 0, "obj_put null removes")
rc, got = write(d)
check(rc == 0 and b'"a"' not in got, "obj_put null removed")
# array ops
check(lib.anjson_mut_get_i64(lib.anjson_mut_arr_get(arr, 1), -1) == 10, "arr_get")
check(lib.anjson_mut_arr_get(arr, -1) == 0 and lib.anjson_mut_arr_get(arr, 99) == 0, "arr_get oob")
xv = lib.anjson_mut_new_strn(d, sbuf(b"X"), 1)
before_arr_len = lib.anjson_mut_get_len(arr)
check(lib.anjson_mut_arr_insert(arr, 1, xv) == 0, "arr_insert")
check(lib.anjson_mut_get_type(lib.anjson_mut_arr_get(arr, 1)) == 5, "insert at 1")
check(lib.anjson_mut_get_i64(lib.anjson_mut_arr_get(arr, 2), -1) == 10, "insert shifted")
check(lib.anjson_mut_get_len(arr) == before_arr_len + 1, "len after insert")
check(lib.anjson_mut_arr_insert(arr, 99, xv) == -1, "insert oob rejected")
check(lib.anjson_mut_get_len(arr) == before_arr_len + 1, "insert oob unchanged")
old = lib.anjson_mut_arr_set(arr, 0, lib.anjson_mut_new_i64(d, 99))
check(old > 0 and lib.anjson_mut_get_i64(old, -1) == 0, "arr_set returns old")
check(lib.anjson_mut_arr_set(arr, 99, old) == 0, "arr_set oob 0")
rem = lib.anjson_mut_arr_remove(arr, 1)
check(rem == xv and lib.anjson_mut_get_i64(lib.anjson_mut_arr_get(arr, 1), -1) == 10, "arr_remove")
check(lib.anjson_mut_arr_remove(arr, 0) > 0 and lib.anjson_mut_get_len(arr) == before_arr_len - 1, "arr_remove first")
# nested containers mutation
lib.anjson_mut_arr_append(arr, lib.anjson_mut_new_null(d))
lib.anjson_mut_arr_set(arr, 0, lib.anjson_mut_new_i64(d, 123))
# cross-document value rejected and does not corrupt
d_other = lib.anjson_mut_new()
other_val = lib.anjson_mut_new_i64(d_other, 1)
before_len = lib.anjson_mut_get_len(root)
check(lib.anjson_mut_obj_add(root, sbuf(b"x"), 1, other_val) == -1, "cross-doc obj_add rejected")
check(lib.anjson_mut_put_i64(d, root, sbuf(b"x"), 1, 1) == 0, "original doc still works")
check(lib.anjson_mut_obj_get(root, sbuf(b"x"), 1) > 0, "put after rejection")
lib.anjson_mut_free(d_other)

# nonfinite and invalid unicode / buffer semantics on mutation error paths
dn = lib.anjson_mut_new()
rn = lib.anjson_mut_new_obj(dn); lib.anjson_mut_set_root(dn, rn)
lib.anjson_mut_put_f64(dn, rn, sbuf(b"nan"), 3, float("nan"))
check(write(dn)[0] == -7, "nonfinite default")
rc, got = write(dn, 8)
check(rc == 0 and got == b'{"nan":NaN}', "allow inf/nan NaN")
rc, got = write(dn, 16)
check(rc == 0 and got == b'{"nan":null}', "inf/nan as null")
lib.anjson_mut_put_f64(dn, rn, sbuf(b"inf"), 3, float("inf"))
rc, got = write(dn, 8)
check(rc == 0 and got == b'{"nan":NaN,"inf":Infinity}', "Infinity literal")
# clean doc for invalid utf8 only
db = lib.anjson_mut_new(); rb = lib.anjson_mut_new_obj(db); lib.anjson_mut_set_root(db, rb)
lib.anjson_mut_put_string(db, rb, sbuf(b"bad"), 3, buf(b"\xff"), 1)
check(write(db)[0] == -8, "invalid utf8 default -8")
rc, got = write(db, 32)
check(rc == 0 and got == b'{"bad":"\xff"}', "allow invalid utf8 copy")
lib.anjson_mut_free(db)
lib.anjson_mut_free(dn)

# buffer semantics and errors for mut_write
dbs = lib.anjson_mut_new()
check(write(dbs)[0] == -6, "unset root state")
check(lib.anjson_mut_write(dbs, 0, None, 8, ctypes.byref(n)) == -1, "null out cap>0")
check(lib.anjson_mut_write(dbs, 0, out, 8, None) == -1, "null out_len")
check(lib.anjson_mut_write(dbs, 1 << 20, out, 8, ctypes.byref(n)) == -1, "bad flags")
lib.anjson_mut_free(dbs)
check(lib.anjson_mut_obj_get(0, sbuf(b"a"), 1) == 0, "invalid obj get")
check(lib.anjson_mut_arr_get(0, 0) == 0, "invalid arr get")
check(lib.anjson_mut_get_type(0) == 0 and lib.anjson_mut_get_len(0) == -1, "invalid getters")

# input buffer copy ownership: mutate caller buffers after insertion
kd = lib.anjson_mut_new(); kr = lib.anjson_mut_new_obj(kd); lib.anjson_mut_set_root(kd, kr)
kb = buf(b"key"); vb = buf(b"value")
lib.anjson_mut_put_string(kd, kr, kb, 3, vb, 5)
ctypes.memset(kb, ord('Z'), 3); ctypes.memset(vb, ord('Z'), 5)
rc, got = write(kd)
check(rc == 0 and got == b'{"key":"value"}', "keys/strings copied on insertion")
lib.anjson_mut_free(kd)

# ---- deep copy / mem_copy ----
dc1 = lib.anjson_mut_new(); rc1 = lib.anjson_mut_new_obj(dc1); lib.anjson_mut_set_root(dc1, rc1)
lib.anjson_mut_put_string(dc1, rc1, sbuf(b"s"), 1, buf(b"h\xc3\xa9"), 3)
sub = lib.anjson_mut_obj_add_arr(dc1, rc1, sbuf(b"a"), 1)
lib.anjson_mut_arr_add_i64(dc1, sub, 1); lib.anjson_mut_arr_add_i64(dc1, sub, 2)
lib.anjson_mut_put_f64(dc1, rc1, sbuf(b"f"), 1, -0.0)
copy1 = lib.anjson_mut_deep_copy(dc1, rc1)
check(copy1 > 0, "deep_copy same doc")
# mutate original after copy; copy must be independent
lib.anjson_mut_put_i64(dc1, rc1, sbuf(b"extra"), 5, 9)
lib.anjson_mut_arr_set(sub, 0, lib.anjson_mut_new_i64(dc1, 77))
check(lib.anjson_mut_set_root(dc1, copy1) == 0, "root to copy")
rc, got = write(dc1)
check(rc == 0 and got == b'{"s":"h\xc3\xa9","a":[1,2],"f":-0.0}', f"copy independent {got!r}")
# cross-document mem_copy of the mutated original
dc3 = lib.anjson_mut_new()
copy3 = lib.anjson_mut_mem_copy(dc3, rc1)
check(copy3 > 0, "mem_copy cross doc")
lib.anjson_mut_set_root(dc3, copy3)
rc, got = write(dc3)
check(rc == 0 and got == b'{"s":"h\xc3\xa9","a":[77,2],"f":-0.0,"extra":9}', f"cross copy {got!r}")
lib.anjson_mut_free(dc1); lib.anjson_mut_free(dc3)
# deep copy deep nesting
depth = 2000
deep = b"[" * depth + b'{"k":1}' + b"]" * depth
dd, keep, off = parse(deep)
check(dd > 0 and off == 0, "parse deep")
dd2 = lib.anjson_mut_new()
dc = lib.anjson_mut_deep_copy(dd2, lib.anjson_mut_get_root(dd))
check(dc > 0 and lib.anjson_mut_set_root(dd2, dc) == 0, "deep copy deep")
rc, got = write(dd2)
check(rc == 0 and got == deep, "deep copy output")
lib.anjson_mut_free(dd2); lib.anjson_mut_free(dd)
# deep 10k parse_mut + write
depth = 10000
deep = b"[" * depth + b"1" + b"]" * depth
dd, keep, off = parse(deep)
check(dd > 0 and off == 0, "parse 10k mutable")
rc, got = write(dd)
check(rc == 0 and got == deep, "write 10k mutable")
lib.anjson_mut_free(dd)

# ---- parse_mut semantics, duplicate keys, order, invalid input ----
for src, want in [
    (b'{"a":42,"b":"hi\\n","c":[true,null,1.5]}',
     b'{"a":42,"b":"hi\\n","c":[true,null,1.5]}'),
    (b'{"a":1,"a":2}', b'{"a":1,"a":2}'),
    (b'[1e3,-0.0,0.1,1e21,5e-324]', b'[1000.0,-0.0,0.1,1e21,5e-324]'),
    (b'{"x":"caf\\u00e9/"}', b'{"x":"caf\xc3\xa9/"}'),
    (b'{"":1}', b'{"":1}'),
]:
    md, keep, off = parse(src)
    check(md > 0 and off == 0, f"mut_parse {src!r}")
    rc, got = write(md)
    check(rc == 0 and got == want, f"mut_parse write {src!r} -> {got!r}")
    lib.anjson_mut_free(md)
# modify parsed doc then write
md, keep, off = parse(b'{"a":1,"b":[1,2,3],"c":{"d":4}}')
mr = lib.anjson_mut_get_root(md)
lib.anjson_mut_put_i64(md, mr, sbuf(b"a"), 1, 10)
bar = lib.anjson_mut_obj_get(mr, sbuf(b"b"), 1)
lib.anjson_mut_arr_remove(bar, 1)
lib.anjson_mut_arr_append(bar, lib.anjson_mut_new_strn(md, sbuf(b"x"), 1))
mc = lib.anjson_mut_obj_get(mr, sbuf(b"c"), 1)
lib.anjson_mut_put_bool(md, mc, sbuf(b"d"), 1, True)
lib.anjson_mut_obj_remove(mr, sbuf(b"missing"), 7)
rc, got = write(md)
check(rc == 0 and got == b'{"b":[1,3,"x"],"c":{"d":true},"a":10}', f"parsed modify {got!r}")
lib.anjson_mut_free(md)
# invalid parse leaves error offset
for bad, want_off in [(b'[1,]', 4), (b'{"a":}', 6), (b'', 1)]:
    md, keep, off = parse(bad)
    check(md == 0 and off == want_off, f"mut_parse invalid {bad!r} off={off}")
a = buf(b'{}')
off = size(0xDEAD)
check(lib.anjson_mut_parse(None, 2, ctypes.byref(off)) == 0 and off.value == 0, "mut_parse null data")
check(lib.anjson_mut_parse(a, 2, None) > 0, "mut_parse null err ptr")

print(f"mutable_smoke: {checks} checks ok")
