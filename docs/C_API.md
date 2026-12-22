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

## DOM access, iteration and RFC 6901 JSON Pointer

`include/anjson.h` also exposes read-only DOM access, stack iterators and
`anjson_ptr_get` over parsed documents (`src/capi.anl`). Typed path helpers
above remain unchanged and compatible.

### Values and ownership

`anjson_val` is an opaque borrowed value handle owned by its document. `NULL`
means no value (missing key, out-of-range index, unresolved pointer, invalid
argument or allocation failure); a JSON `null` is a non-NULL handle with
`ANJSON_TYPE_NULL`. Handles are valid until `anjson_free(doc)` and are
invalidated by it. Handles must not be used with a different document.

Borrowed bytes returned by `anjson_str_data`, `anjson_obj_iter_key`,
`anjson_kv.key` and `anjson_obj_iter_next_kv` belong to the document (decoded
escaped strings/keys are materialized lazily) and stay valid until
`anjson_free(doc)`. They may contain embedded NUL bytes; always use the
explicit length. Keys are matched as exact decoded byte sequences (first
duplicate wins for lookup; iteration preserves every entry in parse order).
Empty keys are valid; `anjson_obj_get` takes a NUL-terminated key, while
`anjson_obj_getn` accepts `(NULL, 0)` for the empty key and arbitrary byte
lengths (and rejects `NULL` with non-zero length).

| Function | Semantics / error returns |
| --- | --- |
| `anjson_doc_root(doc)` | root handle, or `NULL` for invalid handle |
| `anjson_val_type(val)` | `ANJSON_TYPE_*` (0 invalid) |
| `anjson_val_is_null(val)` | `true` iff non-NULL handle of type null |
| `anjson_obj_len(obj)` / `anjson_arr_len(arr)` | member/element count, `-1` on NULL or type mismatch |
| `anjson_obj_get(obj, key)` | first matching member for NUL-terminated key or `NULL` |
| `anjson_obj_getn(obj, key, key_len)` | same with explicit byte length |
| `anjson_arr_get(arr, idx)` | element or `NULL` when out of range/wrong type/NULL |
| `anjson_arr_get_first/last(arr)` | first/last element or `NULL` when empty/wrong type |
| `anjson_str_len(val)` | decoded byte length, `-1` on mismatch/NULL |
| `anjson_str_data(val, &len)` | borrowed decoded bytes (len written; may be 0) or `NULL` |
| `anjson_str_copy(val, out, cap, &len)` | same return codes/buffer/NUL rules as `anjson_path_string` (`0`, `-1`, `-2`, `-3`, `-5`) |
| `anjson_val_i64/u64/f64/bool/raw(val, fallback)` | typed getter; `fallback` on NULL/type mismatch/overflow; `i64` accepts signed and unsigned `<= INT64_MAX`; `u64` accepts only unsigned (rejects `-0`); `f64` converts integers and reals; `raw` returns int bits, IEEE-754 bits, `0/1` for bool, `0` for null |

### Iterators

`anjson_obj_iter` / `anjson_arr_iter` are caller-allocated opaque stack
structs (`_state[8]`). `init` returns `false` for NULL/wrong type/out-of-memory;
`init_unchecked` is an unchecked variant for a value already known to be the
right container type. `free` is a no-op kept for symmetry. Iteration walks
members/elements in DOM parse order, including duplicate keys. A container
value handle may be used to nest iterators. Iterators borrow the document and
must not outlive `anjson_free(doc)`.

- Object: `init`, `has_next`, `next` → value handle (`NULL` at end),
  `key` → borrowed key of the last returned value, `next_kv` →
  `1` entry, `0` at end, `-1` for NULL iterator/out pointer; writes
  `{key, key_len, val, val_type}`.
- Array: `init`, `has_next`, `next` → value handle, `next_info` → value plus
  type code (type output is reset to 0 at end/invalid iterator), `free`.

### `anjson_val anjson_ptr_get(int64_t doc, const uint8_t *ptr, size_t ptr_len)`

Resolves an RFC 6901 JSON Pointer against the document root. `ptr_len == 0`
(including `ptr == NULL`) returns the root. A non-empty pointer must start
with `/`. Tokens are separated by `/`; empty tokens are valid. `~1` decodes to
`/`, `~0` decodes to `~` in one left-to-right pass (`~01` → `~1`); any other
`~` escape or trailing `~` fails (`NULL`). NUL is an ordinary pointer byte,
matching `yyjson_ptr_getn`. Object tokens match decoded key bytes (first
duplicate wins). Array tokens must be `0` or a decimal integer without leading
zeros; `-` (append), negative/empty/non-numeric tokens, overflow and
out-of-range indices fail. Scalar/type mismatches fail. A pointer to JSON null
returns a non-NULL null handle. Results for paths up to 48 bytes are cached
per document; resolution is read-only and repeatable. Invalid doc handle, NULL
`ptr` with non-zero length, or oversized lengths return `NULL`.

### Header inline fast paths and semantics vs yyjson 0.13.0

The header ships optional inline implementations of the read-only accessors
and iterators for the current 64-bit Linux ABI. Define `ANJSON_NO_FAST_INLINE`
before including `anjson.h` to call only exported shared-library symbols; all
exported symbols remain available to FFI/ctypes. Value handles returned by
either path may be passed to exported symbols; iterator structs must be used
with one consistent path (the inline layout and exported layout differ), and
value handles may carry a low-bit type tag inside the header path. The header
inline layout reads internal fast value records and is not a stable binary
format; use the exported ABI for long-term portability.

Implementation notes for the header inline fast path (internal, not a stable
ABI):
- Fast value (FN) records are allocated lazily per document in a 16/32-byte
  layout; `obj_len`/`arr_len`/`str_*`/iterators all read these records.
- Object lookup uses a per-document 2048-slot, 2-way cache (64-byte slots,
  128 KiB) built with the FN table. The slot hint mixes the low 32 bits of the
  caller key address and the container FN address (computed before loading key
  bytes); entries store the container handle plus key length, and exact key
  fingerprints (for keys up to 16 bytes the first/last bytes are exact; for
  longer keys the middle bytes are compared with SSE2 when available). Key
  content is always verified before returning a cached handle, so changing a
  key buffer in place, moving it to a new address, or a slot collision safely
  falls back to the shared-library scan path. Long keys up to 65534 bytes are
  cached; longer keys bypass the cache. Cache reuse depends on the caller key
  address; this is a property of the optimization and not part of the exported
  ABI contract.
- `ANJSON_NO_FAST_INLINE` removes all of the above inline code and calls the
  exported symbols only; both paths return interchangeable value handles.

Pointer parity was tested against yyjson 0.13.0 with
`tests/dom_access_yyjson_parity.py` (234 paths total: 195 corpus paths across five
corpora + 39 handcrafted edge paths, all aligned): empty pointer = root (except `anjson_ptr_get(doc, NULL, 0)`
is accepted as root while `yyjson_ptr_getn(root, NULL, 0)` rejects a NULL
pointer argument), `~0`/`~1`/`~01`, empty tokens, Unicode/NUL/escaped keys,
first-duplicate lookup, leading-zero/`-`/negative/overflow/out-of-range array
tokens, type mismatches and invalid escapes agree. `anjson_obj_getn`/
`anjson_arr_get`/iterators are new read-side APIs with no direct yyjson ABI
symbol names; the benchmark harness compares equivalent predicates and
payloads against yyjson and checks equal checksums. Deep copy, equality and
mutation are not part of this read-only API yet.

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

- **Opaque handle carrier.** The id returned to C is a `bytes` handle whose
  data block (9152 bytes) stores the DOM handle, input `bytes` handle, cached
  DOM/input addresses, the lazily built fast-value-node base address, the
  per-document lookup-table base, the pointer cache handles, and the inline
  path-prefix cache. `free` releases the fast-value block and its chunks,
  pointer cache, DOM handle, input buffer and carrier. `parse_result` pins the
  parsed input in native builds, so the input copy must stay alive until
  `free`.
- **Fast value nodes (FN) and lookup table.** The first DOM access
  materializes a per-document block mirroring the DOM nodes as 16-byte leaf
  records and 32-byte container records. Each record starts with a packed
  head word (kind, flag, next/key byte delta and 28-bit key length) and a
  payload word; object keys are copied once into an aligned key arena inside
  the block. Strings use a packed `ptr48 | (len << 48)` payload with a
  `0xffff` sentinel for lengths >= 65535 (length stored at `ptr - 8`).
  Containers add a third word with the key byte delta and first-child tag and
  a fourth word with the precomputed first-child value handle (0 when empty);
  container handles end in 14 (array) or 15 (object), and the exported and
  inline fast paths use those low bits to address the record payload without
  re-masking every call. A per-document 8 KiB lookup table (128 slots x 2
  entries x 32 B) caches object and array results: short object keys (<= 8
  bytes) compare the object handle, 64-bit key fingerprint and length; keys
  of 9..16 bytes compare the record tag, length and a 128-bit fingerprint;
  longer keys store the length and a 64-bit first/last fingerprint and verify
  the stored key bytes on a match. Array entries store the record address and
  index; `arr_get(0)` reads the first-child handle directly. The header inline
  path and exported helpers read and populate the same table with matching
  semantics.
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
- **Exported symbols.** Only the functions listed above are exported:

  ```text
  anjson_parse            anjson_free
  anjson_type             anjson_path_type
  anjson_path_len         anjson_path_u64
  anjson_path_i64         anjson_path_f64
  anjson_path_bool        anjson_path_string
  anjson_validate         anjson_minify

  anjson_doc_root         anjson_val_type
  anjson_val_is_null      anjson_obj_len
  anjson_obj_get          anjson_obj_getn
  anjson_arr_len          anjson_arr_get
  anjson_arr_get_first    anjson_arr_get_last
  anjson_str_len          anjson_str_data
  anjson_str_copy         anjson_val_i64
  anjson_val_u64          anjson_val_f64
  anjson_val_bool         anjson_val_raw
  anjson_obj_iter_init    anjson_obj_iter_has_next
  anjson_obj_iter_next    anjson_obj_iter_key
  anjson_obj_iter_next_kv anjson_obj_iter_free
  anjson_arr_iter_init    anjson_arr_iter_has_next
  anjson_arr_iter_next    anjson_arr_iter_next_info
  anjson_arr_iter_free    anjson_obj_iter_init_unchecked
  anjson_arr_iter_init_unchecked anjson_ptr_get
  anjson__ensure_proxies_for anjson__val_key anjson__iter_key_escaped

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
- The library exposes byte-buffer strings, scalar lookups, read-only DOM
  access/iteration and RFC 6901 pointer resolution, the compact streaming
  builder/writer, and validation/minify entry points. There is no streaming
  parser, mutable DOM, deep-copy/equality helper, `add_json_from_doc` helper
  or callback interface in the C ABI yet. Builder serialization is compact
  only and rejects non-finite doubles. Deep copy/equality are documented as
  not covered in this read-only API.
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
