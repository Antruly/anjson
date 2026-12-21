# Native JSON Builder/Writer C API and HttpArena `/json` Benchmark

anjson provides a compact, allocation-light **JSON builder/writer** in the
native C ABI (`build/libanjson.so`). The implementation lives in
`src/builder.anl` (`(module anjson.builder)`) and its exported C entry points
are wrapped in `src/capi.anl`; declarations are in
[`include/anjson.h`](../include/anjson.h). Unlike the DOM reader, the builder
writes JSON bytes directly; it never allocates a per-value tree.

It is designed for workloads such as libuvcpp's HttpArena `/json` handler
(`build_json`), which rebuilds a catalog response from fixed dataset items on
every request.

## Build, link and test

```sh
make lib              # builds build/libanjson.so (includes src/builder.anl)
make builder-test     # tests/builder_smoke.py + tests/builder_c_smoke.c
make test             # check + build + parity + smoke + capi-test + builder-test
make bench-json-builder   # tests/bench/bench_json_builder.py
```

`make builder-test` prints `builder_smoke: 789 checks ok` and
`builder_c_smoke: 64 checks ok`.

Link from C with the same flags as the reader API:

```sh
cc -std=c11 -O2 -Iinclude app.c -Lbuild -lanjson -Wl,-rpath,'$ORIGIN' -lm -o app
```

## Handle and ownership

```c
typedef int64_t anjson_builder;
```

`anjson_builder_new()` returns a positive opaque handle, or `0` on allocation
failure. Internally the handle value is the raw address of a 160-byte metadata
block owned by a `bytes` allocation (the owner handle is kept in the metadata
for cleanup). The metadata caches the output and container-stack `bytes`
handles, the output data pointer/length/capacity, the stack pointer/used/capacity,
the current top-frame kind/pending-key state/count, root state, sticky error and
a 16-byte scratch header used to view caller-supplied `(pointer, length)` bytes
as a zero-copy AnLang string. `anjson_builder_free(b)` releases the output,
stack and owner buffers; it is a no-op for `b <= 0`. A builder is
single-threaded, like a document handle, and the underlying AnLang runtime
still requires external synchronization when multiple threads call the library
concurrently.

`anjson_builder_reset(b)` truncates the output to length 0, resets the
container stack/depth and clears the sticky error while keeping the allocated
output and stack buffers for reuse. The benchmark loop calls reset on every
request and does not reallocate after warmup. The hot path updates only the
cached metadata length; the underlying `bytes` header length is synchronized
lazily before buffer growth or `write_into()`.

## Status codes

All builder operations returning `int64_t` return `ANJSON_OK` (0) on success or
a negative code:

| Code | Meaning |
| ---: | --- |
| `ANJSON_ERR_INVALID_ARGUMENT` (`-1`) | invalid builder handle, `NULL` pointer with non-zero length, or a length beyond the supported limit; state is unchanged and the error is not sticky |
| `ANJSON_ERR_NO_MEMORY` (`-2`) | allocation failure; sticky |
| `ANJSON_ERR_STATE` (`-6`) | structural error: key outside an object, missing key before an object value, duplicate key, mismatched/unclosed container, value after the root, or reading an incomplete builder with `write_into`; sticky |
| `ANJSON_ERR_NONFINITE` (`-7`) | `add_f64` / `key_f64` received NaN or +/-Infinity; sticky |

Once a sticky error is set, subsequent mutating calls return the same code
without changing output; `anjson_builder_reset()` recovers the builder.
`anjson_builder_free()` is always safe after any error.

## API

Basic streaming calls:

| Function | Description |
| --- | --- |
| `int64_t anjson_builder_new(void)` | create a builder, or `0` on OOM |
| `void anjson_builder_free(int64_t b)` | free builder and buffers |
| `int64_t anjson_builder_reset(int64_t b)` | reset state/output length, keep buffers |
| `int64_t anjson_builder_reserve(int64_t b, size_t cap)` | reserve output capacity |
| `int64_t anjson_builder_begin_object(int64_t b)` | append `{` and open object |
| `int64_t anjson_builder_end_object(int64_t b)` | close innermost object |
| `int64_t anjson_builder_begin_array(int64_t b)` | append `[` and open array |
| `int64_t anjson_builder_end_array(int64_t b)` | close innermost array |
| `int64_t anjson_builder_key(int64_t b, const uint8_t *key, size_t len)` | append escaped key + `:` |
| `int64_t anjson_builder_add_null(int64_t b)` | append `null` |
| `int64_t anjson_builder_add_bool(int64_t b, bool v)` | append `true`/`false` |
| `int64_t anjson_builder_add_i64(int64_t b, int64_t v)` | append signed 64-bit decimal |
| `int64_t anjson_builder_add_u64(int64_t b, uint64_t v)` | append unsigned 64-bit decimal |
| `int64_t anjson_builder_add_f64(int64_t b, double v)` | append finite double |
| `int64_t anjson_builder_add_string(int64_t b, const uint8_t *s, size_t len)` | append escaped JSON string |

Combined key + value convenience calls (one C ABI crossing instead of two; all
arguments are validated before any bytes are written):

```c
int64_t anjson_builder_key_null(int64_t b, const uint8_t *key, size_t klen);
int64_t anjson_builder_key_bool(int64_t b, const uint8_t *key, size_t klen, bool v);
int64_t anjson_builder_key_i64(int64_t b, const uint8_t *key, size_t klen, int64_t v);
int64_t anjson_builder_key_u64(int64_t b, const uint8_t *key, size_t klen, uint64_t v);
int64_t anjson_builder_key_f64(int64_t b, const uint8_t *key, size_t klen, double v);
int64_t anjson_builder_key_string(int64_t b, const uint8_t *key, size_t klen,
                                  const uint8_t *s, size_t len);
int64_t anjson_builder_key_begin_object(int64_t b, const uint8_t *key, size_t klen);
int64_t anjson_builder_key_begin_array(int64_t b, const uint8_t *key, size_t klen);
```

Output access:

| Function | Description |
| --- | --- |
| `const uint8_t *anjson_builder_data(int64_t b)` | borrowed pointer to completed JSON bytes, or `NULL` if incomplete/invalid/error |
| `size_t anjson_builder_len(int64_t b)` | completed JSON byte length, or `0` if incomplete/invalid/error |
| `bool anjson_builder_complete(int64_t b)` | whether exactly one root value is finished with no error |
| `int64_t anjson_builder_error(int64_t b)` | sticky error code (`0` none, `-1` invalid handle) |
| `int64_t anjson_builder_write_into(int64_t b, uint8_t *out, size_t cap, size_t *out_len)` | copy completed output with the same two-phase semantics as `anjson_minify` |

`anjson_builder_data()` is valid until the next mutation, reset or free and is
**not** NUL terminated; use `anjson_builder_len()` or `write_into()`.
`write_into()` returns `ANJSON_ERR_STATE` if the builder is incomplete, supports
`out == NULL && cap == 0` as a size query, writes exactly `len` bytes when
`cap == len` without a NUL, and appends a NUL when `cap >= len + 1`.

## Formatting rules

- **Compact output.** No whitespace is added; object key order is insertion
  order and duplicate keys are allowed (as in yyjson mutable objects).
- **Strings/keys.** Length-delimited with embedded NUL support. Escaping matches
  yyjson 0.13.0's default writer: `"` and `\` use `\"`/`\\`; `\b`, `\f`, `\n`,
  `\r`, `\t` use short escapes; other bytes below `0x20` use `\u00XX` with
  uppercase hex. Bytes `>= 0x20` (including `/`, UTF-8 and arbitrary bytes)
  pass through unchanged. UTF-8 is not validated; this matches
  `YYJSON_WRITE_ALLOW_INVALID_UNICODE`, which libuvcpp's writer enables.
- **Integers.** Full `int64_t` and `uint64_t` ranges, including `INT64_MIN` and
  `UINT64_MAX`.
- **Floats.** NaN and +/-Infinity are rejected with `ANJSON_ERR_NONFINITE`.
  Finite doubles follow yyjson/ECMAScript compact notation: shortest
  round-tripping decimal digits, a decimal point on fixed-form integral reals
  (`1.0`, `100.0`), and scientific notation outside `[1e-6, 1e21)` (`1e-7`,
  `1e21`), with no `+` sign or leading zeros in the exponent. Fixed-range
  values use shortest fixed precision; extreme/large values use exact
  base-1e9 decimal conversion and round-trip digit selection. A differential
  comparison against upstream yyjson 0.13.0 covered 20,024 finite doubles
  (the edge values listed in `tests/builder_smoke.py` plus random bit
  patterns) with zero byte differences.
- **Root values.** Any JSON value may be the root (`{}`/`[]`, scalars, nested
  containers). Values after a finished root, keys at the root, object values
  without a key, mismatched closes and early `key()` calls fail with
  `ANJSON_ERR_STATE`.
- **No depth limit** other than memory: the internal frame stack grows by
  doubling and is retained across resets.
- **Implementation fast paths.** Most streaming calls take a call-free fast
  path: aligned raw metadata loads/stores, a cached top frame, combined 8-byte
  stores for key punctuation plus content and for closing punctuation plus the
  value token/digits, a two-digit ASCII table for integers below `10^8`, and a
  16-byte SIMD classification of `"`, `\` and bytes below `0x20` when the
  16-byte window containing the input pointer stays inside one 4 KiB page.
  Inputs with escapes, keys longer than 8 bytes, strings longer than 16 bytes,
  integers outside the inline range (including negative values), insufficient
  output capacity, or stack growth fall back to the general path, which grows
  the buffers and produces the same bytes. Nothing is pre-rendered or cached
  across calls.

## Example

```c
#include "anjson.h"
#include <stdio.h>

int main(void) {
    int64_t b = anjson_builder_new();
    anjson_builder_begin_object(b);
    anjson_builder_key_i64(b, (const uint8_t *)"count", 5, 2);
    anjson_builder_key_begin_array(b, (const uint8_t *)"items", 5);
    for (int i = 0; i < 2; i++) {
        anjson_builder_begin_object(b);
        anjson_builder_key_string(b, (const uint8_t *)"name", 4,
                                  (const uint8_t *)"widget", 6);
        anjson_builder_key_i64(b, (const uint8_t *)"id", 2, i + 1);
        anjson_builder_end_object(b);
    }
    anjson_builder_end_array(b);
    anjson_builder_end_object(b);
    if (anjson_builder_complete(b)) {
        size_t n = anjson_builder_len(b);
        const uint8_t *out = anjson_builder_data(b);
        fwrite(out, 1, n, stdout); /* {"count":2,"items":[...]} */
        fputc('\n', stdout);
    }
    anjson_builder_free(b);
    return 0;
}
```

The same sequence through ctypes is exercised by `tests/builder_smoke.py`.

## HttpArena `/json` same-payload benchmark

`tests/bench/bench_json_builder.py` compiles one C driver
(`tests/bench/json_builder_bench.c`) twice:

- **anjson**: `anjson_parse` + path lookups at startup to read the 50 dataset
  records into C structs, then each timed request calls
  `anjson_builder_reset()` and rebuilds the response with the native builder.
- **yyjson**: upstream yyjson 0.13.0 `yyjson_read` + mutable API
  (`yyjson_mut_doc_new`, `yyjson_mut_obj_add_*`, `yyjson_mut_arr_add_strn`,
  `yyjson_mut_write`) with the default allocator per request.

Both produce the exact libuvcpp `build_json()` shape and key order:
`{"count":N,"items":[{"active":...,"category":...,"id":...,"name":...,
"price":...,"quantity":...,"rating":{"count":...,"score":...},"tags":[...],
"total":price*quantity*m},...]}`. The timed loop only builds and serializes
from the parsed item records; nothing is pre-rendered or cached. Both sides
use combined key/value calls corresponding to yyjson's `yyjson_mut_obj_add_*`.

Method: `taskset -c 0`, 3 alternating passes x 5 timed rounds after 200 warmup
iterations, 2000 iterations per round, min/median ns per full response.
Machine: Intel Core Ultra 5 125H, Linux 6.14, clang 18.1.3. anjson library
built with default `anlangc build --shared` profile; driver `-O3 -march=native`.
Host load average start/end for the recorded post-optimization run:
`[7.07, 7.12, 6.78]` / `[7.28, 7.17, 6.80]`; the measurement host had
background load, so absolute times are higher than in the earlier baseline
run and a few yyjson medians were disturbed by scheduling spikes (both drivers
still ran alternating passes on the same pinned CPU; raw round samples are in
`build/bench_json_builder.json`). Dataset: `/data/dataset.json` from HttpArena
(50 items, 12,482 bytes, sha256 `210c0a3cfc793378...`). The pairs cover
`/json/50?m=1`, the `json-comp` rotation `(25,4)/(40,8)/(50,6)`, the other
`json-gzip`/`json-h2c` request pairs `(1,3)/(5,7)/(10,2)/(15,5)`, and
`json-tls` validation pairs `(7,2)/(23,11)`.

| `(count,m)` | JSON bytes | anjson min / med ns | yyjson min / med ns | anjson / yyjson (min / med) |
| --- | ---: | ---: | ---: | ---: |
| (50,1) | 8357 | 11248 / 13434 | 17896 / 19633 | 0.63x / 0.68x |
| (1,3) | 203 | 167 / 169 | 303 / 321 | 0.55x / 0.53x |
| (5,7) | 888 | 705 / 744 | 1230 / 2782 | 0.57x / 0.27x* |
| (10,2) | 1695 | 1377 / 2878 | 3213 / 4487 | 0.43x / 0.64x |
| (15,5) | 2556 | 2352 / 3754 | 4734 / 6200 | 0.50x / 0.61x |
| (25,4) | 4190 | 5092 / 6208 | 7421 / 9394 | 0.69x / 0.66x |
| (40,8) | 6707 | 8198 / 10032 | 13389 / 15064 | 0.61x / 0.67x |
| (50,6) | 8397 | 9402 / 13524 | 15485 / 18755 | 0.61x / 0.72x* |
| (7,2) | 1200 | 937 / 1922 | 2551 / 3284 | 0.37x / 0.59x |
| (23,11) | 3865 | 4488 / 5626 | 6652 / 8758 | 0.67x / 0.64x |

`*` Some median samples were disturbed by host background load (for example
the `(5,7)` yyjson median is above its min; the min ratio is 0.57x). All
recorded min ratios are 0.37x–0.69x and all median ratios are 0.27x–0.72x.

Before/after comparison against the previous builder implementation (same
benchmark script and method; the two runs took place under different host
background load, so absolute ns differ and the min/median ratios are the
comparable metric):

| `(count,m)` | baseline anjson min / med ns | optimized anjson min / med ns | baseline ratio med | optimized ratio med |
| --- | ---: | ---: | ---: | ---: |
| (50,1) | 16040 / 16839 | 11248 / 13434 | 1.72x | 0.68x |
| (1,3) | 390 / 400 | 167 / 169 | 1.31x | 0.53x |
| (5,7) | 1685 / 1728 | 705 / 744 | 1.37x | 0.27x* |
| (10,2) | 3159 / 3392 | 1377 / 2878 | 1.49x | 0.64x |
| (15,5) | 4899 / 5100 | 2352 / 3754 | 1.02x* | 0.61x |
| (25,4) | 8331 / 8515 | 5092 / 6208 | 1.65x | 0.66x |
| (40,8) | 13288 / 13682 | 8198 / 10032 | 1.62x | 0.67x |
| (50,6) | 16915 / 17738 | 9402 / 13524 | 1.76x | 0.72x |
| (7,2) | 2361 / 2410 | 937 / 1922 | 1.47x | 0.59x |
| (23,11) | 7647 / 8099 | 4488 / 5626 | 1.69x | 0.64x |

Output parity evidence: every pair is byte-for-byte identical between the
anjson and yyjson runs and matches an independent Python construction of the
expected response. `(50,1)` output: 8357 bytes, SHA-256
`2adb97803c59cb89fdea3688407cd02cbb00d0a350cd93045956c80709b93a61`,
FNV-1a-64 `fa19ef0783596c58`. Full SHA-256/FNV values for all pairs are stored
in `build/bench_json_builder.json`.

Callgrind evidence (`valgrind --tool=callgrind` on the `(50,1)` driver with 100
timed iterations + 10 warmup; same driver and iterations before/after): total
I refs fell from `23,062,460` at the baseline commit to `12,336,237` after
this round (-46.5%). The remaining builder self-cost is dominated by
`anjson_builder_key_i64` (30.8%), `key_string` (13.6%), `add_string` (10.4%),
`key_begin_array`/`key_begin_object`/`key_bool` (~4% each) and begin/end
container calls (~3%); the driver's own `bench_build` loop is 7.4%.

Result: after the optimization round anjson's builder/writer is **faster than
yyjson's inline mutable API** on every recorded pair (min ratio 0.37x–0.69x;
median ratio 0.27x–0.72x including host-noise spikes), meeting the
`<= 0.769x` target while keeping byte-identical output and compact formatting.
The remaining per-call cost is the C ABI boundary plus validation/state and
key/string scanning; generic escape/grow paths remain out of line. The
benchmark still measures only build-and-serialize from parsed item records;
nothing is pre-rendered or cached across requests.

## Limitations

- `add_json_from_doc` / copying a DOM subtree in one call is not implemented;
  callers add values field by field (or use the combined `key_*` helpers).
- Serialization is always compact; pretty/indent options and non-default write
  flags (sort keys, escape unicode/slashes, round markers, NaN as null) are not
  part of this v0 builder API.
- Invalid UTF-8 bytes are passed through without validation; NaN/Infinity
  doubles are rejected rather than emitted as `null` or tokens.
- The builder handle uses the same AnLang runtime allocation state as the rest
  of the library, so concurrent calls from multiple threads need external
  synchronization.
- Only Linux ELF x86-64 is built by the current shared-library pipeline.
- The SIMD fast path reads 16 bytes only when the input pointer's offset in its
  4 KiB page is at most 4080, so it never crosses a page boundary; pointers
  near a page end use the in-bounds scalar path. This assumes the x86-64 Linux
  4 KiB page granularity.
- Inputs that need escaping, long keys/strings, large/negative integers,
  buffer growth or stack growth take the generic path; benchmark payloads use
  the inline fast path.
