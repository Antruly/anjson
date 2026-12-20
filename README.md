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

Measured on Linux x86_64 (Intel Core Ultra 5 125H, clang 18.1.3, `anlangc
build` at clang `-O2`, CPU pinned with `taskset -c 0`), 34,297-byte nested
document and 5,000,000-byte mixed document, median of three 5-round passes,
min/median µs per parse including `parse_result + free_handle + /count +
/items` length:

| Workload | anjson native min / med µs | C yyjson min / med µs | native vs C (median) |
| --- | ---: | ---: | ---: |
| 34KB DOM parse | 30.3 / 30.4 | 33.1 / 33.5 | **+9.3%** |
| 5MB DOM parse | 834.6 / 853.7 | 2792.7 / 2844.6 | **+70.0%** |
| 34KB validation | 89.4 / 90.2 | 70.6 / 71.3 (hand C) | -26.5% |
| 5MB validation | 995.1 / 1006.6 | 5753.8 / 5848.2 (hand C) | **+82.8%** |

| Dimension | anjson native min / med | C control min / med | Ratio (C / anjson med) |
| --- | ---: | ---: | ---: |
| Path queries (6 mixed) | 117.8 / 118.7 ns/mix | 352.2 / 364.5 ns/mix | 3.07x |
| `minify_or` | 33.3 / 33.7 µs/op | 141.4 / 148.7 µs/op | 4.41x |
| `pretty_or(indent=2)` | 139.3 / 140.8 µs/op | 226.1 / 227.8 µs/op | 1.62x |
| `escape` | 49.3 / 51.0 µs/op | 81.5 / 84.1 µs/op | 1.65x |
| `quote` | 53.3 / 53.6 µs/op | 84.0 / 86.5 µs/op | 1.61x |
| `unescape_or` | 43.8 / 45.6 µs/op | 70.1 / 71.9 µs/op | 1.58x |
| Peak RSS 34KB | 1548 KB | 1720 KB | lower |
| Peak RSS 5MB | 7172 KB | 11696 KB | lower |

Seven of the eight performance dimensions are ≥30% ahead of their C controls
and RSS is lower; the 34KB dense parse remains at +9.3% (absolute target
≤19.0 µs / +30% not met; see [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) for the
callgrind Ir breakdown and missing shuffle/arena primitives). The measurement
host has background load, so absolute times drift between passes.

The yyjson C control is built only when an external yyjson source tree is
provided via `JSON_LIBS_DIR` (see [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md));
it is not distributed in this repository. Without it, C columns are reported as
skipped. The cross-language validation benchmark (`tests/bench/bench_json.py`)
passed for AnLang, C (clang/gcc), C++ (clang++/g++), Rust and Python; Go was
skipped on the measurement host because the Go toolchain was not installed.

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
