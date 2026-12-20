# anjson Benchmark Report

## Environment and compiler flags

- Machine: Intel(R) Core(TM) Ultra 5 125H (Linux 6.14.0-37-generic, x86_64)
- clang: Ubuntu clang 18.1.3 (1ubuntu1)
- AnLang toolchain snapshot: `/home/zwy/projects/anjson-refs/toolchain/anlangc`
  with stdlib `/home/zwy/projects/anjson-refs/toolchain/std` and
  `libanlangrt.a` next to `anlangc`
- `anlangc build` compiles the generated LLVM IR with clang `-O2` (default
  baseline CPU profile)
- CPU pinning: `taskset -c 0` (the measurement host has background load, so
  absolute times drift between runs; each reported figure is the median of the
  per-pass medians from three complete passes, with min and range noted)
- Inputs: deterministic 34,297-byte nested document (250 items) and a
  script-generated 5,000,000-byte mixed long-string/array/number document
- Python 3 drives the harnesses; C/C++ controls use clang/gcc `-O2`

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

Artifacts are written under `build/`: `bench_dom_parity.json`,
`bench_json_dimensions.json`, and the temporary `json_bench.json` (removed by
the script).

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

## Dense-parser second round (34KB target status)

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

## Cross-language validation benchmark (`tests/bench/bench_json.py`)

34,297-byte document × 100 iterations; `anlang` is strict validation only,
`anlang-native-dom` builds the DOM; all rows verify their expected output:

| Toolchain | Run ms | Compile ms | Binary KB | Status |
| --- | ---: | ---: | ---: | --- |
| anlang | 12.681 | 676.432 | 20.7 | ok |
| anlang-native-dom | 5.905 | 1581.699 | 41.3 | ok |
| C/clang | 8.913 | 161.149 | 16.2 | ok |
| C/gcc | 10.943 | 130.331 | 16.1 | ok |
| C++/clang++ | 9.473 | 224.040 | 16.2 | ok |
| C++/g++ | 8.468 | 262.904 | 16.0 | ok |
| Rust/rustc | 7.533 | 500.182 | 4398.0 | ok |
| Go/go | - | - | - | skipped (toolchain missing) |
| Python | 66.162 | 68.220 | 0.0 | ok |

Optional jsoncpp and nlohmann/json rows appear only when `JSON_LIBS_DIR`
contains `jsoncpp/include` + `jsoncpp-build/lib/libjsoncpp.a` or
`nlohmann/json.hpp`. The measurement host has background load; treat absolute
times as order-of-magnitude and relative comparisons measured in one pass.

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
jump.
