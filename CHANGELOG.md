# Changelog

All notable changes to anjson are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project follows
semantic versioning; while pre-1.0, releases increment the minor version.
Entries are generated from conventional commit subjects.

## [Unreleased]

### Changed

- Outline cold complex string decoding helpers from the minified fast parser.
- Streamline the minified fast parser loop and container close handling,
  removing the mode flag and redundant separator reloads.
- Mark internal fast-parse helpers private.

### Performance

- Add the minified DOM fast parser and string-array SIMD path.
- Add fast number/literal parsing and unchecked node arena writes.
- Tune dense key scans, string-array helper and value dispatch; avoid the
  indirect jump in value dispatch via a masked bracket check.
- Update `docs/BENCHMARKS.md` and README benchmark tables with three-pass
  measurements, callgrind instruction breakdown and remaining bottlenecks.

### Added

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
