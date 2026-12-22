# anjson C ABI

anjson ships a C ABI shared library (`build/libanjson.so`) so C, C++, Python,
Rust, Go and other languages can parse, validate, minify, query and build
compact JSON without embedding the AnLang toolchain. The implementation lives in `src/capi.anl`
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
| `ANJSON_ERR_STATE` | -6 | builder structural/state error (sticky until reset) |
| `ANJSON_ERR_NONFINITE` | -7 | builder rejected NaN or +/-Infinity (sticky until reset) |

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
| `ANJSON_TYPE_RAW` = 8 | raw number token (`NUMBER_AS_RAW` / `BIGNUM_AS_RAW`) |

These match `value_type` / `path_type` in [`docs/API.md`](API.md) (with 8
added for raw-number read modes).

### Read flags (`anjson_read_flag`)

Bit positions match yyjson 0.13.0 for the supported subset. All flags except
`NOFLAG` are read-mode flags for `anjson_parse_ex`, `anjson_parse_insitu` and
`anjson_pool_parse`:

| Flag | Value | Behaviour |
| --- | ---: | --- |
| `ANJSON_READ_INSITU` | `1<<0` | Mutate the writable input buffer in place (see INSITU below) |
| `ANJSON_READ_STOP_WHEN_DONE` | `1<<1` | Stop after the first complete JSON value; ignore trailing bytes |
| `ANJSON_READ_ALLOW_TRAILING_COMMAS` | `1<<2` | Allow one trailing comma before `]`/`}` |
| `ANJSON_READ_ALLOW_COMMENTS` | `1<<3` | Allow `//` line and `/* ... */` block comments |
| `ANJSON_READ_ALLOW_INF_AND_NAN` | `1<<4` | Accept case-insensitive `inf`, `infinity`, `nan` with optional leading `-` |
| `ANJSON_READ_NUMBER_AS_RAW` | `1<<5` | Every number (including inf/nan literals when allowed) becomes `ANJSON_TYPE_RAW`; read bytes with `anjson_path_raw` |
| `ANJSON_READ_ALLOW_INVALID_UNICODE` | `1<<6` | Allow invalid UTF-8 and unescaped control bytes inside strings (invalid escape sequences still fail) |
| `ANJSON_READ_BIGNUM_AS_RAW` | `1<<7` | Numbers outside signed/unsigned 64-bit integer range or finite double range become `ANJSON_TYPE_RAW`; overridden by `NUMBER_AS_RAW` |
| `ANJSON_READ_ALLOW_BOM` | `1<<8` | Skip one UTF-8 BOM at the start of input |
| `ANJSON_READ_ALLOW_EXT_NUMBER` | `1<<9` | Allow extended numbers: hexadecimal `0x...`, leading `+`, leading/trailing decimal point (`.5`, `5.`, `5.e2`) |
| `ANJSON_READ_ALLOW_EXT_ESCAPE` | `1<<10` | Allow extended string escapes: `\a`, `\v`, `\?`, `\e`, `\0`, `\'`, `\xNN`, line continuations and unknown escapes (backslash dropped); `\1`-`\9` still fail |
| `ANJSON_READ_ALLOW_EXT_WHITESPACE` | `1<<11` | Allow VT/FF, U+2028/U+2029, NBSP, BOM and other Unicode Zs whitespace between tokens and in comments |
| `ANJSON_READ_ALLOW_SINGLE_QUOTED_STR` | `1<<12` | Allow strings and keys enclosed in single quotes |
| `ANJSON_READ_ALLOW_UNQUOTED_KEY` | `1<<13` | Allow unquoted object keys (identifier start/next, non-ASCII code points, `\u` escapes) |
| `ANJSON_READ_ALLOW_UNESCAPED_CTRL` | `1<<14` | Allow unescaped U+0000..U+001F in strings except LF/CR |

`ANJSON_READ_JSON5` is the composite of bits 2, 3, 4 and 9..14 (trailing
commas, comments, inf/nan and the six extension flags above). Unsupported
flag bits (bit 15 and above) are rejected with
`ANJSON_ERR_INVALID_ARGUMENT` and `error->offset = 0`. New read-mode entry
points accept inputs up to 16,777,215 bytes; larger inputs return
`ANJSON_ERR_INVALID_ARGUMENT` (existing `anjson_parse` keeps its >16 MB legacy
path). The extension flags run through the in-place flag parser, which is
correctness-tested against yyjson 0.13.0 rather than performance-tuned.

### `anjson_parse_error`

```c
typedef struct anjson_parse_error {
    int64_t code;   /* 0 success; -1 invalid arg; -2 no memory; -4 parse error */
    size_t offset;  /* 1-based byte offset for parse errors, else 0 */
} anjson_parse_error;
```

`error` may be `NULL`. Parse errors report a 1-based byte offset; for default
`anjson_parse` (and pool/insitu default flags where applicable) this follows
`anjson_validate`, while flag-enabled in-place reads report the active parser's
detected 1-based position (which can differ from `anjson_validate`/yyjson error
positions on malformed escape sequences; see the flags classification in
`docs/VALIDATION.md`).

## Functions

### `int64_t anjson_parse(const uint8_t *data, size_t len, size_t *error_offset)`

Parse `len` bytes of JSON. Returns a positive `anjson_doc` on success, `0` on
failure. `error_offset`, when non-NULL, is set to `0` on success and on invalid
arguments, and to the 1-based byte offset of the parse error for invalid JSON.
`data == NULL` with `len > 0` (or an unsupported length) returns `0` with
`*error_offset = 0`. The input is copied internally.

### `void anjson_free(int64_t doc)`

Release the DOM and input copy owned by `doc`. `doc <= 0` is a no-op. For a
document created from an `anjson_pool` or from `ANJSON_READ_INSITU`, only the
document's DOM storage is released/reset; the caller-owned input buffer (and
pool buffer) are never freed. For pool documents this is O(1) (it resets the
pool used counter); for other documents it frees the document's own arena.

### Extended read API: INSITU, pool and flags

```c
int64_t anjson_parse_ex(const uint8_t *data, size_t len, uint32_t flags,
                        anjson_pool pool, anjson_parse_error *error);
int64_t anjson_parse_insitu(uint8_t *data, size_t len, uint32_t flags,
                            anjson_parse_error *error);
anjson_pool anjson_pool_init(void *buffer, size_t size);
void anjson_pool_free(anjson_pool pool);
int64_t anjson_pool_reset(anjson_pool pool);
size_t anjson_pool_used(anjson_pool pool);
int64_t anjson_pool_parse(anjson_pool pool, const uint8_t *data, size_t len,
                          uint32_t flags, anjson_parse_error *error);
int64_t anjson_path_raw(int64_t doc, const uint8_t *path, size_t path_len,
                        uint8_t *out, size_t cap, size_t *out_len);
```

- **`anjson_parse_ex(data, len, flags, pool, error)`** parses with the read
  flags above. `pool == 0` uses the default runtime allocator; `pool > 0` uses
  an arena created with `anjson_pool_init`. Without `ANJSON_READ_INSITU`, the
  input is copied into private storage owned by the document. With
  `ANJSON_READ_INSITU`, the caller's writable buffer is parsed in place and
  retained: strings and raw number tokens borrow that buffer, so it must stay
  alive until `anjson_free(doc)`.
- **`anjson_parse_insitu(data, len, flags, error)`** is
  `anjson_parse_ex(data, len, flags | ANJSON_READ_INSITU, 0, error)`. `data`
  must point to writable memory of at least `len` bytes.
- **INSITU buffer semantics (matches yyjson 0.13.0):** the parser writes only
  inside `[data, data + len)` (verified with guard bytes/sentinel tests). For
  every string and key it replaces the closing `"` with a NUL byte; escaped
  strings (`\n`, `\uXXXX`, surrogate pairs, ...) are decoded in place toward
  the start of the string and NUL-terminated at their decoded end (remaining
  original escape bytes after the NUL are left untouched). Query accessors copy
  decoded values out; `anjson_free` never touches the input buffer. Raw number
  tokens borrow the input bytes unchanged and are copied by `anjson_path_raw`.
  The input buffer must remain valid for the entire document lifetime; freeing
  or reusing it before `anjson_free(doc)` is undefined behavior. No padding
  beyond `len` bytes is required by anjson (unlike yyjson's
  `YYJSON_PADDING_SIZE`).
- **Pool arena:** `anjson_pool_init(buffer, size)` creates an arena in
  caller-provided memory and returns an opaque handle (`> 0`) or `0` on invalid
  arguments. The buffer is aligned/used by the library and is not freed by
  `anjson_pool_free`; minimum usable total size is 512 bytes. A pool holds one
  live document at a time: `anjson_pool_parse` resets the arena on every call
  (invalidating any earlier document handle from that pool), parses into it,
  and allocates nothing from the AnLang heap. If the arena is too small it
  returns `0` with `error->code = ANJSON_ERR_NO_MEMORY`. `anjson_free(doc)` for
  a pool document is O(1) and sets `anjson_pool_used(pool)` back to 0;
  `anjson_pool_reset(pool)` does the same without a document, returning 0 or
  `-1` for an invalid handle; `anjson_pool_free(pool)` forgets the handle
  (subsequent uses return invalid-argument). `anjson_pool_used(pool)` reports
  `368 + 16 * node_count + copied_input_len` bytes for non-insitu parses and
  `368 + 16 * node_count` for insitu parses (excluding the borrowed input).
  There is no callback allocator API; custom allocators are supported by
  pointing the pool at caller-owned memory (e.g. a slab/mmap/arena region).
- **Raw numbers:** with `NUMBER_AS_RAW`/`BIGNUM_AS_RAW`, matching values have
  `anjson_type`/`anjson_path_type == ANJSON_TYPE_RAW` (8), typed numeric path
  getters return their fallback, and `anjson_path_raw` copies the original
  token bytes using the same two-phase buffer contract as
  `anjson_path_string` (returns `-3` for missing/non-raw paths).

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

## JSON builder/writer

The native C ABI also includes a compact streaming JSON builder/writer
(`src/builder.anl`, exported from `build/libanjson.so`, declarations in
`include/anjson.h`). It appends JSON bytes directly into a reusable internal
buffer with no per-value DOM allocation, and is designed for workloads such as
HttpArena/libuvcpp's `/json` handler.

```c
typedef int64_t anjson_builder;

int64_t anjson_builder_new(void);                 /* 0 on allocation failure */
void    anjson_builder_free(int64_t b);           /* b <= 0 is a no-op */
int64_t anjson_builder_reset(int64_t b);          /* keep buffers, clear state/error */
int64_t anjson_builder_reserve(int64_t b, size_t cap);

int64_t anjson_builder_begin_object(int64_t b);
int64_t anjson_builder_end_object(int64_t b);
int64_t anjson_builder_begin_array(int64_t b);
int64_t anjson_builder_end_array(int64_t b);
int64_t anjson_builder_key(int64_t b, const uint8_t *key, size_t len);
int64_t anjson_builder_add_null(int64_t b);
int64_t anjson_builder_add_bool(int64_t b, bool value);
int64_t anjson_builder_add_i64(int64_t b, int64_t value);
int64_t anjson_builder_add_u64(int64_t b, uint64_t value);
int64_t anjson_builder_add_f64(int64_t b, double value);
int64_t anjson_builder_add_string(int64_t b, const uint8_t *str, size_t len);

/* Combined key+value convenience calls (validate all args before writing). */
int64_t anjson_builder_key_null(int64_t b, const uint8_t *key, size_t klen);
int64_t anjson_builder_key_bool(int64_t b, const uint8_t *key, size_t klen, bool v);
int64_t anjson_builder_key_i64(int64_t b, const uint8_t *key, size_t klen, int64_t v);
int64_t anjson_builder_key_u64(int64_t b, const uint8_t *key, size_t klen, uint64_t v);
int64_t anjson_builder_key_f64(int64_t b, const uint8_t *key, size_t klen, double v);
int64_t anjson_builder_key_string(int64_t b, const uint8_t *key, size_t klen,
                                  const uint8_t *str, size_t len);
int64_t anjson_builder_key_begin_object(int64_t b, const uint8_t *key, size_t klen);
int64_t anjson_builder_key_begin_array(int64_t b, const uint8_t *key, size_t klen);

const uint8_t *anjson_builder_data(int64_t b);    /* borrowed, complete only */
size_t         anjson_builder_len(int64_t b);     /* 0 unless complete */
bool           anjson_builder_complete(int64_t b);
int64_t        anjson_builder_error(int64_t b);   /* sticky code, 0 if none */
int64_t anjson_builder_write_into(int64_t b, uint8_t *out, size_t cap,
                                  size_t *out_len);
```

- **Ownership/lifetime.** `anjson_builder_new()` returns an independent
  single-threaded handle. `anjson_builder_free()` releases the output buffer
  and container stack. `anjson_builder_reset()` truncates the output to zero
  and clears state/error while retaining allocations for reuse.
- **Data view.** `anjson_builder_data()` returns a borrowed pointer to the
  compact JSON bytes only for a complete, error-free builder; it is valid until
  the next mutation, reset or free and is not NUL terminated. `write_into()`
  copies with the same two-phase semantics and NUL rule as `anjson_minify()`.
- **Formatting.** Keys/strings are escaped like yyjson's default writer
  (`\"`, `\\`, `\b`, `\f`, `\n`, `\r`, `\t`, `\u00XX` uppercase; `/`,
  UTF-8 and arbitrary bytes >= 0x20 pass through). Output is compact and keeps
  object insertion order (duplicate keys allowed). Integers cover full
  `int64_t`/`uint64_t` ranges. Finite doubles use yyjson/ECMAScript compact
  notation; NaN/Infinity return `ANJSON_ERR_NONFINITE`.
- **Errors.** Structural misuse (key outside an object, missing key, double
  key, mismatched/unclosed container, value after root) returns
  `ANJSON_ERR_STATE`. Builder errors are sticky until `reset()`; invalid
  pointer/length arguments return `ANJSON_ERR_INVALID_ARGUMENT` without
  changing state. `data()`/`len()`/`write_into()` reject incomplete builders.
- **Full details and benchmark:** see [`JSON_BUILDER.md`](JSON_BUILDER.md) for
  formatting rules, examples, limitations and the same-payload HttpArena
  `/json` benchmark against upstream yyjson 0.13.0 mutable serialization.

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
- **Builder handle.** The builder id is a 64-byte AnLang `bytes` handle used as
  a meta record: magic, output `bytes` handle, frame-stack `bytes` handle,
  depth, root-started/root-complete flags, sticky error and stack capacity.
  Container frames are 24-byte records `(kind, state, count)` in the stack
  buffer. Output is appended through the output `bytes` handle; `reset()`
  truncates it to zero without shrinking capacity. `data()`/`len()` borrow the
  handle only when the root value is complete and no sticky error is set.
- **Strict read parser.** Default `anjson_parse` (small-document single blob
  and runtime path), `anjson_parse_ex`/`anjson_parse_insitu` and pool parses
  with no read flags use the strict parser (`parse_doc_strict_v2`): keys and
  value strings are scanned with a 32-byte SIMD quote/backslash/control/high
  mask, high-byte strings use unchecked-load SIMD UTF-8 validation, the
  strict in-place decoder (`v3_decode_string`) scans 32-byte segments and
  writes the NUL terminator at the decoded end, whitespace skipping is inline
  SIMD, simple integer/decimal tokens use a 32-byte digit mask, and DOM
  capacity/ownership live in header scratch. Behaviour, node/layout, query
  results, mutation semantics (including NUL-terminated keys/strings) and
  1-based error offsets are unchanged; inputs with read flags still use the
  in-place flag parser, and inputs above 16,777,215 bytes use the legacy path.
- **Exported symbols.** Only the functions listed above are exported:

  ```text
  anjson_parse            anjson_free
  anjson_parse_ex         anjson_parse_insitu
  anjson_pool_init        anjson_pool_free
  anjson_pool_reset       anjson_pool_used
  anjson_pool_parse
  anjson_type             anjson_path_type
  anjson_path_len         anjson_path_u64
  anjson_path_i64         anjson_path_f64
  anjson_path_bool        anjson_path_string
  anjson_path_raw
  anjson_validate         anjson_minify

  anjson_builder_new            anjson_builder_free
  anjson_builder_reset          anjson_builder_reserve
  anjson_builder_begin_object   anjson_builder_begin_array
  anjson_builder_end_object     anjson_builder_end_array
  anjson_builder_key            anjson_builder_add_null
  anjson_builder_add_bool       anjson_builder_add_i64
  anjson_builder_add_u64        anjson_builder_add_f64
  anjson_builder_add_string     anjson_builder_data
  anjson_builder_len            anjson_builder_complete
  anjson_builder_error          anjson_builder_write_into
  anjson_builder_key_null       anjson_builder_key_bool
  anjson_builder_key_i64        anjson_builder_key_u64
  anjson_builder_key_f64        anjson_builder_key_string
  anjson_builder_key_begin_object  anjson_builder_key_begin_array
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
- The library exposes byte-buffer strings, scalar lookups, INSITU/pool/flags
  read modes, the compact streaming builder/writer, and validation/minify
  entry points; there is no streaming parser, DOM iteration/mutation API,
  `add_json_from_doc` helper or allocator-callback interface in the C ABI yet.
  Builder serialization is compact only and rejects non-finite doubles.
- Read flags cover bits 0..14 (INSITU through ALLOW_UNESCAPED_CTRL), matching
  yyjson 0.13.0 positions; bits 15 and above are rejected as invalid arguments.
  New read-mode entry points reject inputs larger than 16,777,215 bytes. Error
  status codes are anjson's negative `anjson_status` values rather than
  yyjson's positive `yyjson_read_code` values, and error offsets are 1-based
  (parser-position based in flag modes; 321 of 3,240 differential pairs have a
  position difference from yyjson, mostly malformed escape cases). There is no
  allocator-callback API: external memory is provided as a fixed caller arena
  through `anjson_pool_init`.
- `anjson_pool_init` accepts only a caller-provided arena buffer (fixed memory,
  minimum 512 bytes); free/reset are O(1), but a pool document is invalidated by
  the next parse/reset on that pool and has no callback-based grow semantics.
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
