# anjson C ABI

anjson ships a C ABI shared library (`build/libanjson.so`) so C, C++, Python,
Rust, Go and other languages can parse, validate, minify and query JSON without
embedding the AnLang toolchain. The implementation lives in `src/capi.anl`
(`(module anjson.capi)`), which imports `src/anjson.anl` and exports plain C
symbols via `(export c)`. The public declarations are in
[`include/anjson.h`](../include/anjson.h).

Scope: Linux ELF x86-64 (System V ABI), 64-bit `size_t` / `uint64_t`.

## Build and link

```sh
make lib          # builds build/libanjson.so with anlangc build --shared
make capi-test    # runs the ctypes test and the C11 smoke test
```

With a custom toolchain:

```sh
make lib ANLANGC=/path/to/anlangc ANLANG_STD=/path/to/std
make capi-test CC=clang
```

The toolchain must provide `anlangc build --shared` and the raw-memory bridge
primitives `bytes.new_from_raw` / `bytes.copy_to_raw` / `bytes.append_raw`.
Link from C with:

```sh
cc -std=c11 -Iinclude app.c -Lbuild -lanjson -Wl,-rpath,'$ORIGIN' -o app
```

From Python use `ctypes.CDLL("build/libanjson.so")`; from other runtimes load
the shared object with their standard C ABI FFI.

## Types and ownership

```c
typedef int64_t anjson_doc;
```

`anjson_doc` is an opaque document handle. `anjson_parse` returns a positive
handle on success and `0` on failure. The handle owns both the parsed DOM and a
private copy of the input bytes; call `anjson_free` exactly once when done.
`anjson_free(0)` and `anjson_free` with a negative value are no-ops. Using a
handle after freeing it, or freeing it twice, is undefined behavior.

AnLang strings cannot appear in an exported C signature, so every byte string
crosses the boundary as `(pointer, length)`. A pointer may be `NULL` only when
its length is `0`; the empty path (`path = NULL, path_len = 0`, or `""`) denotes
the document root. Input buffers are copied into the library during the call
and may be reused or freed immediately after it returns. All output goes to
caller-provided buffers.

Threading: a document handle is a single-threaded object and must not be used
concurrently from multiple threads. Distinct handles have independent
ownership, but the underlying AnLang runtime uses process-global allocation
state without a lock; synchronize externally if multiple threads call the
library concurrently.

## Constants

| Enum | Value | Meaning |
| --- | ---: | --- |
| `ANJSON_OK` | 0 | success |
| `ANJSON_ERR_INVALID_ARGUMENT` | -1 | invalid handle or argument |
| `ANJSON_ERR_NO_MEMORY` | -2 | allocation failure |
| `ANJSON_ERR_MISSING` | -3 | path missing or value type mismatch |
| `ANJSON_ERR_PARSE` | -4 | input is not valid JSON |
| `ANJSON_ERR_BUFFER_TOO_SMALL` | -5 | `cap` is smaller than required |

| Type code | Meaning |
| ---: | --- |
| `ANJSON_TYPE_INVALID` = 0 | invalid handle/path or query failure |
| `ANJSON_TYPE_NULL` = 1 | `null` |
| `ANJSON_TYPE_BOOL` = 2 | boolean |
| `ANJSON_TYPE_INT` = 3 | integer (signed or unsigned 64-bit range) |
| `ANJSON_TYPE_REAL` = 4 | real number |
| `ANJSON_TYPE_STRING` = 5 | string |
| `ANJSON_TYPE_ARRAY` = 6 | array |
| `ANJSON_TYPE_OBJECT` = 7 | object |

These match `value_type` / `path_type` in [`docs/API.md`](API.md).

## Functions

### `int64_t anjson_parse(const uint8_t *data, size_t len, size_t *error_offset)`

Parse `len` bytes of JSON. Returns a positive `anjson_doc` on success, `0` on
failure. `error_offset`, when non-NULL, is set to `0` on success and on invalid
arguments, and to the 1-based byte offset of the parse error for invalid JSON.
`data == NULL` with `len > 0` (or an unsupported length) returns `0` with
`*error_offset = 0`. The input is copied internally.

### `void anjson_free(int64_t doc)`

Release the DOM and input copy owned by `doc`. `doc <= 0` is a no-op.

### `uint32_t anjson_type(int64_t doc)`

Root value type code, or `ANJSON_TYPE_INVALID` for an invalid handle.

### `uint32_t anjson_path_type(int64_t doc, const uint8_t *path, size_t path_len)`

Type code at a `/`-separated path, or `0` if the path is missing or the handle
or arguments are invalid. Path syntax matches the AnLang API: consecutive `/`
are skipped, array indices are decimal digits, and the empty path is the root.

### `int64_t anjson_path_len(int64_t doc, const uint8_t *path, size_t path_len)`

Element count of an array/object at `path`; `-1` if the path is missing, the
value is not a container, or the handle/arguments are invalid.

### Typed lookups

```c
uint64_t anjson_path_u64(int64_t doc, const uint8_t *path, size_t path_len, uint64_t fallback);
int64_t  anjson_path_i64(int64_t doc, const uint8_t *path, size_t path_len, int64_t fallback);
double   anjson_path_f64(int64_t doc, const uint8_t *path, size_t path_len, double fallback);
bool     anjson_path_bool(int64_t doc, const uint8_t *path, size_t path_len, bool fallback);
```

Each returns the value at `path` or `fallback` unchanged when the path is
missing, the value has a different type, the number does not fit, or the handle
or arguments are invalid.

### `int64_t anjson_path_string(int64_t doc, const uint8_t *path, size_t path_len, uint8_t *out, size_t cap, size_t *out_len)`

Copy the string at `path` into `out`.

| Return | Condition | `*out_len` | `out` |
| --- | --- | --- | --- |
| `0` | success | byte length, excluding any NUL | written; NUL appended if `cap >= len + 1`, otherwise exactly `len` bytes when `cap == len` |
| `-1` | `out_len == NULL`, `out == NULL && cap > 0`, invalid handle, or `path == NULL && path_len > 0` | `0` (when writable) | untouched |
| `-2` | allocation failure | `0` | untouched |
| `-3` | path missing or value is not a string | `0` | untouched |
| `-5` | `cap < len` | required byte length | untouched |

Special cases: `out == NULL` with `cap == 0` is a size query; it returns `0`
with `*out_len = 0` when the string is empty, otherwise `-5` with
`*out_len = len`. Returned strings are the decoded value (JSON escapes such as
`\n` are decoded) and may contain embedded NUL bytes.

### `int64_t anjson_validate(const uint8_t *data, size_t len, size_t *error_offset)`

Returns `0` when the input is valid JSON or the arguments are invalid
(`data == NULL && len > 0`, unsupported length). For invalid JSON it returns
the 1-based byte offset of the first error. `error_offset`, when non-NULL,
receives the same value as the return (`0` when valid or on invalid arguments).
The input is copied internally.

### `int64_t anjson_minify(const uint8_t *data, size_t len, uint8_t *out, size_t cap, size_t *out_len)`

Validate and remove whitespace outside JSON strings, writing the result to
`out`.

| Return | Condition | `*out_len` | `out` |
| --- | --- | --- | --- |
| `0` | success | minified byte length, excluding any NUL | written; NUL appended if `cap >= len + 1` |
| `-1` | `out_len == NULL`, `data == NULL && len > 0`, `out == NULL && cap > 0`, or unsupported input length | `0` (when writable) | untouched |
| `-2` | allocation failure | `0` | untouched |
| `-4` | input is not valid JSON | `0` | untouched |
| `-5` | `cap < minified length` | required byte length | untouched |

As with `anjson_path_string`, `out == NULL` with `cap == 0` is a size query.
Strings inside the JSON are preserved byte-for-byte, including escapes and
UTF-8.

## C example

```c
#include "anjson.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *json = "{\"a\":42,\"b\":\"hi\"}";
    size_t err = 0;
    int64_t doc = anjson_parse((const uint8_t *)json, strlen(json), &err);
    if (doc <= 0) {
        fprintf(stderr, "parse failed at byte %zu\n", err);
        return 1;
    }
    printf("a=%llu\n", (unsigned long long)anjson_path_u64(
        doc, (const uint8_t *)"a", 1, 0));

    uint8_t buf[16];
    size_t n = 0;
    int64_t rc = anjson_path_string(doc, (const uint8_t *)"b", 1,
                                    buf, sizeof(buf), &n);
    if (rc == ANJSON_OK) {
        printf("b=%.*s (len=%zu)\n", (int)n, (char *)buf, n);
    }
    anjson_free(doc);
    return 0;
}
```

## Python ctypes example

```python
import ctypes

lib = ctypes.CDLL("build/libanjson.so")
lib.anjson_parse.argtypes = [ctypes.c_void_p, ctypes.c_size_t,
                             ctypes.POINTER(ctypes.c_size_t)]
lib.anjson_parse.restype = ctypes.c_int64
lib.anjson_path_string.argtypes = [ctypes.c_int64, ctypes.c_void_p,
                                   ctypes.c_size_t, ctypes.c_void_p,
                                   ctypes.c_size_t,
                                   ctypes.POINTER(ctypes.c_size_t)]
lib.anjson_path_string.restype = ctypes.c_int64
lib.anjson_free.argtypes = [ctypes.c_int64]

data = b'{"a":42,"b":"hi\\n"}'
path = b"b"
err = ctypes.c_size_t(0)
doc = lib.anjson_parse(data, len(data), ctypes.byref(err))
assert doc > 0 and err.value == 0

out = (ctypes.c_ubyte * 16)()
n = ctypes.c_size_t(0)
rc = lib.anjson_path_string(doc, path, len(path), out, 16, ctypes.byref(n))
assert rc == 0 and bytes(out[:n.value]) == b"hi\n"
lib.anjson_free(doc)
```

## Calling the C ABI from AnLang FFI

AnLang programs can call `build/libanjson.so` through `.anlbind` bindings and
`(call.extern ...)` without embedding the implementation. The complete example
used by the benchmark lives in `tests/bench/cabi/anjson.anlbind`,
`tests/bench/cabi/anl_anjson_ffi.anl` and `tests/bench/cabi/x86_64-linux.anlabi`.

A minimal binding:

```text
(anlbind 1
  (id bench.anjson)
  (target "x86_64-unknown-linux-gnu")
  (c-abi sysv-amd64-v1)
  (library (runtime-name "libanjson.so") (link-name "anjson"))
  (functions
    (fn parse
      (symbol "anjson_parse")
      (params (data (ptr-const c-uchar)) (len c-size)
              (error_offset (ptr c-size)))
      (ret c-int64) (effects alloc) (unwind none))
    (fn free
      (symbol "anjson_free")
      (params (doc c-int64)) (ret c-void)
      (effects alloc) (unwind none))
    (fn path_u64
      (symbol "anjson_path_u64")
      (params (doc c-int64) (path (ptr-const c-uchar)) (path_len c-size)
              (fallback c-uint64))
      (ret c-uint64) (effects alloc) (unwind none))))
```

Use a complete target ABI description that declares every C scalar the binding
references (`c-uchar`, `c-size`, `c-int64`, `c-bool`, ...). The repository
includes one at `tests/bench/cabi/x86_64-linux.anlabi`; the trimmed
`examples/hello/x86_64-linux.anlabi` in the AnLangCode snapshot only declares a
subset of scalars and is not sufficient for these bindings.

Safe wrappers keep raw pointers out of normal AnLang code. Byte buffers are
built once with `bytes.new` + `bytes.append_str`; `bytes.data_addr` gives the
`u64` address and `bytes.len` the length, which the wrapper converts with
`ptr.from_u64` inside `(unsafe ...)`:

```anl
(anl 1
  (module example.anjson_ffi)
  (import "io.anl" (only println_u64))
  (fn ffi_parse
    (params (addr u64) (len u64))
    (ret i64) (effects alloc)
    (let p (unsafe (ptr.from_u64 u8 addr)))
    (let err (unsafe (ptr.null u64)))
    (let doc (unsafe (call.extern bench.anjson parse p len err)))
    (return doc))
  (fn ffi_path_u64
    (params (doc i64) (paddr u64) (plen u64) (fb u64))
    (ret u64) (effects alloc)
    (let p (unsafe (ptr.from_u64 u8 paddr)))
    (let r (unsafe (call.extern bench.anjson path_u64 doc p plen fb)))
    (return r))
  (fn mk_bytes
    (params (s string)) (ret i64) (effects alloc)
    (let h (bytes.new (str.len s)))
    (let ok (bytes.append_str h s))
    (if (not ok) (do (bytes.free h) (return (const i64 0))) (do))
    (return h))
  (fn main
    (params) (ret u32) (effects io alloc)
    (let jh (call mk_bytes "{\"a\":42}"))
    (let ph (call mk_bytes "a"))
    (let doc (call ffi_parse (bytes.data_addr jh) (bytes.len jh)))
    (let v (call ffi_path_u64 doc (bytes.data_addr ph) (bytes.len ph)
             (const u64 0)))
    (call println_u64 v)
    (unsafe (call.extern bench.anjson free doc))
    (return (const u32 0))))
```

`anjson_path_string` follows the same `(ptr, len)` pattern; pass a writable
buffer (`bytes.new` + `bytes.set_len`) and an 8-byte `size_t` slot as the
`out_len` pointer, then read the length back with `bytes.load_u64_le`.
`bytes.data_addr` is invalidated by any later resize/free of that handle, so
build all input/path handles before taking addresses and keep them alive for
the duration of the calls.

Emit LLVM IR with the binding environment and link the runtime archive plus
`libanjson.so`:

```sh
anlangc ffi-emit-llvm tests/bench/cabi/x86_64-linux.anlabi \
  tests/bench/cabi/anjson.anlbind app.anl app.ll
clang -O2 -march=native -x ir app.ll -x none \
  /path/to/toolchain/libanlangrt.a -Lbuild -lanjson \
  -lz -ldl -lm -lpthread -o app
LD_LIBRARY_PATH=build ./app
```

`anlangc ffi-check <abi> <binding> <file.anl>` validates the binding and
wrapper without code generation. `make bench-cabi` runs the complete four-way
(plus bridge and direct-module reference columns) benchmark described in
[`BENCHMARKS.md`](BENCHMARKS.md); the bridge pattern for C libraries whose API
is mostly header-inline functions (yyjson) is in `tests/bench/cabi/yyjson_bridge.c`.

## yyjson-compatible C API subset

A source-level compatible **read/query subset** of yyjson 0.13.0 is provided by
[`compat/yyjson/yyjson.h`](../compat/yyjson/yyjson.h) and
`compat/yyjson/src/compat.anl`, built as `build/libanjson_yyjson.so`:

```sh
make yyjson-compat         # builds build/libanjson_yyjson.so
make yyjson-compat-test    # C11 smoke test + exported-symbol check
make bench-yyjson-compat   # same C program vs reference yyjson (if available)
cc -std=c11 -O2 -Icompat/yyjson app.c -Lbuild -lanjson_yyjson \
   -Wl,-rpath,'$ORIGIN' -lm -o app
```

The subset exports 33 plain C symbols with yyjson names and semantics
(`yyjson_read` with `YYJSON_READ_NOFLAG`, `yyjson_doc_free`,
`yyjson_doc_get_root`, object/array lookup and sizes, type predicates, scalar
getters and `yyjson_equals_str`/`yyjson_equals_strn`). `yyjson_doc` and
`yyjson_val` are opaque, so this is a source-level subset rather than a full
header/ABI replacement: flags other than 0, iterators, mutable documents, the
writer, JSON Pointer/Patch, allocator hooks, direct struct-field access and
`yyjson_read_opts`/`yyjson_read_file` are not supported in v0.

The implementation uses document-owned proxy values and lazily cached
NUL-terminated strings. `yyjson_get_str` therefore copies a large string on
first access per value; see [`YYJSON_COMPAT.md`](YYJSON_COMPAT.md) for the
supported surface, known differences from yyjson 0.13.0, attribution and the
same-source benchmark comparison.

## Implementation notes

- **Opaque handle carrier.** The id returned to C is a 16-byte `bytes` handle
  storing two full 64-bit AnLang handles: the DOM handle at offset 0 and the
  input `bytes` handle at offset 8. Native AnLang handles are 64-bit pointers,
  so packing both into 32-bit halves would truncate them. `free` unpacks the
  DOM handle (which unpins the source string), frees the input buffer, then
  frees the carrier. `parse_result` pins the parsed input in native builds, so
  the input copy must stay alive until `free`.
- **Temporary path buffers.** Each query copies the C path into a temporary
  `bytes` handle (via `bytes.new_from_raw`), takes a short-lived
  `bytes.as_string` view, calls the corresponding `anjson` function, and frees
  the temporary handle before returning. Output strings are copied into an
  internal `bytes` buffer and written out with `bytes.copy_to_raw`.
- **`validate` and `minify`.** `validate` copies input bytes and calls
  `validate`; `minify` validates first (to distinguish invalid JSON from a
  fallback) and then calls `minify_or`. Because `minify_or` can return a
  zero-copy view of the input when no whitespace is present, the result is
  copied into an output buffer before the temporary input handle is freed.
- **Exported symbols.** Only the functions listed above are exported:

  ```text
  anjson_parse            anjson_free
  anjson_type             anjson_path_type
  anjson_path_len         anjson_path_u64
  anjson_path_i64         anjson_path_f64
  anjson_path_bool        anjson_path_string
  anjson_validate         anjson_minify
  ```

  Check locally with:

  ```sh
  nm -D --defined-only build/libanjson.so | grep ' T anjson_'
  ```

## Limitations

- The yyjson-compatible interface is an opaque read/query subset in
  `compat/yyjson/` (see [`YYJSON_COMPAT.md`](YYJSON_COMPAT.md)), not a full
  yyjson ABI; use the native `anjson.h` API for byte-buffer strings, minify and
  validation.
- Only Linux ELF x86-64 is currently supported by `anlangc build --shared`;
  Windows/macOS export support depends on the AnLang toolchain.
- The library exposes only byte-buffer strings, scalar lookups and the
  validator/writer entry points above; there is no streaming parser, DOM
  iteration API or callback interface in the C ABI yet.
- Strings returned by `anjson_path_string` can contain arbitrary bytes
  including NUL; always use the returned length and do not rely on NUL
  termination unless you allocated `cap >= len + 1`.
- Arbitrary/reused handles are not validated; the C caller must obey the
  ownership rules. Passing a pointer into invalid memory for `data`/`path` is
  undefined behavior.
- The toolchain snapshot used for development comes from the AnLang
  `feat/c-abi-shared` branch; `anlangc build --shared` and the raw-memory
  bridge primitives must be available in the toolchain used to build the
  library.
