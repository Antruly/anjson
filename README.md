<div align="center">

# anjson

### A pure AnLang JSON validator, SIMD DOM parser and writer.

**Strict RFC 8259 validation, zero-copy iterative DOM queries, RFC 6901 JSON Pointer helpers, and compact writers — implemented in AnLang with no C dependencies.**

[![MIT license](https://img.shields.io/badge/license-MIT-f4c430?style=flat-square)](LICENSE)
[![CI](https://github.com/Antruly/anjson/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Antruly/anjson/actions/workflows/ci.yml)
[![AnLang](https://img.shields.io/badge/AnLang-1-22d3ee?style=flat-square)](https://github.com/Antruly/AnLang)
[![Status](https://img.shields.io/badge/status-pre--1.0%20%C2%B7%20in%20development-orange?style=flat-square)](#status)

**English** · [简体中文](README.zh-CN.md)

[Overview](#overview) · [Quick start](#quick-start) · [API](#api) · [Benchmarks](#benchmarks) · [Documentation](#documentation)

</div>

> [!NOTE]
> anjson is the standalone source of truth for the JSON DOM, validator and
> writer consumed by the AnLang standard library. The AnLang standard library
> vendors `src/anjson.anl` under `lib/vendor/anjson/` and exposes it through
> `std.json` with the same function signatures. anjson is a library, not a
> transport or schema system: it parses, validates, queries, escapes and formats
> JSON values.

![anjson](https://img.shields.io/badge/anjson-JSON%20DOM%20%2B%20validator-0b7285?style=flat-square)

## Overview

anjson implements a complete strict JSON pipeline in a single dependency-free
AnLang module (`src/anjson.anl`):

- **Strict validation.** Single-pass iterative validator with no recursion limit:
  UTF-8 validation, `\uXXXX` and surrogate-pair checks, control-byte rejection,
  number grammar and range checks (`1e999`, `NaN`, leading zeros, etc.).
- **DOM parsing.** `parse_result` builds a compact arena of 4×u32 nodes with a
  12×u32 handle header, pinned zero-copy input strings, on-demand scratch
  decoding for escaped strings, and a per-handle 8-slot path cache. It supports
  arbitrary nesting depth and reuses handle storage across parse/free cycles.
- **SIMD scanning.** 16-byte `simd.*` blocks classify string specials, escapes,
  quotes and control bytes; scalar paths cover tails and short inputs.
- **Type-safe queries.** `path_type`, `path_len` and `path_u64/i64/f64/bool/string`
  traverse `/`-separated paths with explicit fallbacks; `value_type` reports the
  root type.
- **Writer and formatter.** `escape`, `quote`, `unescape_or`, `minify_or` and
  `pretty_or` use compact `bytes.*` buffers and SIMD chunk scans; `minify_or`
  returns whitespace-free input unchanged.
- **Read modes (C ABI).** `anjson_parse_ex` supports yyjson-compatible read
  flags bits 0..14 (INSITU, STOP_WHEN_DONE, trailing commas, comments,
  inf/nan, NUMBER_AS_RAW, invalid unicode, BIGNUM_AS_RAW, BOM, extended
  numbers/escapes/whitespace, single-quoted strings, unquoted keys,
  unescaped control and composite JSON5 flags);
  `anjson_parse_insitu` parses mutable input in place with NUL-terminated
  strings/unescaping matching yyjson INSITU; `anjson_pool_init/parse/reset/
  free/used` use a caller-provided fixed arena with O(1) free; `anjson_path_raw`
  reads raw number tokens. See [`docs/C_API.md`](docs/C_API.md). Mutable DOM,
  DOM writers and allocator callbacks are not implemented.
- **Native C JSON builder/writer.** `src/builder.anl` adds a streaming compact
  JSON builder (`anjson_builder_*` in the C ABI): objects/arrays, escaped
  keys/strings (embedded NUL, `\u00XX`/short escapes), full 64-bit integers,
  yyjson-compatible finite float formatting, sticky state errors, reusable
  reset buffer and zero-copy `data()`/`len()` or `write_into()` output. See
  [`docs/JSON_BUILDER.md`](docs/JSON_BUILDER.md).
- **Parsed-DOM and mutable writers.** `src/writer.anl`, `src/mutable.anl` and
  the C ABI expose `anjson_doc_write` (parsed DOM to JSON with yyjson 0.13.0
  flags: compact, pretty 2/4 spaces/tabs, escape unicode/slashes, lowercase hex,
  trailing newline, inf/nan handling) and a mutable DOM (`anjson_mut_*`:
  objects/arrays, constructors, lookup/put/add/remove/insert/set, deep copy,
  `anjson_mut_parse` and `anjson_mut_write`). Mutable nodes use compact
  80-byte records with six inline child slots and a shared parse-input arena
  for unescaped strings; mutable string output scans in SIMD chunks. Byte
  parity with `yyjson_write` / `yyjson_mut_write` is checked on the standard
  and evidence corpora, random decimals and float boundaries; see
  [`docs/C_API.md`](docs/C_API.md).
- **JSON Pointer.** `pointer_escape`, `pointer_unescape_or` and
  `pointer_join_or` implement RFC 6901 token handling with strict fallback
  semantics. The C ABI adds read-only DOM access (`anjson_doc_root`,
  `anjson_obj_getn`, `anjson_arr_get`, typed getters, string copy),
  stack-based object/array iterators and RFC 6901 `anjson_ptr_get` with
  per-document pointer and lookup caches; see
  [`docs/C_API.md`](docs/C_API.md).
- **Semantic parity gate.** `tests/json_native_parity.py` compares the compiled
  native binary against the reference interpreter byte-for-byte on 113 cases,
  deep nesting (2000 and 10000 levels), and 1000 parse/free reuses with ASan
  leak checks.

## Quick start

Requirements: the AnLang toolchain (`anlangc` plus standard library). The
Makefile defaults to a local workspace snapshot and can be overridden:

```sh
make check                 # static check of the library, C ABI wrapper and harnesses
make build                 # build the smoke program
make lib                   # build the C ABI shared library (build/libanjson.so)
make capi-test             # run the C ABI ctypes and C11 smoke tests
make builder-test          # run the JSON builder ctypes and C11 smoke tests
make doc-writer-test       # run parsed-DOM writer ctypes/C11 smoke + corpus parity
make mutable-test          # run mutable DOM ctypes/C11 smoke tests
make mutable-diff-test     # run mutable DOM differential output test vs yyjson
make read-modes-test       # run INSITU/pool/flags ctypes and C11 smoke tests
make yyjson-compat         # build the yyjson-compatible subset (build/libanjson_yyjson.so)
make yyjson-compat-test    # run the yyjson-compat C11 smoke test and symbol check
make test                  # check/build + parity (113 cases) + smoke + C API/builder/writer/mutable/read-modes/JSONTestSuite/fuzz tests
make bench                 # DOM/validation/query/writer benchmarks (yyjson optional)
make bench-cabi            # C ABI / FFI overhead benchmark (rebuilds lib; not in CI)
make bench-json-builder    # HttpArena /json builder benchmark vs yyjson (docs/JSON_BUILDER.md)
make bench-yyjson-compat   # same C program vs reference yyjson (needs yyjson source)
make bench-corpora         # standard corpora + fairness matrix (docs/VALIDATION.md)
make json-testsuite-test   # JSONTestSuite 318 files + deep nesting (optional suite data)
make fuzz-json             # differential fuzz smoke (optional; ASan needs relaxed ulimit -v)
```

Toolchain overrides:

```make
ANLANGC ?= /home/zwy/projects/anjson-refs/toolchain/anlangc
ANLANG_STD ?= /home/zwy/projects/anjson-refs/toolchain/std
CC ?= clang
JSON_LIBS_DIR ?= /home/zwy/projects/anjson-refs
```

The toolchain directory must contain `anlangc`, `std/`, and (for native builds
that use `str.parse_f64_or`) `libanlangrt.a` next to `anlangc`.

Minimal program:

```anl
(anl 1
  (module example)
  (import "../src/anjson.anl"
    (only parse_result free_handle path_u64 path_string valid quote))
  (fn main (params) (ret u32) (effects io alloc)
    (let doc (call parse_result "{\"a\":42,\"b\":\"hi\"}"))
    (let h (match doc (ok d) d (err o) (const i64 0)))
    (println (call path_u64 h "a" (const u64 0)))
    (println (call path_string h "b" "none"))
    (println (call quote "a\"b"))
    (call free_handle h)
    (return (const u32 0))))
```

## API

`src/anjson.anl` declares `(module anjson)`. The primary API:

- **Writer/validator:** `escape`, `quote`, `unescape_or`, `u64_literal`,
  `i64_literal`, `bool_literal`, `null_literal`, `validate`, `valid`,
  `minify_or`, `pretty_or`.
- **DOM:** `parse_result -> doc_result`, `free_handle`, `value_type`,
  `path_type`, `path_len`, `path_u64/i64/f64/bool/string`, plus the node-level
  `node_*` accessors used by the yyjson-compatible C subset.
- **JSON Pointer (RFC 6901):** `pointer_escape`, `pointer_unescape_or`,
  `pointer_join_or`.

`doc_result` is an enum with `ok(handle i64)` and `err(offset i64)` variants.
All 90 declarations exported by the original `std.json` module are retained
with identical names and signatures; see [`docs/API.md`](docs/API.md) for the
full export list and semantics, and `tests/` for executable examples.

## C ABI / calling from other languages

`make lib` builds `build/libanjson.so` with `anlangc build --shared`. The
wrapper in `src/capi.anl` (`(module anjson.capi)`) exports 139 public C symbols
(parse/query/read-mode/validate/minify, builder, writer, mutable DOM, DOM
access/iterator and pointer; three internal `anjson__*` helpers are also
exported for the inline fast paths) declared in
[`include/anjson.h`](include/anjson.h); the full reference is in
[`docs/C_API.md`](docs/C_API.md) and the builder/HttpArena benchmark is in
[`docs/JSON_BUILDER.md`](docs/JSON_BUILDER.md). The toolchain must include `build --shared`
and the raw-memory bridge primitives (`bytes.new_from_raw`,
`bytes.copy_to_raw`, `bytes.append_raw`), currently provided by the AnLang
`feat/c-abi-shared` branch.

```sh
make lib
cc -std=c11 -O2 -Iinclude app.c -Lbuild -lanjson -Wl,-rpath,'$ORIGIN' -o app
./app
make capi-test
```

Minimal C:

```c
#include "anjson.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *json = "{\"a\":42,\"b\":\"hi\"}";
    size_t err = 0;
    int64_t doc = anjson_parse((const uint8_t *)json, strlen(json), &err);
    if (doc <= 0) return 1;
    printf("a=%llu\n", (unsigned long long)anjson_path_u64(
        doc, (const uint8_t *)"a", 1, 0));
    uint8_t buf[16];
    size_t n = 0;
    if (anjson_path_string(doc, (const uint8_t *)"b", 1, buf, sizeof(buf), &n) == ANJSON_OK)
        printf("b=%.*s\n", (int)n, (char *)buf);
    anjson_free(doc);
    return 0;
}
```

Minimal Python `ctypes`:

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

data = b'{"a":42,"b":"hi\n"}'
err = ctypes.c_size_t(0)
doc = lib.anjson_parse(data, len(data), ctypes.byref(err))
assert doc > 0 and err.value == 0
out = (ctypes.c_ubyte * 16)()
n = ctypes.c_size_t(0)
assert lib.anjson_path_string(doc, b"b", 1, out, 16, ctypes.byref(n)) == 0
assert bytes(out[:n.value]) == b"hi\n"
lib.anjson_free(doc)
```

Ownership and buffer semantics: `anjson_parse` returns an opaque handle (`> 0`)
that owns the DOM and a private copy of the input; release it once with
`anjson_free` (`<= 0` is a no-op). Input buffers are copied and may be reused
immediately. `anjson_path_string` and `anjson_minify` write into caller buffers:
on success `*out_len` is the byte length excluding an optional trailing NUL,
which is written only when `out != NULL` and `cap >= len + 1`;
`ANJSON_ERR_BUFFER_TOO_SMALL` (-5) leaves `out` untouched and sets `*out_len`
to the required length; `out == NULL, cap == 0` is a size query. The native
builder (`anjson_builder_new`/`reset`/`free`, `begin_object`/`end_object`,
`begin_array`/`end_array`, `key`, `add_null/bool/i64/u64/f64/string`, combined
`key_*` helpers, `data`/`len`/`complete`/`error`/`write_into`) appends compact
JSON into a reusable buffer; builder errors are sticky until reset and NaN or
Infinity doubles return `ANJSON_ERR_NONFINITE` (-7).

Limitations: AnLang `string` values cannot appear in `(export c)` signatures,
so all strings cross as `(pointer, length)` byte buffers; handles are
single-threaded objects and the runtime has no internal lock, so synchronize
external calls if using multiple threads; current output is Linux ELF x86-64.
The full API table, error/type codes and examples are in
[`docs/C_API.md`](docs/C_API.md).

### yyjson-compatible subset

[`compat/yyjson/yyjson.h`](compat/yyjson/yyjson.h) plus
`build/libanjson_yyjson.so` (`make yyjson-compat`) provide a source-level
read/query subset of yyjson 0.13.0: 33 exported C symbols (`yyjson_read` with
`YYJSON_READ_NOFLAG`, document/root, object/array lookup and sizes, type
predicates, scalar getters, string equality). `yyjson_doc`/`yyjson_val` are
opaque; non-zero read flags, iterators, mutable/writer/Pointer APIs, allocator
hooks and direct struct-field access are not supported in v0. `yyjson_get_str`
lazily caches a NUL-terminated copy per value and node pointers are
document-owned proxies. The native `anjson.h` API additionally provides DOM
access/iteration and RFC 6901 JSON Pointer resolution.

```sh
make yyjson-compat-test
cc -std=c11 -O2 -Icompat/yyjson app.c -Lbuild -lanjson_yyjson \
   -Wl,-rpath,'$ORIGIN' -lm -o app
make bench-yyjson-compat
```

The same subset-only C program (`tests/bench/cabi/yyjson_compat_query.c`) is
compiled against reference yyjson and the compat library; checksums are
identical and the recorded 3-pass x 5-round run (`taskset -c 0`, host load
`[4.97, 4.59, 4.55]`/`[5.13, 4.64, 4.57]`) measured:

| Workload | yyjson min / med ns/op | compat min / med ns/op | compat / yyjson (med) |
| --- | ---: | ---: | ---: |
| W1 34KB parse + query | 34917.5 / 35987.0 | 30118.5 / 30288.0 | 0.842x |
| W2 5MB parse + traverse/query | 2861553.1 / 2936532.9 | 1567973.6 / 1594206.4 | 0.543x |

The compat library was faster on this run, but this is not a pure parser
comparison (different DOM/query implementations, compat built with the default
baseline profile, background load). See
[`docs/YYJSON_COMPAT.md`](docs/YYJSON_COMPAT.md) and
[`compat/yyjson/README.md`](compat/yyjson/README.md) for the supported subset,
known differences, attribution and limitations.

## Benchmarks

Measured on Linux x86_64 (Intel Core Ultra 5 125H, clang 18.1.3, CPU pinned
with `taskset -c 0`), 34,297-byte nested document and 5,000,000-byte mixed
document; three complete passes of five rounds each, reporting min / median
of the per-pass medians. Main profile: `anlangc build --cpu native` (AVX2)
against C yyjson `clang -O3 -march=native`; baseline profile: default
`anlangc build` against `clang -O2`:

| Workload | Profile | anjson min / med µs | C control min / med µs | Advantage (median) | C/anjson |
| --- | --- | ---: | ---: | ---: | ---: |
| 34KB DOM parse+free+queries | native | 19.2 / 21.9 | 28.1 / 32.5 | **+32.5%** | 1.48x |
| 34KB DOM parse+free+queries | baseline | 20.6 / 23.4 | 28.6 / 33.0 | +29.3% | 1.41x |
| 5MB DOM parse+free+queries | native | 727.4 / 740.8 | 2533.4 / 2641.2 | **+72.0%** | 3.57x |
| 5MB DOM parse+free+queries | baseline | 760.8 / 789.1 | 2496.6 / 2582.6 | +69.5% | 3.27x |
| 34KB validation | native | 80.8 / 90.6 | 61.8 / 62.1 (hand C) | -45.8% (paired -30.8%) | 0.69x |
| 5MB validation | native | 880.2 / 925.9 | 5217.1 / 5411.0 (hand C) | **+82.9%** | 5.84x |

| Dimension | anjson native min / med | C native min / med | C/anjson | anjson baseline min / med | C baseline min / med | Baseline C/anjson |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Path queries (6 mixed) | 107.8 / 110.0 ns/mix | 304.5 / 306.4 ns/mix | 2.78x | 104.7 / 105.0 ns/mix | 315.6 / 315.7 ns/mix | 3.01x |
| `minify_or` | 21.3 / 22.2 µs/op | 141.5 / 147.4 µs/op | 6.64x | 23.0 / 23.8 µs/op | 127.2 / 127.9 µs/op | 5.38x |
| `pretty_or(indent=2)` | 116.5 / 120.7 µs/op | 216.2 / 218.2 µs/op | 1.81x | 116.8 / 121.3 µs/op | 203.3 / 213.1 µs/op | 1.76x |
| `escape` | 47.4 / 47.6 µs/op | 89.1 / 91.6 µs/op | 1.92x | 50.0 / 51.6 µs/op | 80.1 / 80.1 µs/op | 1.55x |
| `quote` | 49.4 / 50.0 µs/op | 91.4 / 92.8 µs/op | 1.86x | 51.7 / 52.4 µs/op | 84.2 / 84.2 µs/op | 1.61x |
| `unescape_or` | 45.8 / 46.3 µs/op | 64.2 / 66.4 µs/op | 1.44x | 44.1 / 45.2 µs/op | 59.8 / 68.7 µs/op | 1.52x |
| Peak RSS 34KB | 1548 KB | 1804 KB | lower | 1548 KB | — | lower |
| Peak RSS 5MB | 7112 KB | 11696 KB | lower | 7112 KB | — | lower |

All eight performance dimensions are **≥30% ahead of their C controls in the
main native profile** (lowest `unescape_or` +30.3% median, paired pass spread
+31.2%/+30.3%/+26.3%), and peak RSS is lower than C. The 34KB dense parse
target is met at **+32.5%** native (paired per-pass median +32.0%). The
baseline profile reaches +29.3% on 34KB (host-load sensitive; paired median
+27.9%) and ≥30% on the other seven dimensions. The measurement host has
background load, so absolute times drift between passes; see
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) for all three-pass values, paired
passes, callgrind Ir/branch evidence (+31.5% fewer simulated branch
mispredicts; Ir nearly flat at 251,720 vs 252,648 per parse) and remaining
bottlenecks.

The yyjson C control is built only when an external yyjson source tree is
provided via `JSON_LIBS_DIR` (see [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md));
it is not distributed in this repository. Without it, C columns are reported as
skipped. In the cross-language validation benchmark
(`tests/bench/bench_json.py`, run under the 2 GiB virtual-memory cap), AnLang,
C (clang/gcc), C++ (clang++/g++) and Python passed; Rust failed while linking
under the cap (it passed in earlier uncapped runs), and Go was skipped because
the Go toolchain is not installed.

The standard-corpus benchmark (`make bench-corpora`) adds twitter.json,
citm_catalog.json and canada.json alongside the 34KB/5MB fixtures, with
parse/free split timings, random access, stringify, peak RSS and a fairness
matrix (anjson C API baseline/native, AnLang direct, yyjson native/LTO/INSITU/
pool). Its full results and limitations are in
[`docs/VALIDATION.md`](docs/VALIDATION.md). Latest recorded run (3 passes x 5
rounds, host load ~6.1-6.6), median ratios vs yyjson native / LTO:

| Corpus | C API parse native / LTO | C API query native / LTO | C API parse+query+free native |
| --- | ---: | ---: | ---: |
| twitter | 0.756x / 0.768x | 0.522x / 0.549x | 0.716x |
| citm | 0.617x / 0.684x | 0.581x / 0.707x | 0.573x |
| canada | 0.676x / 0.750x | 0.244x / 0.256x | 0.680x |
| 34k | 0.728x / 0.848x | 0.518x / 0.518x | 0.730x |
| 5m | 0.452x / 0.457x | 0.363x / 0.316x | 0.445x |

Every standard-corpus C API parse and query ratio vs yyjson native is
<=0.769x (parse+free is slightly lower still). Against yyjson -flto the only
parse ratio above 0.769x is the 34KB fixture at 0.848x (still about 15%
ahead); 5MB is 0.452x. See VALIDATION.md for parse+free, AnLang direct,
INSITU/pool, RSS, checksums and caveats.

The C ABI DOM access/iteration/JSON Pointer benchmark (`make bench-dom-access`,
12 manifest corpora, 48 cells: pointer get, object/array traversal, typed
access) records **46/48 cells <=0.769x** of yyjson in the latest 3x15 run
(host load `[6.63, 6.74, 6.92]` to `[6.67, 6.71, 6.89]`, pinned to one P-core); failed cells and real ratios are listed in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

## Status

Pre-1.0 and under active development. All suites pass on Linux x86_64 with the
pinned AnLang toolchain snapshot: 113-case native/interpreter parity
(`deep=2000/10000`, `reuse=1000`, ASan leak checks), smoke suites for escaping,
query paths, writers, unescaping and JSON Pointer, the C ABI ctypes/C11 smoke
tests (`make capi-test`, inline and `ANJSON_NO_FAST_INLINE` ABI-only C11 builds), the JSON builder ctypes/C11 smoke tests (`make builder-test`), parsed-DOM writer ctypes/C11 smoke and 42 corpus parity comparisons (`make doc-writer-test`), mutable DOM ctypes/C11 smoke and C11 yyjson_mut differential checks (`make mutable-test`, `make mutable-diff-test`), INSITU/pool/flags ctypes+C11 tests (`make read-modes-test`), DOM-access/JSON-Pointer yyjson parity (`make dom-access-parity`, 234 paths: 195 corpus + 39 edge), the yyjson-compat C11 smoke test
(`make yyjson-compat-test`), JSONTestSuite conformance (318 files: 95 `y_`, 188
`n_`, 35 `i_`; all `y_`/`n_` pass, 318/318 native AnLang consistency, 0 `i_`
differences vs yyjson default in the recorded run), deep nesting 10k/100k
arrays and objects, differential fuzz (2000 cases, seed 20261221, plus a
200-case ASan batch; 0 crashes/consistency/free failures), a 3,240-pair
yyjson flag differential (0 acceptance/value differences across bits 0..14),
and the benchmark harnesses including `make bench-corpora`.  The latest
12-corpus real read/query evidence round (3 passes x 15 rounds, host load
~10.3-11.3) is recorded in [`docs/EVIDENCE.md`](docs/EVIDENCE.md) section 12:
8/12 corpora meet all four C API native read/query metrics at <=0.769x of
yyjson native; the remaining rows (citm/github_openapi query,
natural_earth_places and vega_flights parse) are reported as measured.
The latest INSITU/pool evidence round raw data is
`results/evidence_insitu_pool_opt3.json/.csv` (EVIDENCE §16; 3 passes x 15
rounds): on the 12 representative corpora 0/12 pass all five insitu and 0/12
all five pool <=0.769x ratios (partial passes 14/60 and 16/60); parse and
pipeline ratios remain unmet. In the saved same-session probes 5MB peak RSS is
native 12184 KB <= yyjson-default 12188 KB and insitu 11888 <= yyjson-insitu
12168 KB, while pool 12140 vs yyjson-pool 11848 KB misses in that rerun
(earlier probe 11836 vs 12004 KB; variance noted). Isolated 34KB native free
minimum was 44 ns in the saved CPU2 rerun (37 ns in an earlier probe; range
37-61 ns under load) vs the 45.9 ns target; pool free is O(1) ~20-31 ns.
EVIDENCE §15 keeps the cached-window round; §13/§14 hold the baseline and
follow-up INSITU/pool rounds.
Known limitations and missing compiler primitives are discussed in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) and
[`docs/VALIDATION.md`](docs/VALIDATION.md).

## Documentation

- [`docs/API.md`](docs/API.md) — API reference and full export list.
- [`docs/C_API.md`](docs/C_API.md) — C ABI header, error codes, ownership and
  C/Python examples.
- [`docs/JSON_BUILDER.md`](docs/JSON_BUILDER.md) — native JSON builder/writer
  API, formatting rules, limitations and HttpArena `/json` benchmark.
- [`docs/YYJSON_COMPAT.md`](docs/YYJSON_COMPAT.md) — yyjson-compatible API
  subset, differences, attribution and benchmark.
- [`compat/yyjson/README.md`](compat/yyjson/README.md) — compat header/library
  usage and supported subset.
- [`docs/EVIDENCE.md`](docs/EVIDENCE.md) — third-party corpus manifest,
  evidence harness, baseline results and writer/mutable evidence.
- [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) — benchmark inputs, protocol, raw
  results and C-control setup.
- [`docs/VALIDATION.md`](docs/VALIDATION.md) — standard-corpus fairness
  benchmark, JSONTestSuite/deep-nesting results, fuzz methodology and
  limitations.
- [`CONTRIBUTING.md`](CONTRIBUTING.md), [`GOVERNANCE.md`](GOVERNANCE.md),
  [`SECURITY.md`](SECURITY.md), [`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md),
  [`DISCLAIMER.md`](DISCLAIMER.md), [`AGENTS.md`](AGENTS.md),
  [`CHANGELOG.md`](CHANGELOG.md),
  [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

## License

[MIT](LICENSE) © 2026 zhuweiye. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md): yyjson is used only as an
external development comparison reference; the yyjson-compatible subset is an
independent implementation and yyjson source is not distributed in this
repository.
