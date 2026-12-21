#!/usr/bin/env python3
"""Smoke tests for anjson read modes: INSITU, pool arena and read flags.

Covers the ctypes/lifecycle contract of the extended C ABI:
  - anjson_parse_insitu mutates the caller buffer in place like yyjson INSITU
    (closing quotes of unescaped strings become NUL, escaped strings are
    compacted and NUL-terminated), strings borrow the buffer, anjson_free does
    not touch the buffer, and writes stay inside [data, data + len).
  - anjson_parse_ex / anjson_pool_parse flags: STOP_WHEN_DONE, trailing
    commas, comments, inf/nan, NUMBER_AS_RAW, ALLOW_INVALID_UNICODE,
    BIGNUM_AS_RAW, ALLOW_BOM, invalid flag bits, error struct semantics.
  - pool arena: init validation, O(1) free respecting used bytes, reset,
    parse failure recovery, INSITU pool, 1000 reuse cycles, deep nesting.
  - optional differential check against yyjson 0.13.0 when its sources are
    present (acceptance + canonical root value for each case/flag combination;
    error offsets are recorded and classified).
"""
import argparse
import ctypes
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
LIB = BUILD / "libanjson.so"

c_i64 = ctypes.c_int64
c_u64 = ctypes.c_uint64
c_u32 = ctypes.c_uint32
c_f64 = ctypes.c_double
c_bool = ctypes.c_bool
c_size = ctypes.c_size_t
c_voidp = ctypes.c_void_p
c_size_p = ctypes.POINTER(c_size)

OK = 0
ERR_INVALID = -1
ERR_NOMEM = -2
ERR_MISSING = -3
ERR_PARSE = -4
ERR_SMALL = -5
T_NULL, T_BOOL, T_INT, T_REAL, T_STR, T_ARR, T_OBJ, T_RAW = 1, 2, 3, 4, 5, 6, 7, 8

READ_INSITU = 1 << 0
READ_STOP = 1 << 1
READ_TRAILING = 1 << 2
READ_COMMENTS = 1 << 3
READ_INF_NAN = 1 << 4
READ_NUMBER_RAW = 1 << 5
READ_INVALID_UNICODE = 1 << 6
READ_BIGNUM_RAW = 1 << 7
READ_BOM = 1 << 8
READ_EXT_NUMBER = 1 << 9
READ_EXT_ESCAPE = 1 << 10
READ_EXT_WHITESPACE = 1 << 11
READ_SINGLE_QUOTED = 1 << 12
READ_UNQUOTED_KEY = 1 << 13
READ_UNESCAPED_CTRL = 1 << 14
READ_JSON5 = (READ_TRAILING | READ_COMMENTS | READ_INF_NAN | READ_EXT_NUMBER |
              READ_EXT_ESCAPE | READ_EXT_WHITESPACE | READ_SINGLE_QUOTED |
              READ_UNQUOTED_KEY | READ_UNESCAPED_CTRL)


class ParseError(ctypes.Structure):
    _fields_ = [("code", c_i64), ("offset", c_size)]


checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        raise AssertionError(what)


def load_lib():
    if not LIB.is_file():
        raise SystemExit(f"missing {LIB}; run make lib first")
    lib = ctypes.CDLL(str(LIB))
    lib.anjson_parse.argtypes = [c_voidp, c_size, c_size_p]
    lib.anjson_parse.restype = c_i64
    lib.anjson_parse_ex.argtypes = [c_voidp, c_size, c_u32, c_i64, ctypes.POINTER(ParseError)]
    lib.anjson_parse_ex.restype = c_i64
    lib.anjson_parse_insitu.argtypes = [c_voidp, c_size, c_u32, ctypes.POINTER(ParseError)]
    lib.anjson_parse_insitu.restype = c_i64
    lib.anjson_pool_init.argtypes = [c_voidp, c_size]
    lib.anjson_pool_init.restype = c_i64
    lib.anjson_pool_free.argtypes = [c_i64]
    lib.anjson_pool_free.restype = None
    lib.anjson_pool_reset.argtypes = [c_i64]
    lib.anjson_pool_reset.restype = c_i64
    lib.anjson_pool_used.argtypes = [c_i64]
    lib.anjson_pool_used.restype = c_size
    lib.anjson_pool_parse.argtypes = [c_i64, c_voidp, c_size, c_u32, ctypes.POINTER(ParseError)]
    lib.anjson_pool_parse.restype = c_i64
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
    lib.anjson_path_raw.argtypes = [c_i64, c_voidp, c_size, c_voidp, c_size, c_size_p]
    lib.anjson_path_raw.restype = c_i64
    return lib


def mkbuf(data: bytes, pad_before=0, pad_after=0, fill=0x5A):
    total = pad_before + len(data) + pad_after
    buf = (ctypes.c_ubyte * max(1, total))()
    ctypes.memset(buf, fill, max(1, total))
    if data:
        ctypes.memmove(ctypes.addressof(buf) + pad_before, data, len(data))
    return buf


def path_ptr(p):
    if p == b"":
        return None, 0
    a = (ctypes.c_ubyte * len(p)).from_buffer_copy(p)
    return a, len(p)


def p_str(lib, doc, path, cap=4096):
    a, n = path_ptr(path)
    buf = (ctypes.c_ubyte * max(1, cap))()
    out_len = c_size(0xDEAD)
    rc = lib.anjson_path_string(doc, a, n, buf, cap, ctypes.byref(out_len))
    return rc, out_len.value, bytes(buf[:out_len.value]) if rc == 0 else None


def p_raw(lib, doc, path, cap=256):
    a, n = path_ptr(path)
    buf = (ctypes.c_ubyte * max(1, cap))()
    out_len = c_size(0xDEAD)
    rc = lib.anjson_path_raw(doc, a, n, buf, cap, ctypes.byref(out_len))
    return rc, out_len.value, bytes(buf[:out_len.value]) if rc == 0 else None


def parse_ex(lib, data, flags=0, pool=0):
    buf = mkbuf(data, pad_after=33)
    err = ParseError(0xDEAD, 0xDEAD)
    doc = lib.anjson_parse_ex(buf, len(data), flags, pool, ctypes.byref(err))
    return doc, err, buf


def parse_insitu(lib, data, flags=0, pad_before=0, pad_after=33):
    buf = mkbuf(data, pad_before=pad_before, pad_after=pad_after)
    ptr = ctypes.addressof(buf) + pad_before
    err = ParseError(0xDEAD, 0xDEAD)
    doc = lib.anjson_parse_insitu(ctypes.c_void_p(ptr), len(data), flags, ctypes.byref(err))
    return doc, err, buf, ptr


def test_insitu(lib):
    src = b'{"a":12,"s":"hi\\n\\u0041","f":1.5,"arr":[1,2]}'
    doc, err, buf, ptr = parse_insitu(lib, src, 0, pad_before=7, pad_after=41)
    check(doc > 0 and err.code == OK and err.offset == 0, "insitu parse ok")
    check(bytes(buf[:7]) == b"\x5a" * 7, "insitu guard before untouched")
    check(bytes(buf[7 + len(src):]) == b"\x5a" * 41, "insitu guard after untouched")
    mutated = bytes(buf[7:7 + len(src)])
    # yyjson-compatible INSITU mutation: simple string closing quotes become
    # NUL, escaped strings are compacted in place and NUL-terminated.
    check(b'"a\x00' in mutated, "insitu key closing quote NUL-terminated")
    check(b'"hi\nA\x00' in mutated, "insitu escaped string decoded in place")
    check(lib.anjson_type(doc) == T_OBJ, "insitu root type")
    check(lib.anjson_path_u64(doc, *path_ptr(b"a"), 99) == 12, "insitu query int")
    check(lib.anjson_path_f64(doc, *path_ptr(b"f"), -1.0) == 1.5, "insitu query real")
    check(lib.anjson_path_u64(doc, *path_ptr(b"arr/1"), 99) == 2, "insitu query array")
    rc, n, s = p_str(lib, doc, b"s")
    check(rc == OK and n == 4 and s == b"hi\nA", "insitu query escaped string")
    before_free = bytes(buf)
    lib.anjson_free(doc)
    check(bytes(buf) == before_free, "insitu free does not touch caller buffer")

    # Exact-length buffer: writes must not touch the guard byte at data[len].
    buf2 = mkbuf(src, pad_after=1)
    err = ParseError()
    doc = lib.anjson_parse_insitu(ctypes.addressof(buf2), len(src), 0, ctypes.byref(err))
    check(doc > 0 and buf2[len(src)] == 0x5A, "insitu exact length guard intact")
    lib.anjson_free(doc)

    # Unaligned caller pointer.
    doc, err, _, _ = parse_insitu(lib, src, 0, pad_before=1, pad_after=0)
    check(doc > 0 and err.code == OK, "insitu unaligned pointer parse")
    if doc:
        lib.anjson_free(doc)

    # Embedded NUL requires ALLOW_INVALID_UNICODE and keeps explicit length.
    doc, err, nbuf, _ = parse_insitu(lib, b'"a\x00b"', READ_INVALID_UNICODE)
    check(doc > 0, "insitu embedded NUL with ALLOW_INVALID_UNICODE")
    if doc:
        rc, n, s = p_str(lib, doc, b"")
        check(rc == OK and n == 3 and s == b"a\x00b", "insitu embedded NUL length")
        lib.anjson_free(doc)
    del nbuf

    # 100 repeat cycles over the same mutable source copy.
    for _ in range(100):
        doc, err, rbuf, _ = parse_insitu(lib, src, 0)
        check(doc > 0 and lib.anjson_path_u64(doc, *path_ptr(b"a"), 0) == 12,
              "insitu repeat cycle")
        lib.anjson_free(doc)
        del rbuf


def test_pool(lib):
    src = b'{"a":12,"s":"hi\\n\\u0041","arr":[1,2,{"k":true}]}'
    check(lib.anjson_pool_init(None, 4096) == 0, "pool init NULL invalid")
    tmp = mkbuf(b"x" * 512)
    check(lib.anjson_pool_init(tmp, 256) == 0, "pool init too small invalid")
    check(lib.anjson_pool_init(tmp, 511) == 0, "pool init below minimum invalid")

    pbuf = mkbuf(b"\x11" * 2048)
    pool = lib.anjson_pool_init(pbuf, 2048)
    check(pool > 0, "pool init ok")
    check(lib.anjson_pool_used(pool) == 0, "pool used starts 0")
    err = ParseError()
    sbuf = mkbuf(src, pad_after=1)
    doc = lib.anjson_pool_parse(pool, sbuf, len(src), 0, ctypes.byref(err))
    check(doc > 0 and err.code == OK and err.offset == 0, "pool parse ok")
    used = lib.anjson_pool_used(pool)
    # 368 header/carrier + 16 bytes/node + copied input bytes.
    check(used > 368 + len(src), "pool used includes copied input")
    check(lib.anjson_type(doc) == T_OBJ, "pool root type")
    check(lib.anjson_path_u64(doc, *path_ptr(b"a"), 99) == 12, "pool query int")
    check(lib.anjson_path_u64(doc, *path_ptr(b"arr/1"), 99) == 2, "pool query array")
    check(lib.anjson_path_bool(doc, *path_ptr(b"arr/2/k"), False) is True, "pool query bool")
    rc, n, s = p_str(lib, doc, b"s")
    check(rc == OK and s == b"hi\nA", "pool query escaped string")
    rc, n, raw = p_raw(lib, doc, b"a")
    check(rc == ERR_MISSING and n == 0, "pool path_raw rejects non-raw")
    lib.anjson_free(doc)
    check(lib.anjson_pool_used(pool) == 0, "pool free resets used in O(1)")

    # Reset then reuse.
    check(lib.anjson_pool_reset(pool) == OK, "pool reset ok")
    check(lib.anjson_pool_reset(0) == ERR_INVALID, "pool reset invalid handle")

    # Parse failure leaves used=0 and the pool reusable afterwards.
    bad = mkbuf(b'{"a":')
    doc = lib.anjson_pool_parse(pool, bad, 4, 0, ctypes.byref(err))
    check(doc == 0 and err.code == ERR_PARSE and err.offset > 0, "pool parse error code/offset")
    check(lib.anjson_pool_used(pool) == 0, "pool failed parse used=0")
    sbuf = mkbuf(src, pad_after=1)
    doc = lib.anjson_pool_parse(pool, sbuf, len(src), 0, ctypes.byref(err))
    check(doc > 0, "pool reusable after failure")
    if doc:
        lib.anjson_free(doc)

    # INSITU pool borrows caller buffer and does not count input in used.
    ibuf = mkbuf(src, pad_before=3, pad_after=17)
    doc = lib.anjson_pool_parse(pool, ctypes.c_void_p(ctypes.addressof(ibuf) + 3),
                                len(src), READ_INSITU, ctypes.byref(err))
    check(doc > 0 and err.code == OK, "pool insitu parse ok")
    used_in = lib.anjson_pool_used(pool)
    check(0 < used_in <= 368 + 16 * 32, "pool insitu used excludes borrowed input")
    check(bytes(ibuf[:3]) == b"\x5a" * 3, "pool insitu guard before intact")
    check(lib.anjson_path_u64(doc, *path_ptr(b"arr/1"), 99) == 2, "pool insitu query")
    lib.anjson_free(doc)
    check(bytes(ibuf[len(src) + 3:]) == b"\x5a" * 17, "pool insitu guard after intact")

    # Too-small pool returns NO_MEMORY without touching the outer buffer.
    small = mkbuf(b"\x33" * 512)
    spool = lib.anjson_pool_init(small, 512)
    check(spool > 0, "small pool init ok")
    bigj = mkbuf(b'{"x":"' + b"a" * 200 + b'"}')
    doc = lib.anjson_pool_parse(spool, bigj, 210, 0, ctypes.byref(err))
    check(doc == 0 and err.code == ERR_NOMEM, "pool too small returns NO_MEMORY")
    check(lib.anjson_pool_used(spool) == 0, "pool too small used=0")
    lib.anjson_pool_free(spool)
    check(lib.anjson_pool_used(spool) == 0, "freed pool handle rejected")
    check(lib.anjson_pool_parse(spool, sbuf, len(src), 0, ctypes.byref(err)) == 0 and
          err.code == ERR_INVALID, "parse with freed pool handle invalid")

    # 1000 reuse cycles on one pool, allocating nothing per cycle.
    pbuf2 = mkbuf(b"\x22" * 4096)
    p2 = lib.anjson_pool_init(pbuf2, 4096)
    ok = 0
    for _ in range(1000):
        sbuf = mkbuf(src, pad_after=1)
        doc = lib.anjson_pool_parse(p2, sbuf, len(src), 0, ctypes.byref(err))
        if doc > 0 and lib.anjson_path_u64(doc, *path_ptr(b"a"), 0) == 12:
            ok += 1
        if doc > 0:
            lib.anjson_free(doc)
        if lib.anjson_pool_used(p2) != 0:
            raise AssertionError("pool used not reset after free")
    check(ok == 1000, "pool 1000 reuse cycles")
    lib.anjson_pool_free(p2)

    # Parse_ex with explicit pool handle matches pool_parse.
    pbuf3 = mkbuf(b"\x33" * 4096)
    p3 = lib.anjson_pool_init(pbuf3, 4096)
    sbuf = mkbuf(src, pad_after=1)
    doc = lib.anjson_parse_ex(sbuf, len(src), 0, p3, ctypes.byref(err))
    check(doc > 0 and lib.anjson_path_u64(doc, *path_ptr(b"a"), 0) == 12,
          "parse_ex with pool handle")
    if doc:
        lib.anjson_free(doc)
    lib.anjson_pool_free(p3)


def test_flags(lib):
    def ok_val(data, flags):
        doc, err, _ = parse_ex(lib, data, flags)
        if doc <= 0:
            return None, err
        val = lib.anjson_type(doc)
        if val == T_RAW:
            rc, n, raw = p_raw(lib, doc, b"")
            lib.anjson_free(doc)
            return ("raw", raw), err
        if val == T_STR:
            rc, n, s = p_str(lib, doc, b"")
            lib.anjson_free(doc)
            return ("str", s), err
        lib.anjson_free(doc)
        return ("type", val), err

    # STOP_WHEN_DONE
    d, e, _ = parse_ex(lib, b'{"a":1} trailing', 0)
    check(d == 0 and e.code == ERR_PARSE and e.offset == 9, "trailing rejected without flag")
    d, e, _ = parse_ex(lib, b'{"a":1} trailing', READ_STOP)
    check(d > 0 and e.code == OK and lib.anjson_path_u64(d, *path_ptr(b"a"), 0) == 1,
          "STOP_WHEN_DONE accepts trailing content")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b'[1] x [2]', READ_STOP)
    check(d > 0 and lib.anjson_path_len(d, *path_ptr(b"")) == 1, "STOP_WHEN_DONE array")
    if d:
        lib.anjson_free(d)

    # trailing commas
    for src in (b"[1,2,]", b'{"a":1,"b":2,}'):
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0 and e.code == ERR_PARSE, "trailing comma rejected by default")
        d, e, _ = parse_ex(lib, src, READ_TRAILING)
        check(d > 0 and e.code == OK, "ALLOW_TRAILING_COMMAS accepts")
        if d:
            lib.anjson_free(d)
    for src in (b"[,]", b"[1,,2]", b'{"a":1,,}'):
        d, e, _ = parse_ex(lib, src, READ_TRAILING)
        check(d == 0 and e.code == ERR_PARSE, "invalid trailing comma form rejected")

    # comments
    comments = [b"// line\n[1,2]", b"/* block */{\"a\":/*x*/1}",
                b'{"a":// x\n1}', b"[1,/*x*/2]//end"]
    for src in comments:
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0 and e.code == ERR_PARSE, "comment rejected by default")
        d, e, _ = parse_ex(lib, src, READ_COMMENTS)
        check(d > 0 and e.code == OK, "ALLOW_COMMENTS accepts")
        if d:
            lib.anjson_free(d)
    for src in (b"/* unterminated", b"[1,//only comment"):
        d, e, _ = parse_ex(lib, src, READ_COMMENTS)
        check(d == 0 and e.code == ERR_PARSE, "invalid comment rejected")

    # inf / nan
    d, e, _ = parse_ex(lib, b"[NaN,Infinity,-Infinity,inf,-nan]", READ_INF_NAN)
    check(d > 0, "ALLOW_INF_AND_NAN accepts case-insensitive literals")
    if d:
        check(math.isnan(lib.anjson_path_f64(d, *path_ptr(b"0"), 0.0)), "NaN value")
        check(math.isinf(lib.anjson_path_f64(d, *path_ptr(b"1"), 0.0)), "+Inf value")
        check(lib.anjson_path_f64(d, *path_ptr(b"2"), 0.0) < 0, "-Inf value")
        check(math.isnan(lib.anjson_path_f64(d, *path_ptr(b"4"), 0.0)), "-nan value")
        lib.anjson_free(d)
    for src in (b"NaN", b"Infinity", b"-inf"):
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0 and e.code == ERR_PARSE, "inf/nan rejected without flag")
    d, e, _ = parse_ex(lib, b"+Infinity", READ_INF_NAN)
    check(d == 0 and e.code == ERR_PARSE, "+Infinity rejected (matches yyjson)")

    # NUMBER_AS_RAW
    raw_src = b'{"i":123,"r":1.5e2,"n":-0.0,"big":123456789012345678901234567890}'
    d, e, _ = parse_ex(lib, raw_src, READ_NUMBER_RAW)
    check(d > 0, "NUMBER_AS_RAW parse")
    if d:
        check(lib.anjson_path_type(d, *path_ptr(b"i")) == T_RAW, "raw type code")
        rc, n, raw = p_raw(lib, d, b"i")
        check(rc == OK and raw == b"123", "raw int bytes")
        rc, n, raw = p_raw(lib, d, b"r")
        check(rc == OK and raw == b"1.5e2", "raw real bytes")
        rc, n, raw = p_raw(lib, d, b"n")
        check(rc == OK and raw == b"-0.0", "raw -0.0 bytes")
        rc, n, raw = p_raw(lib, d, b"big")
        check(rc == OK and raw == b"123456789012345678901234567890", "raw bignum bytes")
        check(lib.anjson_path_f64(d, *path_ptr(b"i"), -9.0) == -9.0,
              "NUMBER_AS_RAW path_f64 fallback")
        check(lib.anjson_path_u64(d, *path_ptr(b"i"), 7) == 7,
              "NUMBER_AS_RAW path_u64 fallback")
        rc, n, s = p_str(lib, d, b"i")
        check(rc == ERR_MISSING and n == 0, "raw is not a string for path_string")
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b"[NaN,Infinity,-1]", READ_NUMBER_RAW | READ_INF_NAN)
    check(d > 0, "NUMBER_AS_RAW|ALLOW_INF_AND_NAN parse")
    if d:
        for p, want in [(b"0", b"NaN"), (b"1", b"Infinity"), (b"2", b"-1")]:
            rc, n, raw = p_raw(lib, d, p)
            check(rc == OK and raw == want, "raw inf/nan literal bytes")
        lib.anjson_free(d)

    # BIGNUM_AS_RAW
    d, e, _ = parse_ex(lib, b'[1,1e400,18446744073709551616,1.5]', READ_BIGNUM_RAW)
    check(d > 0, "BIGNUM_AS_RAW parse")
    if d:
        check(lib.anjson_path_type(d, *path_ptr(b"0")) == T_INT, "normal int stays int")
        check(lib.anjson_path_type(d, *path_ptr(b"3")) == T_REAL, "normal real stays real")
        check(lib.anjson_path_type(d, *path_ptr(b"1")) == T_RAW, "overflow real raw")
        check(lib.anjson_path_type(d, *path_ptr(b"2")) == T_RAW, "overflow int raw")
        rc, n, raw = p_raw(lib, d, b"1")
        check(rc == OK and raw == b"1e400", "bignum real token")
        rc, n, raw = p_raw(lib, d, b"2")
        check(rc == OK and raw == b"18446744073709551616", "bignum int token")
        lib.anjson_free(d)

    # ALLOW_BOM
    d, e, _ = parse_ex(lib, b"\xef\xbb\xbf{\"a\":1}", 0)
    check(d == 0 and e.code == ERR_PARSE, "BOM rejected by default")
    d, e, _ = parse_ex(lib, b"\xef\xbb\xbf{\"a\":1}", READ_BOM)
    check(d > 0 and lib.anjson_path_u64(d, *path_ptr(b"a"), 0) == 1, "ALLOW_BOM accepts")
    if d:
        lib.anjson_free(d)
    for src in (b"\xef\xbb\xbf", b"\xef\xbb\xbf\xef\xbb\xbf{}"):
        d, e, _ = parse_ex(lib, src, READ_BOM)
        check(d == 0 and e.code == ERR_PARSE, "bad BOM input rejected")

    # ALLOW_INVALID_UNICODE (controls, invalid UTF-8, but invalid escapes fail)
    for src in (b'"\x01"', b'"a\nb"', b'"a\x00b"', b'"\xff"', b'"\xc0\x80"'):
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0 and e.code == ERR_PARSE, "invalid unicode rejected by default")
        d, e, _ = parse_ex(lib, src, READ_INVALID_UNICODE)
        check(d > 0 and e.code == OK, "ALLOW_INVALID_UNICODE accepts")
        if d:
            lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b'"\\q"', READ_INVALID_UNICODE)
    check(d == 0 and e.code == ERR_PARSE, "invalid escape still rejected")

    # EXT_NUMBER
    for src, want_type in [(b"+1", T_INT), (b".5", T_REAL), (b"5.", T_REAL),
                           (b"5.e2", T_REAL), (b"+.5", T_REAL),
                           (b"0x1f", T_INT), (b"-0x10", T_INT), (b"0XFF", T_INT)]:
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0, f"ext number rejected by default {src!r}")
        d, e, _ = parse_ex(lib, src, READ_EXT_NUMBER)
        check(d > 0 and e.code == OK and lib.anjson_type(d) == want_type,
              f"ext number accepted {src!r}")
        if d:
            lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b"[+1,-0x10,0x1f,.5,5.]", READ_EXT_NUMBER)
    check(d > 0 and lib.anjson_path_i64(d, *path_ptr(b"0"), 0) == 1 and
          lib.anjson_path_i64(d, *path_ptr(b"1"), 0) == -16 and
          lib.anjson_path_u64(d, *path_ptr(b"2"), 0) == 31 and
          abs(lib.anjson_path_f64(d, *path_ptr(b"3"), 0.0) - 0.5) < 1e-12 and
          abs(lib.anjson_path_f64(d, *path_ptr(b"4"), 0.0) - 5.0) < 1e-12,
          "ext number values")
    if d:
        lib.anjson_free(d)
    for src in (b"0x", b"01", b"1..2", b".", b"+"):
        d, e, _ = parse_ex(lib, src, READ_EXT_NUMBER)
        check(d == 0 and e.code == ERR_PARSE, f"invalid ext number rejected {src!r}")
    d, e, _ = parse_ex(lib, b"0x12345678901234567890", READ_EXT_NUMBER)
    check(d == 0, "hex overflow rejected without bignum raw")
    d, e, _ = parse_ex(lib, b"0x12345678901234567890",
                       READ_EXT_NUMBER | READ_BIGNUM_RAW)
    check(d > 0 and lib.anjson_type(d) == T_RAW, "hex overflow bignum raw")
    if d:
        lib.anjson_free(d)

    # EXT_ESCAPE
    d, e, _ = parse_ex(lib, b'"\\x41\\a\\v\\?\\e\\0"', READ_EXT_ESCAPE)
    check(d > 0 and p_str(lib, d, b"")[2] == b"A\x07\x0b?\x1b\x00",
          "ext escape values")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b'"\\xff"', READ_EXT_ESCAPE)
    check(d > 0 and p_str(lib, d, b"")[2] == b"\xc3\xbf", "hex escape 2-byte utf8")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b'"a\\\nb"', READ_EXT_ESCAPE)
    check(d > 0 and p_str(lib, d, b"")[2] == b"ab", "line continuation escape")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b'"\\q"', READ_EXT_ESCAPE)
    check(d > 0 and p_str(lib, d, b"")[2] == b"q", "unknown ext escape drops backslash")
    if d:
        lib.anjson_free(d)
    for src in (b'"\\1"', b'"\\01"', b'"\\x4"'):
        d, e, _ = parse_ex(lib, src, READ_EXT_ESCAPE)
        check(d == 0 and e.code == ERR_PARSE, f"invalid ext escape rejected {src!r}")

    # EXT_WHITESPACE
    for src in (b"\x0b[1]", b"\x0c[1]", b"\xc2\xa0[1]",
                b"\xe2\x80\xa8[1]", b"\xef\xbb\xbf[1]",
                b"//c\n/*x*/[1]"):
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0, f"ext whitespace rejected by default {src!r}")
        fl = READ_EXT_WHITESPACE | (READ_COMMENTS if b"/" in src else 0)
        d, e, _ = parse_ex(lib, src, fl)
        check(d > 0 and e.code == OK and lib.anjson_path_len(d, *path_ptr(b"")) == 1,
              f"ext whitespace accepted {src!r}")
        if d:
            lib.anjson_free(d)

    # SINGLE_QUOTED_STR
    d, e, _ = parse_ex(lib, b"'abc'", READ_SINGLE_QUOTED)
    check(d > 0 and p_str(lib, d, b"")[2] == b"abc", "single quoted root")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b"'a\\'b\"c'", READ_SINGLE_QUOTED)
    check(d > 0 and p_str(lib, d, b"")[2] == b"a'b\"c", "single quoted escapes")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b"'abc'", 0)
    check(d == 0 and e.code == ERR_PARSE, "single quote rejected by default")

    # UNQUOTED_KEY
    d, e, _ = parse_ex(lib, b"{a:1,$b2:2,_c:3}", READ_UNQUOTED_KEY)
    check(d > 0 and lib.anjson_path_u64(d, *path_ptr(b"a"), 0) == 1 and
          lib.anjson_path_u64(d, *path_ptr(b"$b2"), 0) == 2 and
          lib.anjson_path_u64(d, *path_ptr(b"_c"), 0) == 3,
          "unquoted key values")
    if d:
        lib.anjson_free(d)
    d, e, _ = parse_ex(lib, b"{\\u0061:1}", READ_UNQUOTED_KEY)
    check(d > 0 and lib.anjson_path_u64(d, *path_ptr(b"a"), 0) == 1,
          "unquoted escaped key")
    if d:
        lib.anjson_free(d)
    for src in (b"{a:1}", b"{1a:1}", b"{a-b:1}", b"{a b:1}"):
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0, f"unquoted key rejected by default {src!r}")

    # UNESCAPED_CTRL
    for src in (b'"\x01"', b'"\x1f"'):
        d, e, _ = parse_ex(lib, src, 0)
        check(d == 0, "control rejected by default")
        d, e, _ = parse_ex(lib, src, READ_UNESCAPED_CTRL)
        check(d > 0, "UNESCAPED_CTRL accepts non-EOL control")
        if d:
            lib.anjson_free(d)
    for src in (b'"a\nb"', b'"a\rb"'):
        d, e, _ = parse_ex(lib, src, READ_UNESCAPED_CTRL)
        check(d == 0 and e.code == ERR_PARSE, "UNESCAPED_CTRL rejects EOL")

    # combined JSON5-style flags
    j5 = b"{// c\n a: 'x\\x41', b: +0x10, c: [1,2,], d: '\x01',}"
    d, e, _ = parse_ex(lib, j5, READ_JSON5)
    check(d > 0 and e.code == OK, "JSON5 composite parse")
    if d:
        check(p_str(lib, d, b"a")[2] == b"xA", "JSON5 composite string")
        check(lib.anjson_path_u64(d, *path_ptr(b"b"), 0) == 16,
              "JSON5 composite number")
        lib.anjson_free(d)

    # invalid flag bits and error pointer NULL
    d, e, _ = parse_ex(lib, b"{}", 1 << 15)
    check(d == 0 and e.code == ERR_INVALID and e.offset == 0,
          "unsupported flag bit invalid argument")
    d, e, _ = parse_ex(lib, b"{}", (1 << 16) | 1)
    check(d == 0 and e.code == ERR_INVALID, "high unsupported flag bit invalid")
    buf = mkbuf(b'{"a":1}')
    d = lib.anjson_parse_ex(buf, len(b'{"a":1}'), 0, 0, None)
    check(d > 0, "parse_ex NULL error pointer")
    if d:
        lib.anjson_free(d)
    d = lib.anjson_parse_insitu(ctypes.addressof(mkbuf(b'"x"', pad_after=8)), 3, 0, None)
    check(d > 0, "parse_insitu NULL error pointer")
    if d:
        lib.anjson_free(d)

    # all supported flags combined on a rich input
    rich = (b'\xef\xbb\xbf'  # BOM
            b'{\n// comment\n"a": [1, 2,],'
            b' "b": /*x*/ NaN, "c": "ok", "big": 1e400,}')
    d, e, _ = parse_ex(lib, rich, READ_BOM | READ_COMMENTS | READ_TRAILING |
                       READ_INF_NAN | READ_BIGNUM_RAW)
    check(d > 0 and e.code == OK, "combined flags parse")
    if d:
        check(lib.anjson_path_len(d, *path_ptr(b"a")) == 2, "combined query a")
        check(math.isnan(lib.anjson_path_f64(d, *path_ptr(b"b"), 0.0)), "combined NaN")
        check(lib.anjson_path_type(d, *path_ptr(b"big")) == T_RAW, "combined bignum raw")
        rc, n, s = p_str(lib, d, b"c")
        check(rc == OK and s == b"ok", "combined string")
        lib.anjson_free(d)

    # STOP_WHEN_DONE + raw literal at buffer end
    v, e = ok_val(b"NaN trailing", READ_STOP | READ_INF_NAN | READ_NUMBER_RAW)
    check(v == ("raw", b"NaN"), "STOP + NUMBER_AS_RAW stops after NaN")


def test_deep(lib):
    for depth in (10000, 100000):
        text = b"[" * depth + b"1" + b"]" * depth

        d, e, _ = parse_ex(lib, text, 0)
        check(d > 0 and lib.anjson_type(d) == T_ARR and
              lib.anjson_path_len(d, *path_ptr(b"")) == 1, f"deep {depth} default")
        if d:
            lib.anjson_free(d)

        doc, err, buf, _ = parse_insitu(lib, text, 0)
        check(doc > 0 and lib.anjson_type(doc) == T_ARR and
              lib.anjson_path_len(doc, *path_ptr(b"")) == 1, f"deep {depth} insitu")
        if doc:
            lib.anjson_free(doc)

        psz = len(text) + depth * 16 + 4096 + len(text)
        pb = mkbuf(b"\0" * psz)
        pool = lib.anjson_pool_init(pb, psz)
        check(pool > 0, f"deep {depth} pool init")
        sb = mkbuf(text, pad_after=1)
        doc = lib.anjson_pool_parse(pool, sb, len(text), 0, ctypes.byref(err))
        check(doc > 0 and lib.anjson_path_len(doc, *path_ptr(b"")) == 1,
              f"deep {depth} pool")
        if doc:
            lib.anjson_free(doc)
        lib.anjson_pool_free(pool)


YYWRAP_C = r"""
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include "yyjson.h"
int yyw_read(const uint8_t *data, size_t len, uint32_t flags, char *mut,
             uint32_t *out_type, uint32_t *out_sub, uint64_t *out_uint,
             int64_t *out_sint, double *out_real, const char **out_ptr,
             size_t *out_len, uint32_t *err_code, size_t *err_pos) {
    yyjson_read_err err; err.code=0; err.msg=""; err.pos=0;
    char *buf = (char*)data;
    if (flags & YYJSON_READ_INSITU) {
        memcpy(mut, data, len);
        memset(mut+len, 0, YYJSON_PADDING_SIZE);
        buf = mut;
    }
    yyjson_doc *doc = yyjson_read_opts(buf, len, (yyjson_read_flag)flags, NULL, &err);
    if (!doc) { *err_code=err.code; *err_pos=err.pos; return 0; }
    yyjson_val *v = yyjson_doc_get_root(doc);
    *out_type = yyjson_get_type(v);
    *out_sub = yyjson_get_subtype(v);
    *out_uint = yyjson_get_uint(v);
    *out_sint = yyjson_get_sint(v);
    *out_real = yyjson_get_real(v);
    *out_ptr = yyjson_is_raw(v) ? yyjson_get_raw(v) :
               (yyjson_is_str(v) ? yyjson_get_str(v) : NULL);
    *out_len = yyjson_get_len(v);
    static char sbuf[65536];
    if (*out_ptr) {
        size_t n = *out_len;
        if (n > sizeof(sbuf) - 1) n = sizeof(sbuf) - 1;
        memcpy(sbuf, *out_ptr, n);
        sbuf[n] = 0;
        *out_ptr = sbuf;
        *out_len = n;
    }
    yyjson_doc_free(doc);
    *err_code = 0; *err_pos = 0;
    return 1;
}
"""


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


def canonical_yy(yy, s, fl, tmp):
    b = mkbuf(s, pad_after=33)
    m = (ctypes.c_ubyte * (len(s) + 33))()
    t = c_u32(); st = c_u32(); u = c_u64(); si = c_i64(); r = c_f64()
    p = c_voidp(); n = c_size(); ec = c_u32(); ep = c_size()
    ok = yy.yyw_read(ctypes.addressof(b), len(s), fl, ctypes.addressof(m),
                     ctypes.byref(t), ctypes.byref(st), ctypes.byref(u),
                     ctypes.byref(si), ctypes.byref(r), ctypes.byref(p),
                     ctypes.byref(n), ctypes.byref(ec), ctypes.byref(ep))
    if not ok:
        return None, (ec.value, ep.value)
    typ, sub = t.value, st.value
    if typ == 1:
        return ("raw", ctypes.string_at(p, n.value)), None
    if typ == 2:
        return ("null", None), None
    if typ == 3:
        return ("bool", sub == 8), None
    if typ == 4:
        if sub == 0:
            return ("uint", u.value), None
        if sub == 8:
            return ("sint", si.value), None
        return ("real", r.value), None
    if typ == 5:
        return ("str", ctypes.string_at(p, n.value)), None
    if typ == 6:
        return ("array", None), None
    if typ == 7:
        return ("object", None), None
    return ("type", typ, sub), None


def canonical_an(lib, s, fl):
    buf = mkbuf(s, pad_after=33)
    err = ParseError()
    if fl & READ_INSITU:
        d = lib.anjson_parse_insitu(ctypes.addressof(buf), len(s), fl, ctypes.byref(err))
    else:
        d = lib.anjson_parse_ex(buf, len(s), fl, 0, ctypes.byref(err))
    if not d:
        return None, (err.code, err.offset)
    t = lib.anjson_type(d)
    if t == T_RAW:
        _, _, raw = p_raw(lib, d, b"")
        v = ("raw", raw)
    elif t == T_STR:
        _, _, st = p_str(lib, d, b"")
        v = ("str", st)
    elif t == T_NULL:
        v = ("null", None)
    elif t == T_BOOL:
        v = ("bool", lib.anjson_path_bool(d, *path_ptr(b""), False))
    elif t == T_INT:
        si = lib.anjson_path_i64(d, *path_ptr(b""), 0)
        u = lib.anjson_path_u64(d, *path_ptr(b""), 0)
        v = ("sint", si) if si < 0 else ("uint", u)
    elif t == T_REAL:
        v = ("real", lib.anjson_path_f64(d, *path_ptr(b""), 0.0))
    elif t == T_ARR:
        v = ("array", None)
    elif t == T_OBJ:
        v = ("object", None)
    else:
        v = ("type", t)
    lib.anjson_free(d)
    return v, None


def values_equal(a, b):
    if a is None or b is None:
        return a is b
    if a[0] != b[0]:
        if a[0] in ("sint", "uint") and b[0] in ("sint", "uint") and \
                a[1] == 0 and b[1] == 0:
            return True  # -0 signedness is not observable via path_u64/i64
        return False
    if a[0] == "real":
        if math.isnan(a[1]) and math.isnan(b[1]):
            return True
        return repr(a[1]) == repr(b[1])
    return a == b


def test_flags_vs_yyjson(lib, tmp):
    yy_src = find_yyjson_src()
    if yy_src is None:
        print("yyjson flags differential skipped: yyjson source not found")
        return {"skipped": "yyjson source not found"}
    cfile = tmp / "yywrap.c"
    so = tmp / "libyywrap.so"
    cfile.write_text(YYWRAP_C)
    r = subprocess.run(["clang", "-std=c11", "-O2", "-shared", "-fPIC",
                        f"-I{yy_src}", str(cfile), str(yy_src / "yyjson.c"),
                        "-o", str(so)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode != 0:
        print("yyjson flags differential skipped: compile failed")
        print(r.stderr.decode()[:500])
        return {"skipped": "compile failed"}
    yy = ctypes.CDLL(str(so))
    yy.yyw_read.argtypes = [c_voidp, c_size, c_u32, c_voidp,
                            ctypes.POINTER(c_u32), ctypes.POINTER(c_u32),
                            ctypes.POINTER(c_u64), ctypes.POINTER(c_i64),
                            ctypes.POINTER(c_f64), ctypes.POINTER(c_voidp),
                            ctypes.POINTER(c_size), ctypes.POINTER(c_u32),
                            ctypes.POINTER(c_size)]
    yy.yyw_read.restype = ctypes.c_int
    cases = [
        b"null", b"true", b"false", b"0", b"-0", b"1", b"-1", b"1.5",
        b"1e2", b"1e400", b"-1e400", b"1e-400", b"9223372036854775807",
        b"9223372036854775808", b"18446744073709551615",
        b"18446744073709551616", b"-9223372036854775808",
        b"-9223372036854775809", b"123456789012345678901234567890",
        b'"hi"', b'"a\\nb"', b'"\\u0041"', b'"\\ud83d\\ude00"',
        b'"\\ud800"', b'"\xff"', b'"\xc3\xa9"', b'"\xc0\x80"', b'"\x7f"',
        b'"\x01"', b'"a\nb"', b'"a\x00b"', b'"\x1f"',
        b"[]", b"[1]", b"[1,]", b"[,]", b"[1,,2]", b"{}", b'{"a":1}',
        b'{"a":1,}', b"{,}", b'{"a":1,"b":2}', b'{"a":1} x',
        b'{"a":1}//c', b"//c\n{\"a\":1}", b"/*c*/{\"a\":1}",
        b'{"a":/*c*/1}', b"/*unterminated",
        b"\xef\xbb\xbf{\"a\":1}", b"\xef\xbb\xbf{\"a\":1}\xef\xbb\xbf",
        b"\xef\xbb\xbf", b"NaN", b"nan", b"NaNx", b"Infinity", b"inf",
        b"INFINITY", b"-Infinity", b"-inf", b"-NaN", b"+Infinity", b"+inf",
        b"[NaN,Inf,-Infinity,Infinity]", b"0x10", b".5", b"1.", b"+1",
        b"1e", b"01", b"-", b"--1", b"null x", b"truefalse", b'"a"x',
        b"[1]extra", b'{"a":1,"a":2}', b'"\\uD800\\uDC00"', b'"\\uDC00"',
        b'"\\u0000a"', b'"\\/"',
        b"+1", b"+1.5", b"-.5", b".5", b"5.", b"5.e2", b"+.5", b"0x10",
        b"-0x10", b"+0x10", b"0XFF", b"0x", b"0x12345678901234567890",
        b"01", b"1..2", b".", b"+", b'"\\x41"', b'"\\xff"', b'"\\a\\v\\?\\e"',
        b'"\\q"', b'"\\1"', b'"\\0"', b'"\\01"', b'"a\\\nb"',
        b"'abc'", b"'a\\'b\"c'", b"{a:1}", b"{a:1,}", b"{a b:1}", b"{1a:1}",
        b"{\\u0061:1}", b"\x0b[1]", b"\x0c[1]", b"\xc2\xa0[1]",
        b"\xe2\x80\xa8[1]", b"\xef\xbb\xbf[1]",
        b"//c\n[1]", b"/*c*/[1]",
        b"{// c\n a: 'x\\x41', b: +0x10, c: [1,2,], d: '\x01',}",
    ]
    flag_list = [0, 2, 4, 8, 16, 32, 64, 128, 256, 4 | 8, 16 | 32, 16 | 128,
                 32 | 128, 8 | 16, 2 | 4 | 8 | 16 | 32 | 64 | 128 | 256, 1,
                 1 | 8 | 16,
                 1 << 9, 1 << 10, 1 << 11, 1 << 12, 1 << 13, 1 << 14,
                 (1 << 9) | (1 << 10) | (1 << 11) | (1 << 12) | (1 << 13) | (1 << 14),
                 ((1 << 2) | (1 << 3) | (1 << 4) | (1 << 9) | (1 << 10) |
                  (1 << 11) | (1 << 12) | (1 << 13) | (1 << 14)),
                 1 | (1 << 9) | (1 << 10) | (1 << 11) | (1 << 12) |
                 (1 << 13) | (1 << 14),
                 1 | (1 << 2) | (1 << 3) | (1 << 4) | (1 << 9) | (1 << 10) |
                 (1 << 11) | (1 << 12) | (1 << 13) | (1 << 14)]
    value_diffs = []
    accept_diffs = []
    offset_cmp = {"anjson_1based_matches_yyjson_pos_plus_1": 0,
                  "other_offset_difference": 0}
    pairs = 0
    for s in cases:
        for fl in flag_list:
            pairs += 1
            yv, ye = canonical_yy(yy, s, fl, tmp)
            av, ae = canonical_an(lib, s, fl)
            if (yv is None) != (av is None):
                accept_diffs.append({"input": s.decode("latin-1"), "flags": fl,
                                     "yyjson": "accept" if yv else "reject",
                                     "anjson": "accept" if av else "reject"})
            elif yv is not None and not values_equal(yv, av):
                value_diffs.append({"input": s.decode("latin-1"), "flags": fl,
                                    "yyjson": repr(yv), "anjson": repr(av)})
            elif yv is None:
                # anjson offset is 1-based; yyjson pos is its 0-based byte offset.
                if ae[1] == ye[1] + 1:
                    offset_cmp["anjson_1based_matches_yyjson_pos_plus_1"] += 1
                else:
                    offset_cmp["other_offset_difference"] += 1
    check(not accept_diffs, f"flags acceptance diff vs yyjson: {accept_diffs[:3]}")
    check(not value_diffs, f"flags value diff vs yyjson: {value_diffs[:3]}")
    return {"pairs": pairs, "acceptance_diffs": len(accept_diffs),
            "value_diffs": len(value_diffs), "error_offset_comparison": offset_cmp}


def test_testsuite_modes(lib):
    suite = Path(os.environ.get(
        "JSON_TEST_SUITE_DIR",
        Path.home() / "projects" / "anjson-refs" / "JSONTestSuite-master" / "test_parsing"))
    if not suite.is_dir():
        print("JSONTestSuite mode sweep skipped: suite directory not found")
        return {"skipped": "suite directory not found"}
    files = sorted(suite.glob("*.json"))
    if not files:
        print("JSONTestSuite mode sweep skipped: no files")
        return {"skipped": "no files"}
    counts = {"files": 0, "y_accept": 0, "n_reject": 0, "i_accept": 0,
              "i_reject": 0, "mode_mismatches": 0, "offset_differences": 0}
    for f in files:
        data = f.read_bytes()
        counts["files"] += 1

        def one(mode, flags=0):
            b = mkbuf(data, pad_after=1)
            err = ParseError()
            if mode == "default":
                d = lib.anjson_parse_ex(b, len(data), flags, 0, ctypes.byref(err))
            elif mode == "insitu":
                d = lib.anjson_parse_insitu(ctypes.addressof(b), len(data), flags,
                                            ctypes.byref(err))
            else:
                psz = 18 * len(data) + 4096
                pb = mkbuf(b"\0" * psz)
                pool = lib.anjson_pool_init(pb, psz)
                d = lib.anjson_pool_parse(pool, b, len(data), flags, ctypes.byref(err))
                if d > 0:
                    root = (lib.anjson_type(d),
                            lib.anjson_path_len(d, *path_ptr(b"")))
                    lib.anjson_free(d)
                    lib.anjson_pool_free(pool)
                    return True, root, err.code, err.offset
                lib.anjson_pool_free(pool)
                return False, None, err.code, err.offset
            if d == 0:
                return False, None, err.code, err.offset
            root = (lib.anjson_type(d),
                    lib.anjson_path_len(d, *path_ptr(b"")))
            lib.anjson_free(d)
            return True, root, err.code, err.offset

        res = {m: one(m) for m in ("default", "insitu", "pool")}
        ok, _, code, off = res["default"]
        if f.name.startswith("y_"):
            check(ok, f"JSONTestSuite y accepted: {f.name}")
            counts["y_accept"] += 1
        elif f.name.startswith("n_"):
            check(not ok and code == ERR_PARSE, f"JSONTestSuite n rejected: {f.name}")
            counts["n_reject"] += 1
        else:
            if ok:
                counts["i_accept"] += 1
            else:
                counts["i_reject"] += 1
        for m in ("insitu", "pool"):
            o2, root2, code2, off2 = res[m]
            if o2 != ok or root2 != res["default"][1]:
                counts["mode_mismatches"] += 1
                check(False, f"JSONTestSuite {m} accept mismatch on {f.name}")
            if not ok:
                check(code2 == code and 1 <= off2 <= len(data) + 1,
                      f"JSONTestSuite {m} error class on {f.name}: "
                      f"{(code2, off2)} vs {(code, off)}")
                if off2 != off:
                    counts["offset_differences"] += 1
    print(f"JSONTestSuite modes: {counts['files']} files, y={counts['y_accept']}, "
          f"n={counts['n_reject']}, i={counts['i_accept']}/{counts['i_reject']}, "
          f"mode_mismatches={counts['mode_mismatches']}, "
          f"offset_differences={counts['offset_differences']}")
    return counts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json-out", default=str(BUILD / "read_modes_smoke.json"))
    args = ap.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    lib = load_lib()
    result = {}
    test_insitu(lib)
    print(f"insitu: mutation/borrow/lifetime/guards ok ({checks} checks)")
    test_pool(lib)
    print(f"pool: init/parse/query/reset/free/1000-cycles ok ({checks} checks)")
    test_flags(lib)
    print(f"flags: acceptance/values/raw/unicode/error codes ok ({checks} checks)")
    test_deep(lib)
    print(f"deep: 10k/100k default/insitu/pool ok ({checks} checks)")
    result["testsuite_modes"] = test_testsuite_modes(lib)
    with tempfile.TemporaryDirectory(prefix="anjson-readmodes-") as td:
        result["flags_vs_yyjson"] = test_flags_vs_yyjson(lib, Path(td))
    if "pairs" in result["flags_vs_yyjson"]:
        f = result["flags_vs_yyjson"]
        print(f"flags vs yyjson: {f['pairs']} pairs, acceptance_diffs="
              f"{f['acceptance_diffs']}, value_diffs={f['value_diffs']}, "
              f"offset={f['error_offset_comparison']}")
    print(f"json_read_modes_smoke ok ({checks} checks)")
    Path(args.json_out).write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    try:
        main()
    except AssertionError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
