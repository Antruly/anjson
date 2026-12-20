# AGENTS.md

Guidance for AI agents working in this repository. Humans should read
[CONTRIBUTING.md](CONTRIBUTING.md) and
[docs/BENCHMARKS.md](docs/BENCHMARKS.md).

## What this repository is

anjson is a pure AnLang JSON validator, SIMD DOM parser, writer/formatter and
RFC 6901 JSON Pointer helper library. The complete implementation lives in
`src/anjson.anl` (`(module anjson)`) and uses only AnLang Core primitives
(`str.*`, `simd.*`, `bytes.*`, `vec.*`) — no C runtime, no file imports.

It is the source of truth for the JSON implementation vendored into the AnLang
standard library (`anlang/lib/vendor/anjson/anjson.anl`, re-exported as
`std.json`). Tests and benchmarks live under `tests/` and `tests/bench/json/`.
The AnLang compiler and standard library are external toolchain inputs under
`~/projects/anjson-refs/toolchain/` (or a checkout of Antruly/AnLangCode with
its `anlang` submodule). Reference checkouts under `~/projects/anjson-refs/`,
`~/projects/anhttp1-refs/` and `~/projects/AnLangCode*` are read-only; never
modify the compiler or references to make a test or benchmark pass.

The toolchain snapshot directory must contain `anlangc`, `std/`, and
`libanlangrt.a` next to `anlangc` (needed by native builds that lower
`str.parse_f64_or`).

## Build and verify

```sh
make check
make build
make test                 # check/build + parity (113 cases) + all smoke suites
make parity               # tests/json_native_parity.py only
make smoke                # smoke suites + build/anjson_smoke
make bench                # DOM/validation/query/writer/compile benchmarks
make clean
```

Equivalent direct commands:

```sh
python3 tests/json_native_parity.py       # 113 cases, deep=2000/10000, reuse=1000
python3 tests/json_smoke.py
python3 tests/json_corpus.py
python3 tests/json_query_smoke.py
python3 tests/json_writer_smoke.py
python3 tests/json_unescape_smoke.py
python3 tests/json_pointer_smoke.py
python3 tests/bench/bench_dom_parity.py
python3 tests/bench/bench_json_dimensions.py
python3 tests/bench/bench_json.py
```

If yyjson sources are not present under `$JSON_LIBS_DIR/yyjson/src`,
`build/jsonlibs/yyjson/src` or `third_party/yyjson`, the C yyjson controls are
skipped and reported as skipped. Record skips honestly.

## Rules

- Follow [CONTRIBUTING.md](CONTRIBUTING.md): Conventional Commits, tests and
  docs in the same change, no weakening tests, no assistant/tool names in
  commits, PR descriptions or docs.
- Never claim a validation ran if it did not. Paste commands and observed
  results; say `not verified` when a check was skipped.
- Keep the exported surface of `(module anjson)` superset-compatible with the
  historical `std.json` interface: existing names, parameter types, return
  types and `alloc` effects must not change without migration notes.
- Do not change benchmark inputs, iteration counts or the measured workload to
  hide a performance gap. Keep `bench_json.py`, `bench_dom_parity.py` and
  `bench_json_dimensions.py` comparable; document limitations and missing
  AnLang primitives instead.
- Use only existing AnLang primitives; do not edit the compiler/stdlib
  snapshot. If a new primitive is needed, document it in the benchmark notes.
- Keep README/README.zh-CN/API/BENCHMARKS counts and numbers in sync with test
  outputs and the same benchmark run.
- Do not commit build outputs, caches, reference sources or local absolute
  paths outside documented Makefile defaults.
