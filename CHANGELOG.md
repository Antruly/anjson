# Changelog

All notable changes to anjson are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project follows
semantic versioning; while pre-1.0, releases increment the minor version.
Entries are generated from conventional commit subjects.

## [Unreleased]


### Added

- C ABI read-only DOM access: `anjson_doc_root`, `anjson_val_type`,
  `anjson_val_is_null`, `anjson_obj_len/get/getn`, `anjson_arr_len/get/
  get_first/get_last`, `anjson_str_len/data/copy`, `anjson_val_i64/u64/f64/
  bool/raw`.
- Stack object/array iterators (`anjson_obj_iter_*`, `anjson_arr_iter_*`)
  preserving parse order and duplicate keys; combined `anjson_kv` entry output.
- RFC 6901 `anjson_ptr_get(doc, ptr, ptr_len)` with `~0`/`~1` decoding, empty
  pointer root, strict array-index rules, NUL-safe tokens and per-document
  pointer/lookup caches.
- Optional header inline fast paths (`include/anjson.h`) with
  `ANJSON_NO_FAST_INLINE` ABI-only mode; mixed header/exported value handles are
  supported.
- `tests/dom_access_yyjson_parity.py`, C ABI benchmark
  `tests/bench/bench_dom_access.py` over the 12 standard/representative
  evidence corpora, and extended C11/ctypes smoke tests.

- Implement yyjson-compatible extended read flags bits 9..14:
  `ALLOW_EXT_NUMBER` (hex, leading `+`, leading/trailing dot),
  `ALLOW_EXT_ESCAPE`, `ALLOW_EXT_WHITESPACE`, `ALLOW_SINGLE_QUOTED_STR`,
  `ALLOW_UNQUOTED_KEY` and `ALLOW_UNESCAPED_CTRL`, plus composite JSON5
  combinations. Expand the yyjson flag differential to 3,240 pairs with zero
  acceptance/value differences and 89 JSON5-suite files with zero diffs.
- Add extended C ABI read modes: `anjson_parse_ex`, `anjson_parse_insitu`,
  `anjson_pool_init`/`free`/`reset`/`used`/`parse`, `anjson_path_raw`, and
  `ANJSON_TYPE_RAW`. Read flags bits 0..8 match yyjson 0.13.0
  (`INSITU`, `STOP_WHEN_DONE`, trailing commas, comments, inf/nan,
  `NUMBER_AS_RAW`, `ALLOW_INVALID_UNICODE`, `BIGNUM_AS_RAW`, `ALLOW_BOM`);
  bits 9..14 extend this to JSON5-style numbers, escapes, whitespace,
  single-quoted strings, unquoted keys and unescaped controls.
- Add an external caller-arena pool with O(1) free/reset, single-slab small
  default document allocation, immutable raw-DOM freeing, and a sparse array
  child table built in document slack; path queries reuse the raw DOM resolver.
- Add `tests/json_read_modes_smoke.py` (ctypes) and
  `tests/read_modes_c_smoke.c` (C11, guard pages, pool 1000-cycle RSS), wired as
  `make read-modes-test`, plus a 1,360-pair yyjson flags differential.
- Add `anjson-capi-insitu` and `anjson-capi-pool` configurations to the
  evidence harness (`tests/bench/bench_evidence.py` and
  `tests/bench/evidence/bench_evidence_anjson.c`) and record the full
  14-corpus evidence round in `results/evidence_insitu_pool.json/.csv`,
  `docs/EVIDENCE.md` §13 and `docs/BENCHMARKS.md`.

### Fixed

- C ABI lookup caches and document carrier records are zero-initialized, and
  handles produced by header inline code can be passed safely to exported
  symbols.
- Fix quote-mask scanning so newline/high bytes after a closing quote no
  longer force slow string fallback; include high-byte masks and validate UTF-8
  on fast-path strings/keys; add early exit for single-whitespace runs.
- Fix `ALLOW_INVALID_UNICODE` control-character acceptance and in-place escape
  error offsets observed in JSONTestSuite mode sweeps.
- Fix pool parse-failure `used` reset and insitu pool `used` accounting.

### Changed

- Shrink mutable node records from 128 to 80 bytes with six inline child slots
  and overflow children referenced by handle, copy the mutable parse input in
  32-byte chunks with spare room for decoded strings, and share that input
  buffer as the mutable string-arena prefix so raw keys/strings clone by
  offset. Inline mutable node allocation, pack mutable fast-writer container
  frames into 16 bytes, and scan mutable string/key payloads in 16/32-byte
  SIMD chunks for escaping.
- Outline minified fast-parser container-close bookkeeping (array table
  candidates and object key hashing) into a helper, and split hashed/unhashed
  C API query member scans into separate loops with an inlined fast-key matcher.
- Add a SWAR short-decimal fast path to the number parser for non-negative
  decimals with up to eight fractional digits.
- Streamline the strict default/INSITU/pool parser (`parse_doc_strict_v2`):
  32-byte per-string SIMD quote/backslash/control/high scanning with in-place
  NUL termination, inline SIMD whitespace skipping, compact key-colon fast
  path, unchecked-load SIMD UTF-8 validation, a 32-byte-segment strict
  in-place string decoder with 4/8-byte copies, branched negative-integer node
  stores, and direct `vec.free_u32` raw-document release. Record the 3x15
  evidence round in `results/evidence_insitu_pool_opt3.json/.csv`,
  `results/evidence_mem_opt3.txt`, `docs/EVIDENCE.md` §16 and
  `docs/BENCHMARKS.md` (0/12 full-pass insitu/pool; partial 14/60 and 16/60;
  34KB isolated free 44 ns in the saved rerun / 37 ns earlier probe; 5MB RSS
  native/insitu below yyjson in the saved probe, pool above in that rerun).
- Document INSITU mutation/borrow lifetime, pool arena semantics/lifetime,
  read flags, raw path lookup, error offsets and unsupported flags in
  `include/anjson.h`, `docs/C_API.md`, `docs/VALIDATION.md` and READMEs.
- Align `ALLOW_INVALID_UNICODE` with yyjson for unescaped control bytes,
  fix pool `used` accounting (insitu excludes borrowed input; failures reset
  `used`), and align in-place string-escape error positions with the validator
  where applicable.

- Outline cold complex string decoding helpers from the minified fast parser.
- Streamline the minified fast parser loop and container close handling,
  removing the mode flag and redundant separator reloads.
- Mark internal fast-parse helpers private.

- Add a cached-window strict parser (`parse_doc_strict_v2`) for strict
  default/INSITU/pool reads: 64-byte quote/backslash/control/high-byte mask
  cache reused across adjacent strings, UTF-8 validation for high-byte
  strings without escape-decoder fallback, 32-byte digit-mask number parsing
  with a small-integer path, inline short-whitespace path, and header-scratch
  DOM capacity/ownership state. Record the 3x15 evidence round in
  `results/evidence_insitu_pool_opt2.json/.csv`, `docs/EVIDENCE.md` §15 and
  `docs/BENCHMARKS.md` (0/12 representative corpora full-pass either mode;
  34KB free and 5MB default RSS targets still missed).

### Tests

- Add extended-flag expected-behaviour tests (hex/plus/dot numbers, ext
  escapes, Unicode/vertical whitespace, single quotes, unquoted/escaped keys,
  unescaped controls, JSON5 combinations) and expand the yyjson differential
  to 3,240 pairs (0 acceptance/value diffs; 321 offset differences); audit 89
  JSON5-suite files with 0 diffs. Record the follow-up 3x5 evidence round in
  `results/evidence_insitu_pool_final.json/.csv` (EVIDENCE §14): 12 real
  corpora still 0/12 full-pass insitu/pool <=0.769x, 34KB isolated free
  minimum 47-51 ns (target 45.9 ns unmet), 5MB default peak RSS 12188 KB vs
  yyjson-default 11860 KB (unmet, insitu/pool slightly above in this run);
  `json_read_modes_smoke` 1008 checks, `read_modes_c_smoke` 3379 checks,
  parity 113/deep/reuse ASan, fuzz 2000 normal + 200 ASan, pool 1000-cycle RSS
  delta 0 KB (1792 -> 1792 KB).
- Extend C API smoke coverage with INSITU mutation/borrow/guard tests, pool
  init/reset/error/reuse tests, flags expected-behaviour tests, yyjson
  differential values, deep 10k/100k in default/INSITU/pool modes, and pool
  1000-cycle RSS stability (`1784 -> 1784 KB`).
- Evidence-round results recorded honestly: INSITU/pool pass all five
  <=0.769x metrics on only 1/14 corpora each (`npm_typescript` insitu and `5m`
  pool), with parse misses on whitespace/string-heavy corpora, 34KB free
  `58.6 ns` isolated vs `45.9 ns` target, and 5MB default peak RSS `12180 KB`
  vs `yyjson-default 11856 KB` in the recorded run; see `docs/EVIDENCE.md` §13.

### Performance

- Add borrowed-buffer direct writers for simple-flag compact/pretty parsed-DOM
  and mutable-DOM serialization with locals-held cursor and traversal stack,
  key-on-descent emission, SWAR decimal digit parsing, 32-byte source string
  copies, eight-character decoded-string chunks, eight-byte unsafe-string fast
  paths for mutable strings, word-wise fixed-decimal trailing-zero trimming
  and packed mutable node initialization.  Fixed-notation mutable real tokens
  parse with a fast decimal-to-binary64 path before falling back to
  `str.parse_f64_or`; mutable node chunks grow with document size (first chunk
  256 nodes, later chunks up to 8192 nodes) so large frees avoid per-chunk
  handle-list walks.
- Record the updated writer/mutable evidence run over the 12 real corpora
  plus stress fixtures (3 passes x 15 rounds, 0 output mismatches, host load
  about 10-12): byte parity with `yyjson_write`/`yyjson_mut_write` is
  complete; compact writer write meets `<=0.769x` on 6/12 real corpora
  (compact parse+write 6/12, pretty write 8/12, pretty parse+write 7/12),
  mutable build meets `<=0.769x` on 8/12 and mutable total build+write+free
  on 4/12 (`twitter` 0.728x, `citm` 0.616x, `npm_react` 0.758x,
  `vega_flights` 0.761x), while mutable write is 0.792x-1.979x; remaining
  gaps (`canada` 17-digit real formatting, string-heavy npm parse/traversal,
  80-byte mutable node layout and real cloning) and full tables are in
  `docs/EVIDENCE.md` section 10 and `docs/BENCHMARKS.md`.
- Record the parsed-DOM writer and mutable DOM evidence run over the 12 real
  corpora (3 passes x 15 rounds, 0 output mismatches): byte parity with
  `yyjson_write`/`yyjson_mut_write` is complete, but the `<=0.769x` write and
  mutable targets are only partly met (see `docs/EVIDENCE.md` section 10 for
  full tables, measured gaps and root causes).
- Add parsed-DOM writer fast paths: borrowed caller-buffer output, chunked
  decimal parsing with an exact f64 division fast path, Schubfach formatting
  for bit patterns, SWAR validated string copying, single-check key emission
  and mutable compact borrowed output. Fixed binary-to-decimal formatting for
  irregular powers of two (e.g. `2^64` now matches yyjson byte for byte).
- Compact the C ABI DOM into 16/32-byte fast value records with a copied key
  arena, a per-document 8 KiB lookup table, branch-free inline iterators,
  inline document root access and a negative pointer cache.
- Use BMI1 `bextr` for fast-value record delta extraction when available.
- Record the latest 12-corpus real read/query evidence round (3 passes x 15
  rounds): 8/12 corpora meet all four C API native read/query metrics at
  <=0.769x of yyjson native; citm/github_openapi query and
  natural_earth_places/vega_flights parse remain above target as measured in
  `docs/EVIDENCE.md` section 10.
- Streamline the in-place/strict parser: single-load 32-byte simple number
  scanning (integer and decimal), SIMD whitespace/trivia skipping, 32-byte
  UTF-8 validation including four-byte sequences, a 32-byte quote/high-byte
  mask cache for short strings, length-based DOM node capacity estimates,
  skipping raw array child-table construction when no array has 64+ children,
  and an untracked u32-vector backing allocation for the small-document blob.
- Optimize the standard-corpus C API path: resolve pointer paths directly on
  the raw DOM arena, cache query prefixes per document, remove the old
  segment-table cache from the hot path, and trim object key scans.
- Streamline pointer path resolution and inline the per-document query
  carrier prefix cache on the C API path, trimming query latency.
- Speed parser whitespace skipping, object-key scanning, digit parsing and
  the 34KB token path; split open/close whitespace skipping and restore the
  direct heap-shift path.
- Record the latest standard-corpus 3x5 run: C API parse and query ratios are
  <=0.769x of yyjson native on all five corpora (real-world parse
  0.756x/0.617x/0.676x, query 0.522x/0.581x/0.244x); against yyjson -flto
  the 34KB parse ratio is 0.848x, the only parse ratio above 0.769x (still
  about 15% ahead).
- Pack DOM node kind/key metadata and key-offset words into one 64-bit write,
  move parser context fields to handle cells to reduce spills, tighten SIMD
  number-window validation, and record array chunk-table candidates only for
  subtrees large enough to use tables.
- Rebuild the native JSON builder around a raw 160-byte metadata block with
  aligned direct loads/stores, a cached top frame, call-free fast paths with
  out-of-line escape/grow fallbacks, combined 8-byte stores for key
  punctuation/content and closing punctuation/value tokens, two-digit integer
  table formatting below `10^8`, page-safe 16-byte SIMD special-byte scanning,
  and lazy output header-length synchronization. The same-payload HttpArena
  `/json` benchmark now measures `0.37x–0.69x` of yyjson min time and
  `0.53x–0.72x` median time on nine of ten pairs (one noisy median at `0.27x`)
  with byte-identical outputs, down from `1.3x–1.76x` slower; callgrind total I refs on the `(50,1)` driver fell from `23,062,460`
  to `12,336,237` (`-46.5%`).
- Add the minified DOM fast parser and string-array SIMD path.
- Add fast number/literal parsing and unchecked node arena writes.
- Tune dense key scans, string-array helper and value dispatch; avoid the
  indirect jump in value dispatch via a masked bracket check.
- Write DOM nodes through a raw `vec.data_addr_u32` arena pointer with
  packed 4×u32 stores, and keep container state/counters as `u32`.
- Overlap escape/control/high validation with quote-only scans, cache clean
  32-byte quote windows across keys, string values and the string-array fast
  path, pair string-array quotes with BLSR/TZCNT, and look ahead past commas
  in the after-value path.
- Measure both the main native profile (`anlangc --cpu native` vs
  `clang -O3 -march=native`) and the baseline profile in the DOM/query/writer
  benchmarks; update `docs/BENCHMARKS.md` and README tables with three-pass
  measurements, RSS, callgrind Ir/branch evidence and remaining bottlenecks.

### Added

- Parsed-DOM JSON writer `anjson_doc_write` (`src/writer.anl`, `src/f64tables.anl`,
  `include/anjson.h`): yyjson 0.13.0-compatible flags (compact, pretty 2/4
  spaces/tabs, escape unicode/slashes, lowercase hex, trailing newline,
  inf/nan handling, allow invalid UTF-8), shortest binary64 formatting with
  the same bytes as `yyjson_write`, buffer/error semantics shared with
  `anjson_minify`, and a canonical fixed-point source fast path for reals with
  at most 15 significant digits.
- Mutable DOM C ABI (`src/mutable.anl`, `src/capi.anl`, `include/anjson.h`):
  opaque document/value handles with owned node chunks and string arena,
  constructors, object/array get/put/add/remove/insert/set, typed scalar/string
  put/add helpers, inspection getters, deep copy, `anjson_mut_parse`,
  `anjson_mut_write` with the same writer flags/semantics, and documented
  errors/ownership in `docs/C_API.md`.
- Writer/mutable tests: `tests/doc_write_smoke.py` (782 checks, 42 corpus byte
  parity comparisons over three standard and nine evidence corpora, float edge
  cases), `tests/doc_write_c_smoke.c`, `tests/mutable_smoke.py` (113 checks),
  `tests/mutable_c_smoke.c`, and `tests/mutable_diff_c_smoke.c` (54
  differential checks against `yyjson_mut_*`).
- Evidence harness writer/mutable workloads (`--writer-mutable`): `doc_write`
  compact/pretty, mutable parse/modify/write and synthetic 50-key mutable
  build with identical loads, flags, iteration counts and output byte/FNV
  verification across both libraries; raw results saved under `results/`.
- Native compact JSON builder/writer C ABI (`src/builder.anl`, `src/capi.anl`,
  `include/anjson.h`): opaque reusable `anjson_builder` handle with
  new/free/reset/reserve, begin/end object/array, escaped `key`, `add_null`,
  `add_bool`, `add_i64`, `add_u64`, `add_f64` (yyjson-compatible shortest
  notation, NaN/Infinity rejected), `add_string`, combined `key_*` convenience
  calls, sticky state errors (`ANJSON_ERR_STATE` -6, `ANJSON_ERR_NONFINITE`
  -7), borrowed `data()`/`len()`/`complete()` and two-phase `write_into()`.
  Strings/keys match yyjson escaping (short escapes, uppercase `\u00XX`,
  embedded NUL, raw UTF-8/slash); a 20,024-case finite-double differential
  check against yyjson 0.13.0 showed identical bytes.
- Builder test suites (`tests/builder_smoke.py`, `tests/builder_c_smoke.c`,
  `make builder-test`, wired into `make test` and CI).
- HttpArena `/json` same-payload benchmark (`tests/bench/bench_json_builder.py`,
  `tests/bench/json_builder_bench.c`, `make bench-json-builder`) rebuilding
  libuvcpp's `build_json` shape for dataset pairs including `(50,1)`,
  `(25,4)`, `(40,8)`, `(50,6)` and validation pairs; verifies byte-identical
  output/SHA-256/FNV-1a-64 against yyjson 0.13.0 mutable serialization and
  documents honest baseline/native timing results in `docs/JSON_BUILDER.md`.
- yyjson-compatible C API read/query subset (`compat/yyjson/yyjson.h`,
  `compat/yyjson/src/compat.anl`, `build/libanjson_yyjson.so`): 33 plain C
  symbols matching yyjson 0.13.0 names, constants, prototypes and semantics for
  `yyjson_read` (`YYJSON_READ_NOFLAG` only), document/root, object/array lookup
  and sizes, type predicates, scalar getters and string equality; document-owned
  proxy values and lazily cached NUL-terminated strings; node-level API added
  to `src/anjson.anl` and negative-zero integer subtype marker. Build with
  `make yyjson-compat` and test with `make yyjson-compat-test` (C11 smoke test
  plus exported-symbol check), wired into CI with the C ABI tests.
- Same-source yyjson compatibility benchmark (`tests/bench/bench_yyjson_compat.py`,
  `tests/bench/cabi/yyjson_compat_query.c`, `make bench-yyjson-compat`) that
  compiles one subset-only C program against reference yyjson 0.13.0 and the
  compat library, asserts identical checksums, and reports 3x5 min/median ns/op
  on the 34KB and 5MB fixtures; documented in `docs/YYJSON_COMPAT.md` and
  `compat/yyjson/README.md`.
- Standard-corpus benchmark (`tests/bench/bench_corpora.py`,
  `tests/bench/corpora/`, `make bench-corpora`): twitter.json,
  citm_catalog.json and canada.json (SHA-256 verified, downloadable with
  `--download`) plus the 34KB/5MB fixtures; fairness matrix of anjson C API
  baseline/native, AnLang direct, yyjson native/LTO/INSITU/pool with
  clock_gettime parse/free/query/copy split, checksums, random access,
  stringify/minify output comparison, peak RSS/VmRSS probes and raw round
  samples in `build/bench_corpora.json`.
- JSONTestSuite conformance smoke (`tests/json_testsuite_smoke.py`,
  `tests/correctness/`, `make json-testsuite-test`): all 318 test_parsing files
  (95 `y_`, 188 `n_`, 35 `i_`), native AnLang consistency, yyjson default
  reference, and 10k/100k nested array/object deep-nesting checks.
- Differential/robustness fuzz smoke (`tests/fuzz_json_capi.py`,
  `tests/correctness/fuzz_driver.c`, `make fuzz-json`): deterministic mutation
  of JSONTestSuite and corpus seeds with validate/parse/free consistency
  checks, yyjson default disagreement summaries and an ASan driver batch.
- `docs/VALIDATION.md` documenting corpus provenance, fairness configurations,
  parse/free/query/stringify/RSS results, JSONTestSuite/deep-nesting/fuzz
  results, unsupported items (C ABI zero-copy/INSITU, mutable DOM, streaming)
  and limitations; README/README.zh-CN and `docs/BENCHMARKS.md` link to it.
- C ABI / FFI overhead benchmark (`tests/bench/bench_cabi_ffi.py`,
  `tests/bench/cabi/`, `make bench-cabi`): a four-way comparison of C and
  AnLang calling the anjson C ABI and yyjson (native inline API, N-API-style
  thin C bridge for AnLang FFI, plus C->bridge and in-process AnLang reference
  columns) on identical fixtures/workloads with enforced checksum parity, and
  documentation of the AnLang `.anlbind` binding/wrapper workflow and yyjson
  C API compatibility trade-off in `docs/C_API.md` and `docs/BENCHMARKS.md`.
- C ABI shared library (`build/libanjson.so`, `src/capi.anl`,
  `include/anjson.h`) exporting `anjson_parse`, `anjson_free`, `anjson_type`,
  `anjson_path_type/len/u64/i64/f64/bool/string`, `anjson_validate` and
  `anjson_minify` with opaque document handles, caller-supplied output
  buffers and consistent error/type codes; build via `make lib` and test via
  `make capi-test` (Python ctypes and C11 smoke tests). Documented in
  `docs/C_API.md` and both READMEs; CI builds and tests the shared library.
- Repository rules, bilingual READMEs, API reference and benchmark report:
  `README.md` / `README.zh-CN.md`, `docs/API.md`, `docs/BENCHMARKS.md`,
  `CONTRIBUTING.md`, `CODE_OF_CONDUCT.md`, `SECURITY.md`, `GOVERNANCE.md`,
  `DISCLAIMER.md`, `AGENTS.md`, `THIRD_PARTY_NOTICES.md`, CI and PR-title
  workflows.

## [0.1.0] - 2026-12-20

Initial standalone release extracted from the AnLang standard library
`std.json` implementation.

### Added

- Pure AnLang JSON implementation in `src/anjson.anl` (`(module anjson)`):
  strict iterative validator (`validate`, `valid`), SIMD DOM parser
  (`parse_result`, `free_handle`, `value_type`, `path_type`, `path_len`,
  `path_u64/i64/f64/bool/string`), writer/formatter (`escape`, `quote`,
  `unescape_or`, `u64_literal`, `i64_literal`, `bool_literal`, `null_literal`,
  `minify_or`, `pretty_or`) and RFC 6901 JSON Pointer helpers
  (`pointer_escape`, `pointer_unescape_or`, `pointer_join_or`), retaining all
  90 exported declarations of the original `std.json` module.
- Dependency-free module: no file imports or C runtime; pointer helpers use the
  Core `bytes.*` compact byte buffer.
- Test suites: 113-case native/interpreter parity with deep nesting
  (2000/10000 levels) and 1000 parse/free reuse under ASan, plus escaping,
  query, writer, unescape and JSON Pointer smoke suites.
- Benchmark harnesses for DOM/validation (`bench_dom_parity.py`), path queries
  and writer ops (`bench_json_dimensions.py`), and cross-language validation
  (`bench_json.py`), with optional external yyjson C comparison.
