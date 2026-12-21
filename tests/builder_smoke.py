#!/usr/bin/env python3
"""Smoke-test the native anjson JSON builder/writer C ABI through ctypes."""
import ctypes
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LIB = ROOT / "build" / "libanjson.so"
if not LIB.is_file():
    raise SystemExit(f"missing {LIB}; run make lib first")

lib = ctypes.CDLL(str(LIB))

c_i64 = ctypes.c_int64
c_u64 = ctypes.c_uint64
c_size = ctypes.c_size_t
c_f64 = ctypes.c_double
c_bool = ctypes.c_bool
c_voidp = ctypes.c_void_p
c_size_p = ctypes.POINTER(c_size)

lib.anjson_builder_new.argtypes = []
lib.anjson_builder_new.restype = c_i64
lib.anjson_builder_free.argtypes = [c_i64]
lib.anjson_builder_free.restype = None
lib.anjson_builder_reset.argtypes = [c_i64]
lib.anjson_builder_reset.restype = c_i64
lib.anjson_builder_reserve.argtypes = [c_i64, c_size]
lib.anjson_builder_reserve.restype = c_i64
lib.anjson_builder_begin_object.argtypes = [c_i64]
lib.anjson_builder_begin_object.restype = c_i64
lib.anjson_builder_end_object.argtypes = [c_i64]
lib.anjson_builder_end_object.restype = c_i64
lib.anjson_builder_begin_array.argtypes = [c_i64]
lib.anjson_builder_begin_array.restype = c_i64
lib.anjson_builder_end_array.argtypes = [c_i64]
lib.anjson_builder_end_array.restype = c_i64
lib.anjson_builder_key.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_builder_key.restype = c_i64
lib.anjson_builder_add_null.argtypes = [c_i64]
lib.anjson_builder_add_null.restype = c_i64
lib.anjson_builder_add_bool.argtypes = [c_i64, c_bool]
lib.anjson_builder_add_bool.restype = c_i64
lib.anjson_builder_add_i64.argtypes = [c_i64, c_i64]
lib.anjson_builder_add_i64.restype = c_i64
lib.anjson_builder_add_u64.argtypes = [c_i64, c_u64]
lib.anjson_builder_add_u64.restype = c_i64
lib.anjson_builder_add_f64.argtypes = [c_i64, c_f64]
lib.anjson_builder_add_f64.restype = c_i64
lib.anjson_builder_add_string.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_builder_add_string.restype = c_i64
lib.anjson_builder_data.argtypes = [c_i64]
lib.anjson_builder_data.restype = c_voidp
lib.anjson_builder_len.argtypes = [c_i64]
lib.anjson_builder_len.restype = c_u64
lib.anjson_builder_complete.argtypes = [c_i64]
lib.anjson_builder_complete.restype = c_bool
lib.anjson_builder_error.argtypes = [c_i64]
lib.anjson_builder_error.restype = c_i64
lib.anjson_builder_write_into.argtypes = [c_i64, c_voidp, c_size, c_size_p]
lib.anjson_builder_write_into.restype = c_i64
lib.anjson_builder_key_null.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_builder_key_null.restype = c_i64
lib.anjson_builder_key_bool.argtypes = [c_i64, c_voidp, c_size, c_bool]
lib.anjson_builder_key_bool.restype = c_i64
lib.anjson_builder_key_i64.argtypes = [c_i64, c_voidp, c_size, c_i64]
lib.anjson_builder_key_i64.restype = c_i64
lib.anjson_builder_key_u64.argtypes = [c_i64, c_voidp, c_size, c_u64]
lib.anjson_builder_key_u64.restype = c_i64
lib.anjson_builder_key_f64.argtypes = [c_i64, c_voidp, c_size, c_f64]
lib.anjson_builder_key_f64.restype = c_i64
lib.anjson_builder_key_string.argtypes = [c_i64, c_voidp, c_size, c_voidp, c_size]
lib.anjson_builder_key_string.restype = c_i64
lib.anjson_builder_key_begin_object.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_builder_key_begin_object.restype = c_i64
lib.anjson_builder_key_begin_array.argtypes = [c_i64, c_voidp, c_size]
lib.anjson_builder_key_begin_array.restype = c_i64

OK = 0
ERR_INVALID_ARGUMENT = -1
ERR_NO_MEMORY = -2
ERR_BUFFER_TOO_SMALL = -5
ERR_STATE = -6
ERR_NONFINITE = -7

checks = 0


def check(cond, what):
    global checks
    checks += 1
    if not cond:
        raise AssertionError(what)


def buf(data: bytes):
    if data:
        return ctypes.create_string_buffer(data, len(data))
    return None


def key(b, s: bytes):
    return lib.anjson_builder_key(b, buf(s), len(s))


def string(b, s: bytes):
    return lib.anjson_builder_add_string(b, buf(s), len(s))


def add_int(b, v):
    if v < 0:
        return lib.anjson_builder_add_i64(b, v)
    return lib.anjson_builder_add_u64(b, v)


def build(fn, reuse=None):
    b = reuse if reuse is not None else lib.anjson_builder_new()
    check(b > 0, "builder_new")
    if reuse is not None:
        check(lib.anjson_builder_reset(b) == OK, "reset before build")
    rc = fn(b)
    if rc is not None:
        check(rc == OK, f"build step rc={rc}")
    check(lib.anjson_builder_complete(b), "builder complete")
    check(lib.anjson_builder_error(b) == OK, "builder error 0")
    n = lib.anjson_builder_len(b)
    p = lib.anjson_builder_data(b)
    check(p is not None and n > 0, "data/len available")
    out = ctypes.string_at(p, n)
    if reuse is None:
        lib.anjson_builder_free(b)
    return out


def test_basic():
    def fn(b):
        assert lib.anjson_builder_begin_object(b) == OK
        assert key(b, b"a") == OK
        assert lib.anjson_builder_add_i64(b, -9223372036854775808) == OK
        assert key(b, b"b") == OK
        assert lib.anjson_builder_add_u64(b, 18446744073709551615) == OK
        assert key(b, b"c") == OK
        assert string(b, b"hi\n\"\\\x00\x01\x1f/\xc3\xa9") == OK
        assert key(b, b"d") == OK
        assert lib.anjson_builder_begin_array(b) == OK
        assert lib.anjson_builder_add_bool(b, True) == OK
        assert lib.anjson_builder_add_null(b) == OK
        assert lib.anjson_builder_begin_object(b) == OK
        assert key(b, b"k\"\n") == OK
        assert lib.anjson_builder_add_f64(b, 1.5) == OK
        assert lib.anjson_builder_end_object(b) == OK
        assert lib.anjson_builder_end_array(b) == OK
        assert key(b, b"e") == OK
        assert string(b, b"") == OK
        return lib.anjson_builder_end_object(b)

    out = build(fn)
    expected = (
        b'{"a":-9223372036854775808,"b":18446744073709551615,'
        b'"c":"hi\\n\\"\\\\\\u0000\\u0001\\u001F/\xc3\xa9",'
        b'"d":[true,null,{"k\\"\\n":1.5}],"e":""}'
    )
    check(out == expected, f"basic output {out!r}")
    obj = json.loads(out)
    check(obj["a"] == -9223372036854775808, "i64 min")
    check(obj["b"] == 18446744073709551615, "u64 max")
    check(obj["c"] == "hi\n\"\\\x00\x01\x1f/\u00e9", "string decode")
    check(obj["d"] == [True, None, {"k\"\n": 1.5}], "nested values")
    check(obj["e"] == "", "empty string")


def test_scalars_and_empty_containers():
    check(build(lambda b: lib.anjson_builder_add_null(b)) == b"null", "root null")
    check(build(lambda b: lib.anjson_builder_add_bool(b, True)) == b"true", "root true")
    check(build(lambda b: lib.anjson_builder_add_bool(b, False)) == b"false", "root false")
    check(build(lambda b: lib.anjson_builder_add_i64(b, -1)) == b"-1", "root -1")
    check(build(lambda b: lib.anjson_builder_add_u64(b, 0)) == b"0", "root 0")
    check(build(lambda b: string(b, b"x")) == b'"x"', "root string")
    check(build(lambda b: lib.anjson_builder_add_f64(b, 0.0)) == b"0.0", "root 0.0")

    def empty_obj(b):
        assert lib.anjson_builder_begin_object(b) == OK
        return lib.anjson_builder_end_object(b)

    def empty_arr(b):
        assert lib.anjson_builder_begin_array(b) == OK
        return lib.anjson_builder_end_array(b)

    check(build(empty_obj) == b"{}", "empty object")
    check(build(empty_arr) == b"[]", "empty array")


def test_numbers():
    def nums(b):
        assert lib.anjson_builder_begin_array(b) == OK
        for v in [0, 1, -1, 9, 10, 999, 1000, 1234567890123456789,
                  -9223372036854775808, 9223372036854775807]:
            assert lib.anjson_builder_add_i64(b, v) == OK
        for v in [0, 1, 18446744073709551615, 10000000000000000000]:
            assert lib.anjson_builder_add_u64(b, v) == OK
        return lib.anjson_builder_end_array(b)

    out = build(nums)
    check(out == (b"[0,1,-1,9,10,999,1000,1234567890123456789,"
                  b"-9223372036854775808,9223372036854775807,"
                  b"0,1,18446744073709551615,10000000000000000000]"),
          f"integer output {out!r}")


def test_floats():
    cases = [
        (0.0, b"0.0"),
        (-0.0, b"-0.0"),
        (1.0, b"1.0"),
        (-1.0, b"-1.0"),
        (1.5, b"1.5"),
        (0.1, b"0.1"),
        (0.25, b"0.25"),
        (1e-6, b"0.000001"),
        (1e-7, b"1e-7"),
        (1e20, b"100000000000000000000.0"),
        (1e21, b"1e21"),
        (1e22, b"1e22"),
        (1.2345678901234567, b"1.2345678901234567"),
        (3.141592653589793, b"3.141592653589793"),
        (1e300, b"1e300"),
        (5e-324, b"5e-324"),
        (2.2250738585072014e-308, b"2.2250738585072014e-308"),
        (100.0, b"100.0"),
        (123456789012345678.0, b"123456789012345680.0"),
        (0.000001234, b"0.000001234"),
        (1.7976931348623157e308, b"1.7976931348623157e308"),
        (1.5e-7, b"1.5e-7"),
        (9.99, b"9.99"),
        (1e-300, b"1e-300"),
        (1.234e-300, b"1.234e-300"),
        (2.171830542301996e20, b"217183054230199600000.0"),
        (-80024498506220368.0, b"-80024498506220370.0"),
        (0.3333333333333333, b"0.3333333333333333"),
    ]
    for v, want in cases:
        out = build(lambda b, v=v: lib.anjson_builder_add_f64(b, v))
        check(out == want, f"f64 {v!r}: got {out!r}, want {want!r}")


def test_nonfinite():
    def raw_f64_bits(v):
        b = lib.anjson_builder_new()
        check(b > 0, "new nonfinite builder")
        assert lib.anjson_builder_begin_array(b) == OK
        rc = lib.anjson_builder_add_f64(b, v)
        check(rc == ERR_NONFINITE, f"nonfinite rc={rc}")
        check(lib.anjson_builder_error(b) == ERR_NONFINITE, "nonfinite sticky")
        check(lib.anjson_builder_data(b) is None, "no data in error state")
        check(lib.anjson_builder_len(b) == 0, "len 0 in error state")
        assert lib.anjson_builder_reset(b) == OK
        check(lib.anjson_builder_error(b) == OK, "reset clears error")
        assert lib.anjson_builder_begin_array(b) == OK
        assert lib.anjson_builder_add_i64(b, 7) == OK
        assert lib.anjson_builder_end_array(b) == OK
        check(lib.anjson_builder_data(b) is not None, "data after reset")
        n = lib.anjson_builder_len(b)
        check(ctypes.string_at(lib.anjson_builder_data(b), n) == b"[7]",
              "output after reset")
        lib.anjson_builder_free(b)

    for v in [float("nan"), float("inf"), float("-inf")]:
        raw_f64_bits(v)


def test_errors_and_recovery():
    def expect_error(fn, code, what):
        b = lib.anjson_builder_new()
        check(b > 0, what + " new")
        rc = fn(b)
        check(rc == code, f"{what}: rc={rc}, want {code}")
        check(lib.anjson_builder_error(b) == code, what + " sticky")
        check(lib.anjson_builder_reset(b) == OK, what + " reset")
        check(lib.anjson_builder_error(b) == OK, what + " reset error")
        lib.anjson_builder_free(b)

    expect_error(lambda b: key(b, b"a"), ERR_STATE, "key at root")
    expect_error(lambda b: lib.anjson_builder_end_object(b), ERR_STATE,
                 "end object at root")
    expect_error(lambda b: lib.anjson_builder_end_array(b), ERR_STATE,
                 "end array at root")

    def key_in_array(b):
        assert lib.anjson_builder_begin_array(b) == OK
        return key(b, b"a")

    expect_error(key_in_array, ERR_STATE, "key in array")

    def double_key(b):
        assert lib.anjson_builder_begin_object(b) == OK
        assert key(b, b"a") == OK
        return key(b, b"b")

    expect_error(double_key, ERR_STATE, "two keys")

    def missing_key(b):
        assert lib.anjson_builder_begin_object(b) == OK
        return lib.anjson_builder_add_i64(b, 1)

    expect_error(missing_key, ERR_STATE, "object value without key")

    def end_with_key(b):
        assert lib.anjson_builder_begin_object(b) == OK
        assert key(b, b"a") == OK
        return lib.anjson_builder_end_object(b)

    expect_error(end_with_key, ERR_STATE, "end object with pending key")

    def mismatch(b):
        assert lib.anjson_builder_begin_object(b) == OK
        return lib.anjson_builder_end_array(b)

    expect_error(mismatch, ERR_STATE, "mismatched close")

    def double_root(b):
        assert lib.anjson_builder_add_i64(b, 1) == OK
        return lib.anjson_builder_add_i64(b, 2)

    expect_error(double_root, ERR_STATE, "value after root")

    def null_ptr(b):
        assert lib.anjson_builder_begin_object(b) == OK
        assert lib.anjson_builder_key(b, None, 1) == ERR_INVALID_ARGUMENT
        # Invalid argument is not sticky: the builder is still usable.
        assert lib.anjson_builder_error(b) == OK
        assert key(b, b"ok") == OK
        return lib.anjson_builder_add_bool(b, True)

    b = lib.anjson_builder_new()
    check(null_ptr(b) == OK, "null argument non-sticky")
    assert lib.anjson_builder_end_object(b) == OK
    n = lib.anjson_builder_len(b)
    check(ctypes.string_at(lib.anjson_builder_data(b), n) == b'{"ok":true}',
          "output after non-sticky null arg")
    lib.anjson_builder_free(b)

    # Huge length is rejected before dereferencing the pointer.
    b = lib.anjson_builder_new()
    assert lib.anjson_builder_begin_array(b) == OK
    check(lib.anjson_builder_add_string(b, None, 1 << 49) ==
          ERR_INVALID_ARGUMENT, "oversized string")
    check(lib.anjson_builder_key(b, None, 1 << 49) ==
          ERR_INVALID_ARGUMENT, "oversized key")
    lib.anjson_builder_free(b)

    # Incomplete builder is not readable and write_into reports state errors.
    b = lib.anjson_builder_new()
    assert lib.anjson_builder_begin_object(b) == OK
    assert key(b, b"a") == OK
    check(not lib.anjson_builder_complete(b), "incomplete not complete")
    check(lib.anjson_builder_data(b) is None, "incomplete data NULL")
    check(lib.anjson_builder_len(b) == 0, "incomplete len 0")
    out = (ctypes.c_ubyte * 8)()
    olen = c_size(99)
    check(lib.anjson_builder_write_into(b, out, 8, ctypes.byref(olen)) ==
          ERR_STATE, "incomplete write_into error")
    check(olen.value == 0, "incomplete write_into out_len 0")
    lib.anjson_builder_free(b)


def test_invalid_handles():
    for h in [0, -1, -123456]:
        check(lib.anjson_builder_reset(h) == ERR_INVALID_ARGUMENT, "reset invalid")
        check(lib.anjson_builder_begin_object(h) == ERR_INVALID_ARGUMENT,
              "begin invalid")
        check(lib.anjson_builder_error(h) == ERR_INVALID_ARGUMENT, "error invalid")
        check(not lib.anjson_builder_complete(h), "complete invalid")
        check(lib.anjson_builder_len(h) == 0, "len invalid")
        check(lib.anjson_builder_data(h) is None, "data invalid")
        lib.anjson_builder_free(h)
    b = lib.anjson_builder_new()
    check(b > 0 and lib.anjson_builder_reset(b) == OK, "valid reset")
    lib.anjson_builder_free(b)


def test_write_into_and_reuse():
    b = lib.anjson_builder_new()
    check(b > 0, "new write_into builder")
    assert lib.anjson_builder_reserve(b, 1 << 16) == OK
    data = b"hello \"world\"\n" + b"a" * 1234
    raw = buf(data)
    assert lib.anjson_builder_begin_object(b) == OK
    assert key(b, b"text") == OK
    assert lib.anjson_builder_add_string(b, raw, len(data)) == OK
    assert key(b, b"n") == OK
    assert lib.anjson_builder_add_i64(b, 12345) == OK
    assert lib.anjson_builder_end_object(b) == OK
    n = lib.anjson_builder_len(b)
    p = lib.anjson_builder_data(b)
    direct = ctypes.string_at(p, n)
    check(json.loads(direct)["text"] == data.decode(), "direct data")

    olen = c_size(999)
    check(lib.anjson_builder_write_into(b, None, 0, ctypes.byref(olen)) ==
          ERR_BUFFER_TOO_SMALL, "size query")
    check(olen.value == n, "size query length")
    check(lib.anjson_builder_write_into(b, None, 4, ctypes.byref(olen)) ==
          ERR_INVALID_ARGUMENT, "out NULL cap > 0")
    check(lib.anjson_builder_write_into(b, None, 0, None) ==
          ERR_INVALID_ARGUMENT, "out_len NULL")
    small = (ctypes.c_ubyte * max(1, n - 1))()
    check(lib.anjson_builder_write_into(b, small, n - 1, ctypes.byref(olen)) ==
          ERR_BUFFER_TOO_SMALL, "small buffer")
    check(olen.value == n, "small buffer required length")
    exact = (ctypes.c_ubyte * n)()
    check(lib.anjson_builder_write_into(b, exact, n, ctypes.byref(olen)) == OK,
          "exact buffer")
    check(olen.value == n and bytes(exact) == direct, "exact buffer bytes")
    big = (ctypes.c_ubyte * (n + 8))()
    ctypes.memset(big, 0xAA, n + 8)
    check(lib.anjson_builder_write_into(b, big, n + 8, ctypes.byref(olen)) == OK,
          "buffer with NUL")
    check(olen.value == n and bytes(big[:n]) == direct, "with NUL bytes")
    check(big[n] == 0 and big[n + 1] == 0xAA, "NUL only at out[len]")

    # Repeated reset/reuse: build the same output many times and a smaller one.
    for i in range(200):
        check(lib.anjson_builder_reset(b) == OK, "reset loop")
        assert lib.anjson_builder_begin_object(b) == OK
        assert key(b, b"i") == OK
        assert lib.anjson_builder_add_i64(b, i) == OK
        assert lib.anjson_builder_end_object(b) == OK
        check(lib.anjson_builder_len(b) > 0, "len loop")
    check(ctypes.string_at(lib.anjson_builder_data(b),
                          lib.anjson_builder_len(b)) == b'{"i":199}',
          "reuse output")
    lib.anjson_builder_free(b)


def test_deep_nesting_and_large_strings():
    depth = 600

    def deep(b):
        i = 0
        while i < depth:
            assert lib.anjson_builder_begin_array(b) == OK
            i += 1
        assert lib.anjson_builder_add_i64(b, 1) == OK
        i = 0
        while i < depth:
            assert lib.anjson_builder_end_array(b) == OK
            i += 1
        return None

    out = build(deep)
    check(out == b"[" * depth + b"1" + b"]" * depth, "deep nesting")

    big = b"x" * 100000
    out = build(lambda b: string(b, big))
    check(out == b'"' + big + b'"' and len(out) == 100002, "large string")

    esc = b'"' * 5000
    out = build(lambda b: string(b, esc))
    check(out == b'"' + b'\\"' * 5000 + b'"', "escape-heavy string")


def test_duplicate_keys_and_independent_handles():
    def fn(b):
        assert lib.anjson_builder_begin_object(b) == OK
        assert key(b, b"a") == OK
        assert lib.anjson_builder_add_i64(b, 1) == OK
        assert key(b, b"a") == OK
        assert lib.anjson_builder_add_i64(b, 2) == OK
        return lib.anjson_builder_end_object(b)

    check(build(fn) == b'{"a":1,"a":2}', "duplicate keys order")

    b1 = lib.anjson_builder_new()
    b2 = lib.anjson_builder_new()
    check(b1 > 0 and b2 > 0 and b1 != b2, "independent handles")
    assert lib.anjson_builder_begin_array(b1) == OK
    assert lib.anjson_builder_begin_object(b2) == OK
    assert lib.anjson_builder_add_i64(b1, 1) == OK
    assert key(b2, b"x") == OK
    assert lib.anjson_builder_add_i64(b2, 2) == OK
    assert lib.anjson_builder_end_array(b1) == OK
    assert lib.anjson_builder_end_object(b2) == OK
    n1 = lib.anjson_builder_len(b1)
    n2 = lib.anjson_builder_len(b2)
    check(ctypes.string_at(lib.anjson_builder_data(b1), n1) == b"[1]",
          "handle 1 output")
    check(ctypes.string_at(lib.anjson_builder_data(b2), n2) == b'{"x":2}',
          "handle 2 output")
    lib.anjson_builder_free(b1)
    lib.anjson_builder_free(b2)


def test_combined_keys():
    def kp(s):
        return buf(s), len(s)

    def fn(b):
        assert lib.anjson_builder_begin_object(b) == OK
        assert lib.anjson_builder_key_null(b, *kp(b"n")) == OK
        assert lib.anjson_builder_key_bool(b, *kp(b"t"), True) == OK
        assert lib.anjson_builder_key_bool(b, *kp(b"f"), False) == OK
        assert lib.anjson_builder_key_i64(b, *kp(b"i"), -9223372036854775808) == OK
        assert lib.anjson_builder_key_u64(b, *kp(b"u"), 18446744073709551615) == OK
        assert lib.anjson_builder_key_f64(b, *kp(b"fl"), 1e21) == OK
        assert lib.anjson_builder_key_string(b, *kp(b"s"), buf(b"a\"b\n"), 4) == OK
        assert lib.anjson_builder_key_begin_object(b, *kp(b"o")) == OK
        assert lib.anjson_builder_key_i64(b, *kp(b"x"), 1) == OK
        assert lib.anjson_builder_end_object(b) == OK
        assert lib.anjson_builder_key_begin_array(b, *kp(b"a")) == OK
        assert lib.anjson_builder_add_i64(b, 2) == OK
        assert lib.anjson_builder_end_array(b) == OK
        assert lib.anjson_builder_key_null(b, *kp(b"q\"\n")) == OK
        return lib.anjson_builder_end_object(b)

    out = build(fn)
    check(out == (b'{"n":null,"t":true,"f":false,'
                  b'"i":-9223372036854775808,"u":18446744073709551615,'
                  b'"fl":1e21,"s":"a\\"b\\n","o":{"x":1},"a":[2],"q\\"\\n":null}'),
          f"combined keys output {out!r}")

    # Invalid key/value arguments are checked before writing anything.
    b = lib.anjson_builder_new()
    assert lib.anjson_builder_begin_object(b) == OK
    check(lib.anjson_builder_key_string(b, None, 1, buf(b"x"), 1) ==
          ERR_INVALID_ARGUMENT, "combined null key")
    check(lib.anjson_builder_key_string(b, *kp(b"k"), None, 1) ==
          ERR_INVALID_ARGUMENT, "combined null string")
    check(lib.anjson_builder_key_i64(b, None, 1, 1) ==
          ERR_INVALID_ARGUMENT, "combined i64 null key")
    check(lib.anjson_builder_key_f64(b, *kp(b"k"), float("nan")) ==
          ERR_NONFINITE, "combined f64 NaN")
    check(lib.anjson_builder_error(b) == ERR_NONFINITE, "combined sticky")
    check(lib.anjson_builder_reset(b) == OK, "combined reset")
    assert lib.anjson_builder_begin_object(b) == OK
    assert lib.anjson_builder_key_bool(b, *kp(b"ok"), True) == OK
    assert lib.anjson_builder_end_object(b) == OK
    n = lib.anjson_builder_len(b)
    check(ctypes.string_at(lib.anjson_builder_data(b), n) == b'{"ok":true}',
          "combined recovery")
    lib.anjson_builder_free(b)


def main():
    test_basic()
    test_scalars_and_empty_containers()
    test_numbers()
    test_floats()
    test_nonfinite()
    test_errors_and_recovery()
    test_invalid_handles()
    test_write_into_and_reuse()
    test_deep_nesting_and_large_strings()
    test_duplicate_keys_and_independent_handles()
    test_combined_keys()
    print(f"builder_smoke: {checks} checks ok")


if __name__ == "__main__":
    main()
