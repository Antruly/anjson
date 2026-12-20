# Contributing to anjson

anjson welcomes focused bug fixes, JSON validation/parsing/writer correctness
tests, JSON Pointer tests, documentation improvements, and SIMD/performance work
that keeps the documented semantics unchanged. For changes to the public API,
`doc_result`/error offsets, or benchmark methodology, open an issue or design
discussion first so the direction is agreed before the code.

anjson follows the same AI-first, human-gate model as the AnLang repositories:
agents are first-class tools, but a human owner is responsible for every change
and its validation evidence.

## Development setup

Requirements:

- the AnLang toolchain (`anlangc`, `std/`, and `libanlangrt.a`), typically from
  the workspace snapshot under `anjson-refs/toolchain/` or a checkout of
  [Antruly/AnLangCode](https://github.com/Antruly/AnLangCode) with its `anlang`
  submodule;
- `clang` and GNU Make;
- Python 3 for the test and benchmark harnesses;
- optional: C/C++ compilers, Rust, Go for the cross-language benchmark rows, and
  external yyjson sources for the C DOM/query comparison.

The Makefile accepts overrides:

```sh
make ANLANGC=/path/to/anlangc ANLANG_STD=/path/to/std check
make ANLANGC=/path/to/anlangc ANLANG_STD=/path/to/std build
make test
make bench JSON_LIBS_DIR=/path/to/dir-containing-yyjson
```

Common checks:

```sh
make check                 # anlangc check on src/anjson.anl, smoke and harnesses
make build                 # build/anjson_smoke
make test                  # check, build, parity and smoke suites
make parity                # native/interpreter parity (113 cases + deep/reuse)
make smoke                 # smoke suites
make bench                 # benchmarks; C yyjson controls skip if unavailable
```

The yyjson comparison requires external yyjson sources that are not distributed
here. If they are absent, the scripts report a skip rather than failing.

## Reporting issues

Include the actual result, the shortest reproduction (JSON bytes plus the API
called), the AnLang compiler version (`anlangc --version`), OS/architecture,
clang version, and any relevant `parse_result` / error offsets. Never claim that
a test or benchmark ran if it did not; paste commands and observed output, and
explicitly mark skipped checks.

## Pull request rules

- One topic per PR. Keep commit subjects imperative and under about 72
  characters.
- Commit subjects and PR titles use Conventional Commits:
  `type(scope): imperative outcome`, for example
  `fix(parse): reject lone low surrogate in unescape_or`.
  Allowed types: `feat`, `fix`, `docs`, `refactor`, `perf`, `test`, `build`,
  `ci`, `chore`, `revert`.
- Do not add assistant or tool names as co-authors in commits, PR bodies or
  documentation. Sign commits with your own identity.
- Do not weaken or delete a test to make a change pass. New behavior needs a
  regression test; changed expectations must be justified against RFC 8259 /
  RFC 6901 or the documented fallback semantics.
- Keep the exported declarations of `(module anjson)` compatible with the
  historical `std.json` interface; adding declarations is fine, renaming or
  changing signatures requires migration notes in `CHANGELOG.md`.
- Update `docs/BENCHMARKS.md` and the benchmark tables in `README.md` /
  `README.zh-CN.md` when performance numbers or the benchmark protocol change.
  Keep lists and counts in the READMEs and docs in sync with the tests.
- Do not commit build outputs, caches, reference checkouts (including yyjson),
  or local absolute paths outside the documented Makefile defaults.

## Validation expectations

Before requesting review, run the checks that cover your change and record the
observed results. In particular:

- parser/validator/writer changes: `make check build` and `make test`
  (113-case parity + all smokes);
- JSON Pointer changes: `python3 tests/json_pointer_smoke.py` and
  `python3 tests/json_unescape_smoke.py`;
- benchmark harness changes: `make bench` and the measured results in
  `docs/BENCHMARKS.md`.

The reference directories (`anjson-refs/`, `anhttp1-refs/`, `AnLangCode*/`) are
read-only inputs. Do not modify the compiler or reference implementations to
make a test pass; report missing compiler primitives in the performance notes
instead.

## AI contribution policy

- AI tools are allowed for code, tests, docs and review passes.
- A human owner must review the final diff, understand the change and edge
  cases, and be able to explain the validation evidence and remaining gaps.
- Agents act within the operator's authorization and never attest to human
  review or hide skipped checks. Disclose substantial AI assistance in the PR
  body so reviewers know how to read the evidence.
- The human owner remains accountable for the complete change.

## Licensing

By contributing, you agree that your contribution is licensed under the
project's [MIT License](LICENSE) and that you have the right to submit it,
including AI-assisted content you are responsible for. Development-only
references (yyjson, AnLang toolchain) remain under their upstream licences and
are not redistributed here; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
