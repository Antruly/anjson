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
document and 5,000,000-byte mixed document, 5 rounds, min/median µs per parse
including `parse_result + free_handle + /count + /items` length:

| Workload | anjson native min / med µs | C yyjson min / med µs | native vs C (median) |
| --- | ---: | ---: | ---: |
| 34KB DOM parse | 32.1 / 32.4 | 30.4 / 30.8 | -5.2% |
| 5MB DOM parse | 754.4 / 794.2 | 2465.8 / 2527.9 | **+68.6%** |
| 34KB validation | 79.4 / 80.1 | 61.6 / 62.8 (hand C) | -27.5% |
| 5MB validation | 858.2 / 870.4 | 4944.3 / 4951.7 (hand C) | **+82.4%** |

| Dimension | anjson native min / med | C control min / med | Ratio (C / anjson med) |
| --- | ---: | ---: | ---: |
| Path queries (6 mixed) | 85.4 / 86.4 ns/mix | 262.5 / 264.8 ns/mix | 3.06x |
| `minify_or` | 26.5 / 26.9 µs/op | 103.2 / 104.2 µs/op | 3.87x |
| `pretty_or(indent=2)` | 105.9 / 108.5 µs/op | 164.9 / 171.7 µs/op | 1.58x |
| `escape` | 42.6 / 43.9 µs/op | 63.3 / 65.5 µs/op | 1.49x |
| `quote` | 40.7 / 43.7 µs/op | 68.0 / 69.7 µs/op | 1.59x |
| `unescape_or` | 57.8 / 58.1 µs/op | 59.1 / 62.1 µs/op | 1.07x |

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
