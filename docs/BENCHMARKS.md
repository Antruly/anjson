# anjson Benchmark Report

## Environment and compiler flags

- Machine: Intel(R) Core(TM) Ultra 5 125H (Linux 6.14.0-37-generic, x86_64)
- clang: Ubuntu clang 18.1.3 (1ubuntu1)
- AnLang toolchain snapshot: `/home/zwy/projects/anjson-refs/toolchain/anlangc`
  with stdlib `/home/zwy/projects/anjson-refs/toolchain/std` and
  `libanlangrt.a` next to `anlangc` (prims v6: raw pointer/arena access,
  `simd.sub_u8_*`, `str.count_digits8_unchecked`/`parse_digits8_unchecked`)
- Main profile: `anlangc build --cpu native` (AVX2) against C yyjson compiled
  with clang `-O3 -march=native`. Baseline profile: `anlangc build` (default
  baseline CPU profile, clang `-O2`) against C yyjson `clang -O2`; both
  profiles are recorded by the same harness runs and reported below
- CPU pinning: `taskset -c 0` (the measurement host has background load, so
  absolute times drift between passes; each reported figure is the min /
  median over three complete passes of five rounds each, with paired
  per-pass advantage noted where it differs from the ratio of medians)
- Inputs: deterministic 34,297-byte nested document (250 items) and a
  script-generated 5,000,000-byte mixed long-string/array/number document
- Python 3 drives the harnesses; C/C++ controls use clang/gcc
  `-O3 -march=native` for the main profile and `-O2` for baseline

Native `anlangc build` links `libanlangrt.a` from the compiler directory (or
`build/libanlangrt.a` relative to the current directory). If the snapshot lacks
that archive, JSON builds fail at link time with `undefined reference to
anl_parse_f64`; copy it from an AnLangCode build output next to `anlangc`.

## Running

```sh
make check build test
make bench
```

`make bench` runs:

1. `tests/bench/bench_dom_parity.py` — 34KB and 5MB DOM parse + validation;
2. `tests/bench/bench_json_dimensions.py` — path queries, writer/format ops,
   peak RSS, stripped binary size and compile time;
3. `tests/bench/bench_json.py` — cross-language validation/DOM benchmark.

`make bench-cabi` (not part of `make bench` or CI; it rebuilds the shared
library and compiles several native programs) runs
`tests/bench/bench_cabi_ffi.py` for the C ABI / FFI overhead benchmark described
below. `make bench-yyjson-compat` compiles one subset-only C query program
against reference yyjson 0.13.0 and `build/libanjson_yyjson.so`; results and
protocol are in [`YYJSON_COMPAT.md`](YYJSON_COMPAT.md).

`make bench-json-builder` runs `tests/bench/bench_json_builder.py` on the
HttpArena `dataset.json` 50-item `/json` response shape: anjson's native
builder (`anjson_builder_reset` reuse) vs upstream yyjson 0.13.0 mutable
serialization (`yyjson_mut_*` + `yyjson_mut_write`), with byte/checksum parity
checks for every `(count,m)` pair. The recorded run and API details are in
[`JSON_BUILDER.md`](JSON_BUILDER.md) (outputs are byte-identical; after the
builder optimization round anjson is 0.37x–0.69x of yyjson's min time and
0.53x–0.72x of its median time on nine of ten recorded pairs (0.27x on a
host-load-spiked `(5,7)` median), meeting the `<= 0.769x` target; callgrind
total I refs on the `(50,1)` driver fell from `23,062,460` to `12,336,237`).

`make bench-corpora` (not part of `make bench` or CI; it builds baseline/native
C ABI libraries and the C/AnLang drivers) runs `tests/bench/bench_corpora.py`
for the standard-corpus benchmark: twitter.json, citm_catalog.json and
canada.json plus the 34KB/5MB reference fixtures, a fairness configuration
matrix (anjson C API baseline/native, AnLang direct, yyjson native/LTO/INSITU/
pool), parse/free split timings, random access, stringify, peak RSS, checksums
and raw round samples. Full methodology and results are in
[`docs/VALIDATION.md`](VALIDATION.md).

Artifacts are written under `build/`: `bench_dom_parity.json`,
`bench_json_dimensions.json`, `bench_cabi_ffi.json`, `bench_corpora.json`,
`json_testsuite_smoke.json`, `fuzz_json_capi.json`, and the temporary
`json_bench.json` (removed by the script).

### Providing yyjson for the C control

The C yyjson comparison is optional. yyjson is **not** vendored or distributed
in this repository; the scripts look for sources in this order:

1. `$JSON_LIBS_DIR/yyjson/src` (contains `yyjson.c` and `yyjson.h`);
2. `build/jsonlibs/yyjson/src`;
3. `third_party/yyjson`.

On the development machine the sources are available at
`/home/zwy/projects/anjson-refs/yyjson`:

```sh
mkdir -p ~/projects/anjson-refs
cp -a /tmp/yyjson_libs/yyjson ~/projects/anjson-refs/yyjson

# Makefile default: JSON_LIBS_DIR=/home/zwy/projects/anjson-refs
make bench
# or point at any directory containing yyjson/src:
JSON_LIBS_DIR=/path/to/dir make bench
```

If no yyjson source is found, the scripts print `yyjson source not found;
skipping C yyjson control` and omit the C yyjson rows; everything else runs
normally. The hand-written C validation and formatting controls
(`bench_c_valid.c`, `bench_c_ops.c`) are bundled in `tests/bench/json/` and are
always compiled.

## INSITU / pool / read-flags round (this change)

New C ABI read modes (`anjson_parse_ex`, `anjson_parse_insitu`,
`anjson_pool_*`, `anjson_path_raw`) and read flags bits 0..8 are documented in
[`C_API.md`](C_API.md). The evidence harness was extended with
`anjson-capi-insitu` and `anjson-capi-pool` configurations (same mutable-copy
accounting and measured-minimum + 4096 B arena headroom as yyjson) and all 14
manifest corpora were measured with 3 alternating passes x 5 rounds
(`--no-write`; writer code paths were not changed and writer tables below are
from the baseline run). Full per-corpus ratio and absolute-median tables,
flags classification and raw-data hashes are in
[`EVIDENCE.md`](EVIDENCE.md) §10 and `results/evidence_insitu_pool.json/.csv`.

Median ratios (anjson / yyjson in the same run; <=0.769 is the >=30% target):

| corpus | ins parse | ins free | ins p+f | ins query | ins p+q+f | pool parse | pool free | pool p+f | pool query | pool p+q+f |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `twitter` | 1.31 | 1.06 | 1.30 | 0.71 | 1.86 | 2.71 | 0.89 | 2.71 | 0.72 | 1.83 |
| `citm` | 1.08 | 2.11 | 1.06 | 0.73 | 1.63 | 1.05 | 0.54 | 1.05 | 0.68 | 1.67 |
| `canada` | 1.13 | 1.13 | 1.11 | 0.32 | 1.10 | 1.15 | 0.64 | 1.15 | 0.39 | 1.14 |
| `34k` (stress) | 1.39 | 1.17 | 1.38 | 0.44 | 1.50 | 1.37 | 0.75 | 1.37 | 0.44 | 1.41 |
| `5m` (stress) | 0.33 | 0.88 | 0.41 | 0.34 | 0.38 | 0.41 | 0.48 | 0.41 | 0.31 | 0.33 |

**Status: the all-metrics <=0.769x target is not met.** Only 1/14 corpora
passes all five insitu metrics (`npm_typescript`) and 1/14 (`5m`) passes all
five pool metrics; parse and parse+free miss on whitespace/string-heavy corpora
(twitter/citm/github/geojson/natural_earth/gemoji/npm_cli etc.) because the
in-place parser is slower than yyjson-insitu/pool (loop/scanning and fallback
escaped/high-byte decoding). Query-only ratios meet <=0.769x on most corpora
(including 34k/canada/twitter/citm and most third-party corpora), 5m
insitu/pool pass all five metrics, and pool free is O(1). All misses are listed
in EVIDENCE §10.1 without changing inputs, iteration counts or methodology.

Default-mode measurements: the 34KB single free was `58.6 ns` in an isolated
`taskset -c 0` native loop (`47.5 us` parse; tiny `{}` free `38.8 ns`), above
the 45.9 ns absolute target; the 3x5 loaded harness median was `111.0 ns`
(`yyjson-native 130.3 ns`). Root cause: one ~130 KB slab free through the
AnLang runtime (`bytes.free`) plus dispatch, with a ~38.8 ns single-free floor;
pool free is a 48.0 ns O(1) reset. 5MB peak RSS (KB, same run):
anjson baseline 12180 / native 12216 / insitu 12144 / pool 12144 vs yyjson
default 11856 / insitu 12188 / pool 12196. Insitu/pool meet the <=12172 KB
bound; default is 324 KB above yyjson-default in this run (5 MB input copy +
~0.52 MB node vector; earlier baseline measured 12180 for both, so run variance
is part of the difference). Recorded as an unmet default-RSS target.

Read-mode validation: `make read-modes-test` (ctypes 947 checks + C11 3376
checks; 34k-mmap guard pages, exact-length sentinel, unaligned input, pool
1000-cycle VmRSS delta 0 KB), JSONTestSuite 318 files in default/INSITU/pool
modes (y 95/95, n 188/188, i 6/29, 0 mode mismatches), 1,360-pair flag
differential vs yyjson (0 acceptance/value diffs; bits 9..14 / JSON5 were
rejected in that earlier round and are implemented in the follow-up round
below), parity 113, fuzz 2000 normal + 200 ASan.


## INSITU / pool / read-flags follow-up round

This round keeps the same corpora, iteration counts and protocol as §10 of
[`EVIDENCE.md`](EVIDENCE.md) (3 alternating passes x 5 rounds, `taskset -c 0`,
`ulimit -v 2000000`, `--no-write`); raw samples are
`results/evidence_insitu_pool_final.json/.csv` and the full table is in
EVIDENCE §11. Host load was `[7.8, 8.42, 8.54]` -> `[10.2, 8.92, 8.69]`,
anomalies 0. Code changes: single-load 32-byte simple number scans, SIMD
whitespace/trivia and 32-byte UTF-8 validation, 32-byte quote/high-byte cache,
length-based DOM capacity, conditional array-table construction, tighter
untracked-vector small-document blob, and extended read flags bits 9..14.

Median ratios (anjson / yyjson, same run; <=0.769 target):

| corpus | class | ins parse | ins free | ins p+f | ins query | ins p+q+f | pool parse | pool free | pool p+f | pool query | pool p+q+f | default parse | default p+f | ins | pool |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `twitter` | standard | 1.54 | 0.94 | 1.49 | 0.68 | 1.80 | 1.72 | 0.62 | 1.72 | 0.70 | 1.83 | 0.80 | 0.76 | 1/5 | 2/5 |
| `citm` | standard | 1.63 | 1.03 | 1.53 | 1.32 | 1.61 | 1.61 | 0.59 | 1.61 | 1.37 | 1.66 | 0.72 | 0.68 | 0/5 | 1/5 |
| `canada` | standard | 0.81 | 0.87 | 0.82 | 0.27 | 0.83 | 0.83 | 0.29 | 0.83 | 0.29 | 0.82 | 0.85 | 0.85 | 1/5 | 2/5 |
| `github_openapi` | representative | 1.07 | 1.27 | 1.07 | 1.04 | 1.13 | 1.17 | 0.26 | 1.17 | 1.14 | 1.15 | 0.53 | 0.50 | 0/5 | 1/5 |
| `npm_react` | representative | 1.08 | 0.80 | 1.07 | 1.29 | 1.05 | 0.98 | 0.30 | 0.98 | 1.08 | 1.02 | 1.01 | 1.01 | 0/5 | 1/5 |
| `npm_typescript` | representative | 0.61 | 0.00 | 0.60 | 0.97 | 0.60 | 1.06 | 0.27 | 1.06 | 1.17 | 1.06 | 0.64 | 0.60 | 4/5 | 1/5 |
| `npm_webpack` | representative | 0.94 | 0.45 | 0.92 | 1.80 | 1.00 | 0.94 | 0.15 | 0.94 | 0.88 | 0.96 | 0.88 | 0.88 | 1/5 | 1/5 |
| `npm_cli_package_lock` | representative | 1.38 | 1.04 | 1.36 | 0.81 | 1.33 | 1.35 | 0.64 | 1.35 | 0.80 | 1.34 | 0.99 | 0.94 | 0/5 | 1/5 |
| `geojson_geo_countries` | representative | 0.79 | 0.00 | 0.75 | 0.19 | 0.75 | 1.15 | 0.23 | 1.15 | 0.20 | 1.10 | 0.76 | 0.71 | 4/5 | 2/5 |
| `natural_earth_places` | representative | 1.66 | 0.83 | 1.59 | 0.07 | 1.16 | 1.40 | 0.43 | 1.40 | 0.23 | 1.16 | 1.30 | 1.30 | 1/5 | 2/5 |
| `vega_flights` | representative | 1.43 | 0.74 | 1.39 | 0.33 | 1.22 | 1.28 | 0.31 | 1.28 | 0.49 | 1.31 | 1.41 | 1.41 | 2/5 | 2/5 |
| `gemoji_emoji` | representative | 1.56 | 3.44 | 1.54 | 0.03 | 1.44 | 1.56 | 0.60 | 1.56 | 0.46 | 1.45 | 0.89 | 0.85 | 1/5 | 2/5 |
| `34k` | stress | 1.45 | 1.33 | 1.42 | 0.49 | 1.45 | 1.40 | 0.73 | 1.40 | 0.47 | 1.45 | 1.45 | 1.45 | 1/5 | 2/5 |
| `5m` | stress | 0.33 | 1.00 | 0.42 | 0.43 | 0.45 | 0.42 | 0.27 | 0.42 | 0.49 | 0.68 | 0.41 | 0.41 | 4/5 | 5/5 |


**Status: the all-metrics <=0.769x target is not met on the 12 real corpora**
(0/12 pass all five insitu and 0/12 pass all five pool; stress `5m` pool passes
5/5, insitu `npm_typescript`/`geojson_geo_countries` pass 4/5). Absolute
anjson times improved broadly (twitter insitu parse 827.9 -> 504.6 us, canada
3179.4 -> 1849.6 us, geojson insitu 44557.8 -> 22455.9 us, 34k default
107.6 -> 50.5 us), but whitespace/string-heavy parse cells and pool parse
still miss; yyjson absolute variance also moves ratios (citm yyjson-insitu
1189.6 -> 726.1 us moved that cell from 1.08 to 1.63). Callgrind pool-parse
IR is now lower than yyjson on citm (0.98x) and geojson (0.88x), but wall time
remains higher due to the `-O2` AnLang build and register spilling in the
large inlined parser.

34KB isolated free (`taskset -c 0`, 5,000 cycles): minimum `49/47/51 ns` across
three runs (target <=45.9 ns **not met**; tiny empty-object floor ~38.8 ns);
pool free is an O(1) reset. 5MB peak RSS (KB): anjson baseline 12192 / native
12188 / insitu 12144 / pool 12124 / direct 7336 vs yyjson default 11860 /
insitu 11996 / pool 12080. Default is still +328 KB above yyjson-default and
insitu/pool were slightly above their yyjson counterparts in this run
(baseline round had them below); recorded as an unmet RSS target.

Read flags bits 9..14 (`ALLOW_EXT_NUMBER`, `ALLOW_EXT_ESCAPE`,
`ALLOW_EXT_WHITESPACE`, `ALLOW_SINGLE_QUOTED_STR`, `ALLOW_UNQUOTED_KEY`,
`ALLOW_UNESCAPED_CTRL`) and composite `ANJSON_READ_JSON5` are implemented and
documented in [`C_API.md`](C_API.md); bits 15+ are rejected; no callback
allocator was added. Validation: `make check build lib builder-test capi-test
read-modes-test yyjson-compat-test` passed (json_read_modes_smoke 1008 checks,
read_modes_c_smoke 3379 checks, yyjson_compat 487 checks/33 symbols); 3,240-pair
yyjson flag differential has 0 acceptance/value differences (321 offset
differences); 89 JSON5-suite files have 0 diffs; parity 113/deep/reuse ASan
passed under relaxed `ulimit -v`; fuzz 2000 normal + 200 ASan passed; pool
1000-cycle VmRSS delta 0 KB (1792 -> 1792 KB).



## Second INSITU / pool follow-up round (3 passes x 15 rounds)

This round keeps the same manifest, corpora, iteration counts and harness
settings as §11 but records 3 alternating passes x 15 rounds (45 raw samples
per configuration/corpus) with `--no-write`; raw JSON/CSV are
`results/evidence_insitu_pool_opt2.json/.csv` and EVIDENCE §12 has full
absolute medians, host load, hashes and root-cause notes. Code change
`7a3fdf8` replaces the strict default/INSITU/pool parser with a cached-window
strict parser (`parse_doc_strict_v2`): 64-byte quote/backslash/control/high
mask cache reused across adjacent strings, UTF-8 validation for high-byte
strings without escape-decoder fallback, 32-byte number digit masks with
small-integer path, small whitespace fast path and header scratch state.

Median ratios (anjson / yyjson; <=0.769 target):

| corpus | class | ins parse | ins free | ins p+f | ins query | ins p+q+f | pool parse | pool free | pool p+f | pool query | pool p+q+f | default parse | default p+f | ins | pool |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `twitter` | standard | 1.79 | 1.19 | 1.73 | 0.80 | 1.73 | 1.81 | 0.62 | 1.81 | 0.80 | 1.78 | 0.88 | 0.83 | 0/5 | 1/5 |
| `citm` | standard | 1.29 | 0.73 | 1.26 | 1.02 | 1.60 | 1.26 | 0.31 | 1.26 | 1.00 | 1.46 | 0.84 | 0.78 | 1/5 | 1/5 |
| `canada` | standard | 0.87 | 0.88 | 0.88 | 0.30 | 0.88 | 0.80 | 0.31 | 0.80 | 0.35 | 0.88 | 0.86 | 0.86 | 1/5 | 2/5 |
| `github_openapi` | representative | 1.10 | 0.85 | 1.09 | 0.99 | 1.08 | 1.10 | 0.25 | 1.10 | 0.98 | 1.10 | 0.55 | 0.51 | 0/5 | 1/5 |
| `npm_react` | representative | 0.67 | 0.91 | 0.71 | 1.47 | 0.84 | 0.76 | 0.26 | 0.76 | 1.54 | 1.00 | 0.86 | 0.86 | 2/5 | 3/5 |
| `npm_typescript` | representative | 0.55 | 0.00 | 0.55 | 1.12 | 0.51 | 0.46 | 0.29 | 0.46 | 1.17 | 0.91 | 0.58 | 0.55 | 4/5 | 3/5 |
| `npm_webpack` | representative | 0.80 | 0.60 | 0.83 | 0.88 | 0.57 | 0.82 | 0.31 | 0.82 | 0.89 | 0.60 | 0.85 | 0.85 | 2/5 | 2/5 |
| `npm_cli_package_lock` | representative | 1.38 | 0.86 | 1.36 | 0.71 | 1.36 | 1.44 | 0.69 | 1.44 | 0.68 | 1.41 | 0.78 | 0.74 | 1/5 | 2/5 |
| `geojson_geo_countries` | representative | 0.83 | 0.00 | 0.79 | 0.20 | 0.72 | 1.18 | 0.26 | 1.18 | 0.20 | 1.16 | 0.80 | 0.75 | 3/5 | 2/5 |
| `natural_earth_places` | representative | 1.29 | 0.84 | 1.26 | 0.04 | 1.22 | 1.13 | 0.34 | 1.13 | 0.13 | 1.15 | 1.28 | 1.28 | 1/5 | 2/5 |
| `vega_flights` | representative | 1.39 | 1.17 | 1.36 | 0.37 | 1.35 | 1.37 | 0.39 | 1.37 | 0.52 | 1.49 | 1.33 | 1.33 | 1/5 | 2/5 |
| `gemoji_emoji` | representative | 0.74 | 1.04 | 0.73 | 0.03 | 1.19 | 0.81 | 0.52 | 0.81 | 0.41 | 0.88 | 0.72 | 0.69 | 3/5 | 2/5 |
| `34k` | stress | 1.42 | 1.41 | 1.39 | 0.50 | 1.33 | 1.37 | 0.75 | 1.37 | 0.69 | 1.70 | 1.33 | 1.33 | 1/5 | 2/5 |
| `5m` | stress | 0.32 | 0.64 | 0.41 | 0.35 | 0.43 | 0.42 | 0.28 | 0.42 | 0.32 | 0.43 | 0.44 | 0.44 | 5/5 | 5/5 |

**Status: not met in full (0/12 representative corpora pass all five INSITU
and 0/12 pass all five pool; partial passes 19/60 INSITU and 23/60
pool).** Free/query pass on most cells; parse/parse+free/parse+query+free
still miss on string/whitespace-heavy corpora and pool parse includes the
input copy. Stress `5m` passes 5/5 both modes; `34k` is 1/5 and 2/5. 34KB
isolated free minimum is 48.9 ns (CPU2; 56.6 ns loaded CPU0; tiny floor
32.3-37.4 ns) vs 45.9 ns target, still unmet; 5MB default peak RSS is
12068 KB vs yyjson-default 11700 KB (+368 KB),
insitu 12140 vs 11860 KB, pool 12164 vs 12080 KB
(recorded as unmet). Validation: all smoke/capi/builder/read-modes/compat/
testsuite/parity/fuzz gates passed (counts in EVIDENCE §12.3).

## Third INSITU / pool follow-up round (3 passes x 15 rounds)

Same manifest, 12 representative corpora, per-corpus iteration counts,
alternating 3 passes x 15 rounds, CPU 0 pin and `ulimit -v 2000000` protocol;
raw JSON/CSV are `results/evidence_insitu_pool_opt3.json/.csv` (SHA-256 in
EVIDENCE §13). Host load was `[10.47, 10.69, 10.27]` -> `[13.72, 11.94,
10.85]` with concurrent benchmark sessions; root/query checksums matched
(anomalies 0). Code `bf1d36a`/`44137b6` streamlines the strict parser:
32-byte per-string SIMD quote/backslash/control/high scanning with NUL
termination, inline SIMD whitespace, fast key-colon bounds, unchecked-load
SIMD UTF-8 validation, 32-byte-segment strict in-place string decode with
4/8-byte copies, branched negative integer stores, and direct
`vec.free_u32` raw-document release.

Median ratios (anjson / yyjson; <=0.769 target):

| corpus | class | ins parse | ins free | ins p+f | ins query | ins p+q+f | pool parse | pool free | pool p+f | pool query | pool p+q+f | default parse | default p+f | ins | pool |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `twitter` | standard | 1.80 | 1.72 | 1.75 | 1.04 | 1.81 | 1.76 | 0.94 | 1.76 | 1.18 | 1.90 | 0.79 | 0.74 | 0/5 | 0/5 |
| `citm` | standard | 1.39 | 1.17 | 1.34 | 1.65 | 1.59 | 1.04 | 0.53 | 1.04 | 1.81 | 1.58 | 0.62 | 0.58 | 0/5 | 1/5 |
| `canada` | standard | 0.81 | 0.95 | 0.82 | 0.33 | 0.86 | 0.86 | 0.47 | 0.86 | 0.30 | 0.82 | 0.89 | 0.89 | 1/5 | 2/5 |
| `github_openapi` | representative | 1.04 | 1.04 | 1.03 | 1.09 | 1.12 | 1.01 | 0.27 | 1.01 | 1.10 | 1.23 | 0.53 | 0.49 | 0/5 | 1/5 |
| `npm_react` | representative | 0.93 | 0.85 | 0.94 | 1.46 | 0.99 | 0.94 | 0.25 | 0.94 | 1.54 | 1.01 | 0.93 | 0.93 | 0/5 | 1/5 |
| `npm_typescript` | representative | 0.69 | 0.00 | 0.66 | 1.23 | 0.60 | 1.10 | 0.29 | 1.10 | 1.20 | 1.02 | 0.62 | 0.58 | 4/5 | 1/5 |
| `npm_webpack` | representative | 0.87 | 0.62 | 0.88 | 0.95 | 0.92 | 0.84 | 0.27 | 0.84 | 0.94 | 0.91 | 0.92 | 0.92 | 1/5 | 1/5 |
| `npm_cli_package_lock` | representative | 1.47 | 1.67 | 1.46 | 0.64 | 1.33 | 1.43 | 0.64 | 1.43 | 0.74 | 1.34 | 0.81 | 0.77 | 1/5 | 2/5 |
| `geojson_geo_countries` | representative | 0.71 | 0.00 | 0.68 | 0.22 | 0.84 | 1.13 | 0.28 | 1.13 | 0.20 | 1.10 | 0.71 | 0.67 | 4/5 | 2/5 |
| `natural_earth_places` | representative | 1.08 | 1.22 | 1.02 | 0.03 | 1.16 | 1.05 | 0.30 | 1.05 | 0.16 | 1.06 | 1.11 | 1.11 | 1/5 | 2/5 |
| `vega_flights` | representative | 1.68 | 1.91 | 1.67 | 0.28 | 1.59 | 1.64 | 0.69 | 1.64 | 0.44 | 1.59 | 1.74 | 1.74 | 1/5 | 2/5 |
| `gemoji_emoji` | representative | 1.14 | 2.09 | 1.14 | 0.04 | 1.30 | 1.18 | 0.91 | 1.18 | 0.37 | 1.35 | 0.74 | 0.72 | 1/5 | 1/5 |

**Status: still not met (0/12 full-pass INSITU and 0/12 full-pass pool;
partial passes 14/60 INSITU and 16/60 pool).** Parse, parse+free and
parse+query+free remain above target on most corpora; query also misses on
several object-heavy corpora in this noisy run. 34KB isolated free saved rerun
minimum is 44 ns native (CPU2, load ~11; earlier CPU2 probe 37 ns; range
37-61 ns under host load) vs 45.9 ns, and O(1) pool free ~30 ns. 5MB peak RSS
saved rerun (`results/evidence_mem_opt3.txt`): native 12184 <= yyjson-default
12188 KB, insitu 11888 <= yyjson-insitu 12168 KB, but pool 12140 vs
yyjson-pool 11848 KB (miss in that rerun; earlier probe 11836 vs 12004 KB).
Validation counts are in EVIDENCE §13.3: check/parity/smoke (parity ASan and
smoke required removing the `-v` cap; full `make test` under the cap failed
only at ASan shadow allocation) and C/compat/testsuite/fuzz gates pass.

## Standard corpora and fairness

The 34KB/5MB tables in this file measure generated fixtures with the original
harness protocol. A separate standard-corpus benchmark
(`tests/bench/bench_corpora.py`, `make bench-corpora`) covers twitter.json,
citm_catalog.json and canada.json plus the 34KB/5MB references with a fairness
configuration matrix (anjson C API baseline/native, AnLang direct, yyjson
native / LTO / INSITU / pool), parse/free split timings, random access,
stringify, peak RSS, checksums and raw round samples. Full results, query
paths, copy/INSITU/allocator semantics and limitations are in
[`docs/VALIDATION.md`](VALIDATION.md).

### Latest recorded round (3 alternating passes x 5 rounds, host load ~6.1-6.6)

Median ratios from the latest `build/bench_corpora.json` run (lower is faster;
a ratio is configuration / yyjson-native for the same corpus; parse is the
parse-includes-input-copy column excluding free, parse+free includes free,
query excludes parse/free, and the access total is parse+query+free; anjson C
API parse includes its input copy, AnLang direct is zero-copy):

| Corpus | C API parse native / -flto | C API parse+free native / -flto | C API query native / -flto | C API parse+query+free native / -flto |
| --- | ---: | ---: | ---: | ---: |
| twitter | 0.756x / 0.768x | 0.712x / 0.719x | 0.522x / 0.549x | 0.716x / 0.747x |
| citm | 0.617x / 0.684x | 0.582x / 0.640x | 0.581x / 0.707x | 0.573x / 0.650x |
| canada | 0.676x / 0.750x | 0.676x / 0.751x | 0.244x / 0.256x | 0.680x / 0.723x |
| 34k | 0.728x / 0.848x | 0.730x / 0.849x | 0.518x / 0.518x | 0.730x / 0.870x |
| 5m | 0.452x / 0.457x | 0.452x / 0.457x | 0.363x / 0.316x | 0.445x / 0.446x |

Fairness configuration ratios from the same run (parse+free / yyjson-native
parse+free; yyjson INSITU and pool columns use their included copy/free
totals):

| Corpus | anjson C API native parse+free | AnLang direct parse+free | yyjson -flto parse+free | yyjson INSITU total | yyjson pool total |
| --- | ---: | ---: | ---: | ---: | ---: |
| twitter | 0.712x | 0.701x | 0.990x | 0.474x | 0.457x |
| citm | 0.582x | 0.553x | 0.909x | 0.471x | 0.468x |
| canada | 0.676x | 0.610x | 0.901x | 1.008x | 0.988x |
| 34k | 0.730x | 0.688x | 0.860x | 1.020x | 1.028x |
| 5m | 0.452x | 0.437x | 0.988x | 0.980x | 0.999x |

On the three real-world standard corpora the C API parse ratio is 0.756x /
0.617x / 0.676x of yyjson native (twitter/citm/canada) and parse+free is
0.712x / 0.582x / 0.676x. Against yyjson -flto the parse ratio is 0.768x /
0.684x / 0.750x; the 34KB fixture is 0.848x parse (0.849x parse+free), the
only standard-corpus C API parse ratio above 0.769x and still about 15% ahead.
The 5MB parse ratios are 0.452x / 0.457x. Query ratios are 0.522x / 0.581x /
0.244x vs yyjson native (0.549x / 0.707x / 0.256x vs -flto) and the
parse+query+free totals are 0.716x / 0.573x / 0.680x vs native. Every
standard-corpus C API parse and query ratio vs yyjson native is <=0.769x.
Root and query checksums are identical across configurations, and peak RSS is
recorded in the same run (C API native 3544 / 5792 / 8676 / 1968 / 12552 KB,
yyjson default 3664 / 6280 / 8832 / 2252 / 12172 KB for
twitter/citm/canada/34k/5m). See VALIDATION.md for per-corpus parse/free/query/
stringify tables, RSS, pool buffer sizes, checksums, raw round samples and run
load averages (`[6.13, 6.17, 6.27]` to `[6.61, 6.27, 6.30]`; the host has
background load, so small ratios are noisy).

### Previous recorded round (kept for traceability; host load `[5.22, 5.56, 5.69]` to `[6.2, 5.73, 5.74]`)

Headline median ratios vs yyjson native (`clang -O3 -march=native`) from the
earlier recorded run (lower is faster; a ratio is configuration /
yyjson-native for the same corpus; parse ratios use parse+free, totals include
free and INSITU copy where applicable; anjson C API parse includes its input
copy, AnLang direct is zero-copy):

| Corpus | anjson C API native parse+free | AnLang direct parse+free | yyjson -flto parse+free | yyjson INSITU total | yyjson pool total |
| --- | ---: | ---: | ---: | ---: | ---: |
| twitter | 0.768x | 0.725x | 0.971x | 0.463x | 0.466x |
| citm | 0.615x | 0.564x | 0.900x | 0.474x | 0.463x |
| canada | 0.684x | 0.607x | 0.935x | 1.002x | 0.997x |
| 34k | 0.748x | 0.686x | 0.824x | 0.977x | 0.987x |
| 5m | 0.450x | 0.417x | 0.978x | 0.989x | 0.994x |

Query (random access) ratios over 12 queries per parse, from the same earlier
run (the query column excludes parse/free; the total column includes
parse+query+free):

| Corpus | C API query / yyjson native | C API total query+parse+free / native | query / yyjson -flto | total / yyjson -flto |
| --- | ---: | ---: | ---: | ---: |
| twitter | 0.641x | 0.775x | 0.591x | 0.786x |
| citm | 0.675x | 0.617x | 0.782x | 0.691x |
| canada | 0.254x | 0.677x | 0.269x | 0.737x |
| 34k | 0.428x | 0.750x | 0.445x | 0.884x |
| 5m | 0.395x | 0.442x | 0.372x | 0.455x |

On the three real-world standard corpora the C API parse+free was 0.768x /
0.615x / 0.684x of yyjson native (twitter/citm/canada). Against yyjson -flto
the C API parse+free was 0.790x / 0.683x / 0.732x (twitter was slightly above
0.769x). Query ratios were 0.641x / 0.675x / 0.254x on twitter/citm/canada;
the twitter access-mode parse+query+free total was 0.775x, marginally above
0.769x in that run. The 34KB/5MB fixture parse+free ratios were 0.748x /
0.450x (the 34KB -flto ratio was 0.908x).

## Dense-parser third round (34KB target status)

Target: 34KB dense DOM parse ≥30% ahead of C yyjson in the same native
profile, without regressing the other seven dimensions or peak RSS.
**Status: target met in the main native profile.** Three complete passes of
five rounds each on `taskset -c 0` give **+32.45%** median advantage for 34KB
DOM parse (`21.940` vs `32.477 µs`; paired per-pass median **+31.96%**, range
`+31.44%` to `+32.44%`), with **all eight dimensions ≥30%** and RSS lower than
C. The baseline profile also improved from +9.3% to **+29.29%** median
(`23.352` vs `33.026 µs`; paired per-pass median `+27.90%`, host-load
sensitive).

### 8-dimension third-round table (three passes × five rounds, `taskset -c 0`)

Values are min / median of the three per-pass medians; advantage is computed
from the medians shown. `C/anjson` is the median speed ratio against the C
control in the same profile.

| Dimension | Native anjson min / med | C native min / med | Native adv. | C/anjson | Baseline anjson min / med | C baseline min / med | Baseline adv. | ≥30% native? |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :---: |
| 34KB dense DOM parse+free+queries | 19.151 / 21.940 µs | 28.145 / 32.477 µs | **+32.45%** | 1.48x | 20.586 / 23.352 µs | 28.553 / 33.026 µs | +29.29% | yes |
| 5MB DOM parse+free+queries | 727.354 / 740.808 µs | 2533.368 / 2641.166 µs | **+71.95%** | 3.57x | 760.756 / 789.090 µs | 2496.584 / 2582.551 µs | +69.45% | yes |
| Path queries (100k × 6 mixed) | 107.8 / 110.0 ns/mix | 304.5 / 306.4 ns/mix | **+64.10%** | 2.78x | 104.7 / 105.0 ns/mix | 315.6 / 315.7 ns/mix | +66.74% | yes |
| `minify_or` | 21.29 / 22.20 µs/op | 141.48 / 147.41 µs/op | **+84.94%** | 6.64x | 23.00 / 23.79 µs/op | 127.18 / 127.92 µs/op | +81.40% | yes |
| `pretty_or(indent=2)` | 116.51 / 120.65 µs/op | 216.17 / 218.24 µs/op | **+44.72%** | 1.81x | 116.77 / 121.26 µs/op | 203.34 / 213.13 µs/op | +43.10% | yes |
| `escape` | 47.36 / 47.62 µs/op | 89.08 / 91.55 µs/op | **+47.98%** | 1.92x | 49.96 / 51.60 µs/op | 80.06 / 80.13 µs/op | +35.60% | yes |
| `quote` | 49.38 / 50.00 µs/op | 91.40 / 92.78 µs/op | **+46.11%** | 1.86x | 51.67 / 52.42 µs/op | 84.24 / 84.24 µs/op | +37.77% | yes |
| `unescape_or` | 45.83 / 46.27 µs/op | 64.19 / 66.41 µs/op | **+30.33%** | 1.44x | 44.13 / 45.15 µs/op | 59.76 / 68.71 µs/op | +35.79% | yes |

Notes: the host has background load (passes drift by up to ~20%); paired
per-pass advantages for `unescape_or` were `+31.2% / +30.3% / +26.3%` native
(median `+30.33%`) and `+35.8% / +38.2% / +23.6%` baseline. Query and writer
code paths were unchanged this round; their variation tracks host load. The
baseline 34KB row is just under 30% in this run, while the main native profile
meets the target.

### DOM parse and validation detail (three-pass min / median)

| Input | Workload | Profile / backend | min µs | median µs | min ns/B | median ns/B |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| 34KB | DOM parse+free+queries | AnLang native | 19.151 | 21.940 | 0.558 | 0.640 |
| 34KB | DOM parse+free+queries | C yyjson native | 28.145 | 32.477 | 0.821 | 0.947 |
| 34KB | DOM parse+free+queries | AnLang baseline | 20.586 | 23.352 | 0.600 | 0.681 |
| 34KB | DOM parse+free+queries | C yyjson baseline | 28.553 | 33.026 | 0.833 | 0.963 |
| 5MB | DOM parse+free+queries | AnLang native | 727.354 | 740.808 | 0.145 | 0.148 |
| 5MB | DOM parse+free+queries | C yyjson native | 2533.368 | 2641.166 | 0.507 | 0.528 |
| 5MB | DOM parse+free+queries | AnLang baseline | 760.756 | 789.090 | 0.152 | 0.158 |
| 5MB | DOM parse+free+queries | C yyjson baseline | 2496.584 | 2582.551 | 0.499 | 0.517 |
| 34KB | validation (no DOM) | AnLang native | 80.845 | 90.638 | 2.357 | 2.643 |
| 34KB | validation (no DOM) | C validate native | 61.832 | 62.139 | 1.803 | 1.812 |
| 5MB | validation (no DOM) | AnLang native | 880.180 | 925.878 | 0.176 | 0.185 |
| 5MB | validation (no DOM) | C validate native | 5217.084 | 5411.015 | 1.043 | 1.082 |

Validation code was unchanged this round; its host-load noise is large
(paired per-pass median: 34KB **-30.75%**, 5MB **+82.89%**). Baseline
validation paired medians are **-36.34%** (34KB) and **+83.16%** (5MB).

### Peak RSS, stripped binary size and compile time

| Dimension | anjson native | anjson baseline | C yyjson native |
| --- | ---: | ---: | ---: |
| Peak RSS 34KB | 1548 KB (passes 1548/1548/1612) | 1548 KB | 1804 KB (range 1744–1884) |
| Peak RSS 5MB | 7112 KB (range 6968–7112) | 7112 KB | 11696 KB (range 11632–11696) |
| Stripped binary `dom` (KB) | 38.3 | 38.3 | 314.4 |
| Stripped binary `query` (KB) | 42.3 | 42.3 | 322.4 |
| Compile time median (ms) | 1784.6 (`dom`) / 1973.4 (`query`) | 1720.1 (`dom`) | 7227.9 (`clang -O3 -march=native` + yyjson) |

RSS is lower than C in both inputs and does not regress versus the previous
round (previous 34KB median 1548 KB, 5MB 7172 KB).

### What changed this round

- **Raw arena node writes.** `parse_doc_fast` obtains the arena data address
  once (`vec.data_addr_u32`) and writes 4×u32 nodes as two packed `u64` stores
  through `(unsafe (ptr.from_u64 ...))`/`ptr.offset`/`ptr.store`, tracking the
  node count and write address locally and syncing header length for fallback
  paths. The string-array helper uses the same layout.
- **Speculative quote scanning and validation overlap.** Key/string scans
  compute the quote-only mask on the critical path and validate
  backslash/control/high bytes in a parallel mask; a clean 32-byte quote
  window is cached and reused across adjacent keys, string values and the
  string-array fast path. Non-clean windows and tails fall back to the full
  `str.find_special`/complex-string paths.
- **Lower-latency token loops.** The after-value path looks two bytes ahead
  past commas with one `load_u16_le_unchecked`; the string-array fast path
  pairs quotes by clearing lowest set bits (`BLSR`/`TZCNT`); container
  state/counters are `u32`; redundant empty-container checks were removed.
- **Attempts kept out:** SWAR/`count_digits8_unchecked` number parsing,
  two-`u32`-store nodes, and 64-byte quote windows were measured and rejected
  (higher Ir and/or wall time).

### Callgrind evidence and remaining bottlenecks

Profiles: `valgrind --tool=callgrind` on the 34KB input (`20` timed iterations
after `2` warmups, `dom_inproc`). Instruction count is nearly flat because the
round targeted critical-path latency and branch overlaps; wall time improved
despite slightly higher query/cache bookkeeping:

| Metric | Second round (HEAD before) | Third round final | Delta |
| --- | ---: | ---: | ---: |
| `parse_result` self Ir per parse | 252,648 | 251,720 | **-0.37%** |
| Callgrind branch-sim mispredicts per parse (parse_result) | 3,752 | 2,568 | **-31.5%** |
| Runtime 34KB native median vs C native | +9.3% | **+32.45%** | +23.2 pp |

Remaining bottlenecks (measured, not hidden):

1. **Value dispatch and digit loops dominate instruction count.** The
   four-way value dispatch (string/number/container/literal) still uses
   data-dependent conditional branches (~2.3 branches/value), and the unrolled
   number loop is cheaper in both Ir and wall time than
   `count_digits8_unchecked` + `parse_digits8_unchecked` (which added ~19k Ir
   and ~15% wall in an earlier prototype).
2. **Bitstream/block tokenizer overhead.** Hardware `vpshufb` is available in
   the `--cpu native` profile, but a 32-byte block mask with per-token bit
   shifts/clears/reloads added more scalar overhead/latency than the existing
   16-byte `str.find_special` path for short keys and strings; the profitable
   use is the cached clean quote window combined with parallel bad-mask checks.
3. **Writer hot paths are unchanged** (`unescape_or` is the closest dimension
   at +30.3% median under `-O3 -march=native`), and the baseline 34KB row is
   host-load sensitive (+27.9% to +30.5% paired). A branchless dispatch or a
   fused tokenizer/arena-write primitive would be needed for a larger margin.

## Dense-parser second round (historical)

Target: 34KB dense DOM parse ≤19.0 µs and ≥30% ahead of C yyjson, without
regressing the other seven dimensions or peak RSS. **Status: target not met.**
The 34KB dense parse improved from **+6.5% vs C yyjson** on the same host
before this round (`31.33/32.12 µs` vs `34.17/34.35 µs`, and briefly `+0–1%` in
the previous report) to **+9.3%** after this round (`30.28/30.42 µs` vs
`33.06/33.54 µs` median of three passes; range `+7.2%` to `+10.5%`). Seven of
the eight benchmark dimensions remain ≥30% ahead of their C controls and RSS
stays lower than C; see the tables below.

### 8-dimension before/after comparison

Positive advantage means anjson is faster than the C control; medians are taken
over three passes of 5 rounds each on `taskset -c 0`.

| Dimension | Previous round (advantage) | This round min / median | C control min / median | New advantage | ≥30%? |
| --- | ---: | ---: | ---: | ---: | :---: |
| 34KB dense DOM parse+free+queries | +0.4% (`25.5` vs `25.4 µs`; same-host HEAD `+6.5%`) | 30.278 / 30.423 µs | 33.064 / 33.537 µs | **+9.29%** | no |
| 5MB DOM parse+free+queries | +68.6% | 834.624 / 853.676 µs | 2792.667 / 2844.609 µs | **+69.99%** | yes |
| Path queries (100k × 6 mixed) | +66.7% | 117.8 / 118.7 ns/mix | 352.2 / 364.5 ns/mix | **+67.43%** | yes |
| `minify_or` | +74.7% | 33.3 / 33.7 µs/op | 141.4 / 148.7 µs/op | **+77.3%** | yes |
| `pretty_or(indent=2)` | +36.0% | 139.3 / 140.8 µs/op | 226.1 / 227.8 µs/op | **+38.2%** | yes |
| `escape` | +38.8% | 49.3 / 51.0 µs/op | 81.5 / 84.1 µs/op | **+39.4%** | yes |
| `quote` | +34.4% | 53.3 / 53.6 µs/op | 84.0 / 86.5 µs/op | **+38.0%** | yes |
| `unescape_or` | +33–43% | 43.8 / 45.6 µs/op | 70.1 / 71.9 µs/op | **+36.6%** | yes |
| Peak RSS 34KB (lower is better) | 1544 vs 1708–1920 KB | 1548 KB (range 1404–1548) | 1720 KB (range 1708–1808) | **lower** | — |
| Peak RSS 5MB (lower is better) | ~7.0 vs 11.5 MB | 7172 KB (range 7112–7176) | 11696 KB (range 11684–11824) | **lower** | — |

The writer/query/RSS dimensions do not execute the minified fast parser and
were unchanged by this round's code; their advantage varies only with host
noise. One `unescape_or` pass was an outlier under host load (`76.6` vs
`82.1 µs/op`); the median of the three passes is reported above and every
pass kept byte-for-byte parity with the C control.

### DOM parse and validation detail (median-of-pass-medians)

| Input | Workload | Backend | min µs | median µs | min ns/B | median ns/B |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| 34KB | DOM parse+free+queries | AnLang native | 30.278 | 30.423 | 0.883 | 0.887 |
| 34KB | DOM parse+free+queries | C yyjson | 33.064 | 33.537 | 0.964 | 0.978 |
| 5MB | DOM parse+free+queries | AnLang native | 834.624 | 853.676 | 0.167 | 0.171 |
| 5MB | DOM parse+free+queries | C yyjson | 2792.667 | 2844.609 | 0.559 | 0.569 |
| 34KB | validation (no DOM) | AnLang native | 89.372 | 90.162 | 2.606 | 2.629 |
| 34KB | validation (no DOM) | C validate | 70.578 | 71.284 | 2.058 | 2.078 |
| 5MB | validation (no DOM) | AnLang native | 995.120 | 1006.555 | 0.199 | 0.201 |
| 5MB | validation (no DOM) | C validate | 5753.771 | 5848.183 | 1.151 | 1.170 |

Relative results: 34KB DOM parse **+9.29%** median (`+8.43%` min), 5MB DOM
parse **+69.99%** median (`+70.11%` min), 34KB validation **-26.48%** median,
5MB validation **+82.79%** median.

### Peak RSS, stripped binary size and compile time

| Dimension | anjson native | C yyjson / clang |
| --- | ---: | ---: |
| Stripped binary `dom` (KB) | 38.3 | 290.4 |
| Stripped binary `query` (KB) | 38.3 | 294.4 |
| Compile time median (ms) | 1712.2 (`dom`) / 1992.3 (`query`) | 6974.3 (`clang -O2` + yyjson) |

## Callgrind Ir evidence and remaining bottleneck

Profiles were collected with `valgrind --tool=callgrind` on the 34KB input
(`200` timed iterations after warmup, `dom_inproc`). The same-host HEAD
baseline and the final source both execute the fast minified parser:

| Metric | HEAD before round | Final | Delta |
| --- | ---: | ---: | ---: |
| `parse_result` self Ir per parse | 267,293 | 252,648 | **-5.48%** |
| Total program Ir per parse (incl. free/queries/startup) | 270,314 | 255,667 | -5.42% |
| C yyjson `yyjson_read_opts` Ir per parse | — | ~382,000 | — |
| Callgrind branch-sim mispredicts per parse | 4,006 (2,745 cond + 1,261 ind) | 3,752 (3,742 cond + 10 ind) | -6.3% |

The largest remaining `parse_result` components in instruction-level
callgrind (final parser, ~253k Ir/parse total):

| Region | Ir/parse | Share |
| --- | ---: | ---: |
| Object key scan (`find_special` + bounds + colon/value decode) | ~68.1k | 26.9% |
| After-value loop + separator + container close | ~43.1k | 17.0% |
| Number token parse/finalize | ~35.0k | 13.8% |
| String-array fast path (setup + loop + close) | ~32.5k | 12.8% |
| Value dispatch | ~18.3k | 7.2% |
| String value scan + node write | ~18.5k | 7.3% |
| Container open / array open | ~19.5k | 7.7% |
| Boolean/null literals | ~8.0k | 3.2% |

What was changed this round:

- Streamlined the minified fast parser loop: removed the `mode` flag, cached
  the expected close character, folded the close-chain/comma handling into an
  inner after-value loop, and combined the key closing-quote/colon check into
  one 16-bit comparison.
- Replaced the value-dispatch jump table (an indirect branch that callgrind
  simulated as 100% mispredicted) with a masked bracket check and direct
  branches.

What limits further progress with the available primitives:

1. **Key/value scanning is still per-token.** `str.find_special` scans one
   16-byte block per key/string and returns only a position. A block-level
   tokenizer would save repeated bounds/verify overhead, but the required
   hardware nibble shuffle is unavailable: `simd.shuffle_u8` lowers to
   `anl_simd_shuffle16_scalar` (a scalar loop, not `pshufb`/`vpshufb`), and
   `anlangc build` defaults to the baseline CPU profile (u8x32 splits into two
   SSE2 lanes). A 32B/64B tokenizer without hardware shuffle performs the same
   ~13 SIMD instructions per 16 bytes as the current per-string scan.
2. **No explicit-index unchecked 4×u32 node store or cached arena pointer.**
   `vec.append_u32_4_unchecked` keeps the node payload compact (two 64-bit
   stores) but updates the vector header length on every node;
   `vec.set_u32_unchecked` reloads the data pointer per word (tested: +15.8k
   Ir/parse), and `vec.write_u32_5` adds a capacity check and packed-argument
   overhead (tested: +29k Ir/parse). Exposing a `vec.write_u32_4_unchecked`
   (or raw data pointer) that writes at an explicit index without touching the
   header would allow local-length batching and remove the store→load header
   length chain.
3. **Number parsing has no faster primitive path.** `str.parse_digits8` lowers
   to a SWAR check plus an indirect jump table and costs ~45 instructions for
   3 digits; the existing unrolled digit loop is already ~35 instructions for
   a 3-digit integer. SWAR-u32 attempts regressed both Ir and wall time.
4. **Sequential latency and conditional dispatch.** Each key/value advances
   `pos` through a serial chain: 16-byte load → compares → `movemask` →
   `ctz`/`tzcnt` → scalar colon load → next token. The remaining value-dispatch
   branches are data-dependent (mixed number/string/bool/array/object
   sequences) and account for most of the remaining conditional
   mispredictions; there is no branchless dispatch/call primitive in AnLang.

## C ABI / FFI overhead (`tests/bench/bench_cabi_ffi.py`)

This benchmark measures the cost of crossing the AnLang <-> C boundary on the
same fixtures and workloads used above. Run it with:

```sh
make bench-cabi
# or, with yyjson sources available via JSON_LIBS_DIR:
python3 tests/bench/bench_cabi_ffi.py
```

Configurations (each built into a temporary directory; `build/libanjson.so`
comes from `make lib`):

1. **C -> anjson C API** — `tests/bench/cabi/c_anjson.c`, includes
   `include/anjson.h`, links `build/libanjson.so` (clang `-O3 -march=native`).
2. **AnLang -> anjson C API (FFI)** — `tests/bench/cabi/anl_anjson_ffi.anl`
   with `anjson.anlbind`, emitted by `anlangc ffi-emit-llvm` and linked with
   `clang -O2 -march=native`, `libanlangrt.a` and `-lanjson`. Input JSON and
   the 10 path strings are built once outside the timed loop with `bytes.new` +
   `bytes.append_str`; `bytes.data_addr`/`bytes.len` supply `(ptr, len)` to
   safe wrappers that use `(unsafe ...)` around `ptr.from_u64` and
   `call.extern`.
3. **C -> yyjson native** — `tests/bench/cabi/c_yyjson.c`, directly includes
   `yyjson.h` and uses inline API plus handwritten traversal (`clang -O3
   -march=native`, `yyjson.c` compiled separately).
4. **AnLang -> yyjson bridge (FFI)** — `tests/bench/cabi/yyjson_bridge.c`
   exports plain functions (`yyjson_bridge_read/free/query_*`) that wrap
   yyjson's header-inline API and implement the same `/`-path query semantics;
   `anl_yyjson_ffi.anl` + `yyjson_bridge.anlbind` call them through
   `ffi-emit-llvm` (linked statically with `yyjson_bridge.o` + `yyjson.o` +
   `libanlangrt.a`).
5. **C -> yyjson bridge** — `tests/bench/cabi/c_yyjson_bridge.c` calls the same
   bridge functions directly from C, separating the bridge/path-walking cost
   from AnLang FFI overhead.
6. **AnLang -> anjson direct** — `anl_anjson_direct.anl` imports `src/anjson.anl`
   and calls `parse_result`/`path_*` in-process (`anlangc build --cpu native`),
   as a reference column without C ABI wrapping.

Workloads (identical checksums are enforced per run; a mismatch exits
non-zero):

- **W1** — 34KB dense document parse + free (`anjson_parse`/`anjson_free`,
  `yyjson_read`/`yyjson_doc_free`).
- **W2** — 34KB dense document parse + 10 path queries + free. Queries cover
  object/array/nested paths and `u64`/`i64`-sized numbers, `real`, `bool`,
  string, container length and type lookups:
  `items/123/id` (u64), `items/7/name` (string length), `items/12/active`
  (bool), `items/42/score` (f64), `items` (len), `items/5/meta/ok` (type),
  `items/100/meta/x` (u64), `items/5/tags` (len), `count` (u64),
  `items/249/meta/note` (string length). The summed query checksum is `949` per
  iteration.
- **W3** — 5MB mixed document parse + free.

Protocol: `taskset -c 0`, 1000 iterations (34KB W1/W2, 50 warmup) and 10
iterations (5MB W3, 2 warmup), 3 alternating passes of 5 timed rounds each.
The reported numbers are min and median over all 15 round samples (ns per
workload iteration). `make lib` builds `libanjson.so` with the toolchain's
default baseline CPU profile; the C/AnLang FFI programs are compiled with
`-O2/-O3 -march=native` and the direct-module reference with
`anlangc build --cpu native`.

Host load average during the recorded run: `[5.42, 5.49, 5.43]` at start and
`[5.52, 5.50, 5.44]` at end (1/5/15-minute). The host had background load, so
absolute times and small (<5%) ratios are noisy; checksums were checked on
every run and all configurations matched.

### Results (ns per workload iteration, min / median)

Checksums are `ok/query_sum` for the final timed round (all configs matched).

| Workload | Configuration | min ns/op | median ns/op | checksum |
| --- | --- | ---: | ---: | ---: |
| W1 34KB parse+free | C -> anjson C API | 23970.98 | 24376.15 | 1000/1000 |
| W1 34KB parse+free | C -> yyjson native | 30702.19 | 31359.52 | 1000/1000 |
| W1 34KB parse+free | C -> yyjson bridge | 31179.37 | 31740.91 | 1000/1000 |
| W1 34KB parse+free | AnLang -> anjson C API (FFI) | 23908.31 | 24073.58 | 1000/1000 |
| W1 34KB parse+free | AnLang -> yyjson bridge (FFI) | 32673.38 | 33341.17 | 1000/1000 |
| W1 34KB parse+free | AnLang -> anjson direct | 20826.87 | 21290.39 | 1000/1000 |
| W2 34KB parse+10 queries+free | C -> anjson C API | 27622.13 | 27816.98 | 1000/949000 |
| W2 34KB parse+10 queries+free | C -> yyjson native | 33626.17 | 34057.35 | 1000/949000 |
| W2 34KB parse+10 queries+free | C -> yyjson bridge | 33736.26 | 34613.26 | 1000/949000 |
| W2 34KB parse+10 queries+free | AnLang -> anjson C API (FFI) | 27575.64 | 27694.08 | 1000/949000 |
| W2 34KB parse+10 queries+free | AnLang -> yyjson bridge (FFI) | 35705.32 | 36077.43 | 1000/949000 |
| W2 34KB parse+10 queries+free | AnLang -> anjson direct | 23581.42 | 23725.63 | 1000/949000 |
| W3 5MB parse+free | C -> anjson C API | 1238205.70 | 1277330.80 | 10/10 |
| W3 5MB parse+free | C -> yyjson native | 2638527.00 | 2702279.60 | 10/10 |
| W3 5MB parse+free | C -> yyjson bridge | 2630632.70 | 2659384.30 | 10/10 |
| W3 5MB parse+free | AnLang -> anjson C API (FFI) | 1253543.60 | 1313650.70 | 10/10 |
| W3 5MB parse+free | AnLang -> yyjson bridge (FFI) | 2627126.60 | 2742895.10 | 10/10 |
| W3 5MB parse+free | AnLang -> anjson direct | 820778.80 | 860521.70 | 10/10 |

### Derived ratios (numerator / denominator, median unless noted)

| Ratio | W1 min / med | W2 min / med | W3 min / med | Interpretation |
| --- | ---: | ---: | ---: | --- |
| AnLang->anjson / C->anjson (`ffi_overhead_anjson`) | 0.997 / 0.988 | 0.998 / 0.996 | 1.012 / 1.028 | AnLang FFI call overhead is within noise of a direct C call (~0-3%), dominated by parse |
| AnLang->yyjson bridge / C->yyjson bridge (`ffi_overhead_yyjson_bridge`) | 1.048 / 1.050 | 1.058 / 1.042 | 0.999 / 1.031 | Same bridge code behind an AnLang FFI boundary; ~0-5% |
| C->yyjson bridge / C->yyjson native (`yyjson_bridge_overhead`) | 1.016 / 1.012 | 1.003 / 1.016 | 0.997 / 0.984 | Bridge/path-walking cost is ~0-2% for these workloads |
| AnLang->yyjson bridge / C->yyjson native | 1.064 / 1.063 | 1.062 / 1.059 | 0.996 / 1.015 | Combined bridge + FFI vs yyjson inline API |
| C->anjson / C->yyjson native | 0.781 / 0.777 | 0.821 / 0.817 | 0.469 / 0.473 | anjson C ABI is faster than yyjson native (parse dominates) |
| AnLang->anjson / AnLang->yyjson bridge | 0.732 / 0.722 | 0.772 / 0.768 | 0.477 / 0.479 | Language-side comparison through the same FFI style |
| AnLang->anjson C ABI / AnLang->anjson direct | 1.148 / 1.131 | 1.169 / 1.167 | 1.527 / 1.527 | C ABI wrapping cost relative to in-process `anjson.anl` |
| AnLang->anjson direct / C->yyjson native | 0.678 / 0.679 | 0.701 / 0.697 | 0.311 / 0.318 | Pure AnLang module vs yyjson native reference |

### Explanation and bottlenecks

- **Parse dominates every workload.** W1/W2 are ~24-36 µs/op on the 34KB
  document and W3 is ~0.82-2.74 ms/op on the 5MB document; the FFI boundary
  (2 calls in W1/W3, 12 in W2) is a few dozen nanoseconds per call and is not
  measurable against parse at this granularity. The observed AnLang/C ratios
  for anjson are ~1.0, consistent with the FFI boundary being negligible.
- **Path query cost.** W2 adds ~3.4 µs for 10 queries in the C/AnLang anjson
  C ABI columns (`~340 ns/query` including the C API's temporary path-buffer
  copy via `bytes.new_from_raw`), ~2.4 µs in the direct AnLang column
  (`~240 ns/query`), and ~2.7-2.9 µs in the yyjson bridge columns
  (`~270-290 ns/query` for `/`-path walking and typed getters). Path buffers
  and their `(ptr, len)` pairs are prepared once outside the timed loop, so
  the cost is the lookup itself, not string construction.
- **C ABI wrapper overhead vs direct module.** The C API copies the input bytes
  (`anjson_parse` owns a private copy) and maintains the opaque handle carrier,
  so W3 (5MB) costs ~1.53x the direct module (`1238` vs `821 µs`), while 34KB
  is ~1.13-1.17x. Part of the 34KB difference is also that `libanjson.so` from
  `make lib` uses the toolchain baseline CPU profile while the direct column
  uses `--cpu native`.
- **yyjson bridge.** yyjson's public API is largely `yyjson_api_inline` /
  macros, so AnLang FFI needs the thin `yyjson_bridge.c` shim. Calling the same
  shim from C is within ~2% of yyjson's native inline API on W1/W3, and
  AnLang->bridge adds only ~0-5%, confirming that the FFI boundary itself is
  cheap; the remaining difference vs C->yyjson native is the generic path
  walker and lack of cross-TU inlining in the bridge.
- **Limitations.** Measurements are one run on a host with background load
  (load average ~5.5), so absolute times drift and small ratios are noisy.
  `bench_cabi_ffi.py` records `load_avg_start`/`load_avg_end` and raw round
  samples in `build/bench_cabi_ffi.json`. Only Linux ELF x86-64 is covered.
  The yyjson columns are skipped when yyjson sources are unavailable; the
  script reports that explicitly. `libanjson.so` is built with `make lib`'s
  default baseline profile.

## Cross-language validation benchmark (`tests/bench/bench_json.py`)

34,297-byte document × 100 iterations; `anlang` is strict validation only,
`anlang-native-dom` builds the DOM; all rows verify their expected output:

| Toolchain | Run ms | Compile ms | Binary KB | Status |
| --- | ---: | ---: | ---: | --- |
| anlang | 12.419 | 832.952 | 20.7 | ok |
| anlang-native-dom | 4.677 | 1636.827 | 41.3 | ok |
| C/clang | 9.671 | 209.844 | 16.2 | ok |
| C/gcc | 7.407 | 158.406 | 16.0 | ok |
| C++/clang++ | 9.853 | 222.478 | 16.2 | ok |
| C++/g++ | 8.505 | 238.211 | 16.0 | ok |
| Rust/rustc | - | - | - | compile failed (linker under 2 GiB vmem cap) |
| Go/go | - | - | - | skipped (toolchain missing) |
| Python | 85.629 | 74.746 | 0.0 | ok |

AnLang rows were built with `--cpu native`; C/C++ rows use
`-O3 -march=native`. The run was executed under the 2 GiB virtual-memory
benchmark cap; `rustc` failed while linking via `cc` under that cap (it passed
in earlier uncapped runs), so its row is reported as failed. Optional jsoncpp
and nlohmann/json rows appear only when `JSON_LIBS_DIR` contains
`jsoncpp/include` + `jsoncpp-build/lib/libjsoncpp.a` or `nlohmann/json.hpp`.
The measurement host has background load; treat absolute times as
order-of-magnitude and relative comparisons measured in one pass.

## Semantic parity gate

`tests/json_native_parity.py` builds the generated corpus into a native binary
and compares its stdout byte-for-byte against the reference interpreter over
113 cases (30 generated documents + edge cases), including error offsets,
`value_type`, every `path_*` accessor, 2000- and 10000-level nesting, and 1000
parse/free reuse cycles under ASan leak checks:

```sh
python3 tests/json_native_parity.py
# json native parity ok: 113 cases, deep=2000/10000, reuse=1000
```

Additional smoke suites (`json_smoke.py`, `json_corpus.py` with 43 cases,
`json_query_smoke.py`, `json_writer_smoke.py`, `json_unescape_smoke.py`,
`json_pointer_smoke.py`) all pass.

## Historical context

These files were extracted from the AnLang standard library `std.json`, which
replaced its earlier yyjson C backend after this pure-AnLang implementation
passed the parity gate. Previous rounds optimized the validator, SIMD string
scanning, an 8-slot path cache, a size-tiered node arena, 16-byte SIMD writer
scans, `bytes.*` compact output buffers, and `unescape_or` control-byte fast
paths, then added the minified DOM fast path, string-array SIMD path, fast
number/literal parsing, unchecked node arena writes, dense key/array/dispatch
tuning, loop/close restructuring, and removal of the value-dispatch indirect
jump. The third round added raw arena node stores, speculative quote scans
overlapped with byte validation, a cached 32-byte clean quote window shared by
keys/strings/string arrays, string-array quote-pair bit clearing, and
after-value comma lookahead, reaching +32.45% on the 34KB native dimension.
