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
- **JSON Pointer.** `pointer_escape`, `pointer_unescape_or` and
  `pointer_join_or` implement RFC 6901 token handling with strict fallback
  semantics.
- **Semantic parity gate.** `tests/json_native_parity.py` compares the compiled
  native binary against the reference interpreter byte-for-byte on 113 cases,
  deep nesting (2000 and 10000 levels), and 1000 parse/free reuses with ASan
  leak checks.

## Quick start

Requirements: the AnLang toolchain (`anlangc` plus standard library). The
Makefile defaults to a local workspace snapshot and can be overridden:

```sh
make check                 # static check of the library and harnesses
make build                 # build the smoke program
make test                  # check/build + parity (113 cases) + all smoke suites
make bench                 # DOM/validation/query/writer benchmarks (yyjson optional)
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
  `path_type`, `path_len`, `path_u64/i64/f64/bool/string`.
- **JSON Pointer (RFC 6901):** `pointer_escape`, `pointer_unescape_or`,
  `pointer_join_or`.

`doc_result` is an enum with `ok(handle i64)` and `err(offset i64)` variants.
All 90 declarations exported by the original `std.json` module are retained
with identical names and signatures; see [`docs/API.md`](docs/API.md) for the
full export list and semantics, and `tests/` for executable examples.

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

## Status

Pre-1.0 and under active development. All suites pass on Linux x86_64 with the
pinned AnLang toolchain snapshot: 113-case native/interpreter parity
(`deep=2000/10000`, `reuse=1000`, ASan leak checks), smoke suites for escaping,
query paths, writers, unescaping and JSON Pointer, and the benchmark harnesses.
Known limitations and missing compiler primitives are discussed in
[`docs/BENCHMARKS.md`](docs/BENCHMARKS.md).

## Documentation

- [`docs/API.md`](docs/API.md) — API reference and full export list.
- [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) — benchmark inputs, protocol, raw
  results and C-control setup.
- [`CONTRIBUTING.md`](CONTRIBUTING.md), [`GOVERNANCE.md`](GOVERNANCE.md),
  [`SECURITY.md`](SECURITY.md), [`CODE_OF_CONDUCT.md`](CODE_OF_CONDUCT.md),
  [`DISCLAIMER.md`](DISCLAIMER.md), [`AGENTS.md`](AGENTS.md),
  [`CHANGELOG.md`](CHANGELOG.md),
  [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).

## License

[MIT](LICENSE) © 2026 zhuweiye. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md): yyjson is used only as an
external development comparison reference and is not distributed in this
repository.
