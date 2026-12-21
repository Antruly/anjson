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

## DOM access, iteration and RFC 6901 JSON Pointer C ABI (`tests/bench/bench_dom_access.py`)

Measured with `tests/bench/bench_dom_access.py` (shared C harness
`tests/bench/cabi/dom_access_bench.c`, compiled twice: `-DUSE_ANJSON` against
`build/libanjson.so`, and against reference yyjson 0.13.0). Inputs are the 12
standard + representative corpora from `tests/bench/evidence/manifest.json`
(SHA-256 and byte-size verified before running; the two `stress` fixtures are
excluded). Each corpus uses 20-50 JSON Pointer paths (resolving paths plus 5
misses, including `~0`/`~1` syntax and escaped-key hits where present), 6-8
fixed access ops, and identical iteration counts for both libraries; whole-doc
iteration (`obj`/`arr`) uses the manifest's `bench.iters` per corpus (15/8/5/
1/2/1/2/10/1/3/10/10) and warmup, `ptr` uses ~2040 path-set iterations/round,
`acc` 15,000 op-set iterations/round. Checksums for every mode are required to
be identical between anjson and yyjson and stable across all passes/rounds.

Protocol: 3 alternating passes x 15 timed rounds (45 raw samples per cell);
odd passes reverse library order; pinned with `taskset` to one P-core (CPU
6 selected). Host load average `[9.51, 8.94, 8.98]` to
`[10.32, 9.33, 9.12]` (shared host background load). Absolute values drift
between runs; min/median/p10/p90 are computed from all recorded rounds over
raw per-round values, with no round discarded.

Build: `anlangc build --shared src/capi.anl -o build/libanjson.so` (default
profile); C drivers `clang -std=c11 -O3 -march=native`. SHA-256 of recorded
artifacts: `libanjson.so` `172dae6814571b7a01e0f0facdf8b65de99aec29dfc78ea74660bd7d3945cf7e`,
`include/anjson.h` `6a947afd18d779cb8c401fd00d43a12dcb8dd68f074d9618ceaff1817d9a95ec`,
`src/capi.anl` `4455f8e994ce7b85193687e74ce5b3d70e8e12029b3676c4f8882f4443d5fc7f`,
`yyjson.c` `21d00e51fa0bed0b00d39961452d848339cd04a08e11bb77733362855942bcfa`, `yyjson.h`
`6ac4480073ffab1f7ddc986dce4861c46801bc82a29e96975f4ce0f1c0cd8b4a`. Compilers: `Ubuntu clang version 18.1.3 (1ubuntu1)`;
`anlangc 0.1.0` (`anlangc` sha256
`b61771e908b6d15a9b26bef1e0b7dac0e750958c56503115e8a54e550b4afa8f`).

Raw files: `results/dom_access_evidence.json` (sha256 `c5f6db669676011f4433c9c4c1b7a0693ccff82ec0f66e4ba50a97c8eb21314c`) and
`results/dom_access_evidence_samples.csv` (4,320 raw round rows; sha256
`fa6731e936a7ab8885ba8d3d00e248ae9f9eacdd2575d254f1a681022ae09919`). Units are nanoseconds per work unit (one path get for `ptr`, one
whole-document traversal for `obj`/`arr`, one 8-op access set for `acc`);
lower is faster. Target ratio `anjson/yyjson <= 0.769x`.

| corpus | mode | anjson min/med/p10/p90 ns | yyjson min/med/p10/p90 ns | ratio min/med | target |
| --- | --- | --- | --- | --- | --- |
| `twitter` | ptr | 24.70 / 26.00 / 25.00 / 35.60 | 73.61 / 78.19 / 73.90 / 105.01 | 0.336 / 0.333 | PASS |
| `twitter` | obj | 27778.07 / 28678.60 / 28175.64 / 31527.60 | 45165.80 / 48458.33 / 45699.67 / 82481.95 | 0.615 / 0.592 | PASS |
| `twitter` | arr | 24173.87 / 26669.47 / 25642.37 / 27640.11 | 41733.07 / 42636.20 / 41987.37 / 47912.61 | 0.579 / 0.626 | PASS |
| `twitter` | acc | 88.14 / 91.83 / 88.91 / 187.67 | 619.91 / 655.76 / 620.76 / 725.25 | 0.142 / 0.140 | PASS |
| `citm` | ptr | 27.40 / 29.48 / 28.07 / 34.39 | 77.44 / 85.69 / 77.60 / 113.93 | 0.354 / 0.344 | PASS |
| `citm` | obj | 135206.38 / 145958.62 / 140784.83 / 151450.58 | 177999.62 / 338113.38 / 189704.45 / 354252.65 | 0.760 / 0.432 | PASS |
| `citm` | arr | 125997.50 / 144154.88 / 135385.48 / 171595.42 | 161419.62 / 171315.25 / 163459.27 / 219590.80 | 0.781 / 0.841 | FAIL |
| `citm` | acc | 73.74 / 77.28 / 74.43 / 149.42 | 124.48 / 137.16 / 127.82 / 198.43 | 0.592 / 0.563 | PASS |
| `canada` | ptr | 20.18 / 24.76 / 20.68 / 40.99 | 155.93 / 165.61 / 157.28 / 197.83 | 0.129 / 0.150 | PASS |
| `canada` | obj | 262270.60 / 326399.00 / 267716.40 / 662089.12 | 512549.20 / 560794.00 / 528131.28 / 676244.24 | 0.512 / 0.582 | PASS |
| `canada` | arr | 296118.00 / 361990.60 / 304378.72 / 747063.64 | 499437.40 / 536630.80 / 511594.96 / 695195.20 | 0.593 / 0.675 | PASS |
| `canada` | acc | 114.13 / 128.72 / 115.16 / 228.07 | 8787.39 / 9455.75 / 8829.34 / 13615.96 | 0.013 / 0.014 | PASS |
| `github_openapi` | ptr | 27.37 / 28.37 / 27.72 / 33.43 | 51.24 / 52.62 / 51.95 / 62.35 | 0.534 / 0.539 | PASS |
| `github_openapi` | obj | 1244576.00 / 1324842.00 / 1275376.80 / 1452041.20 | 1555062.00 / 1685066.00 / 1590223.40 / 2215320.00 | 0.800 / 0.786 | FAIL |
| `github_openapi` | arr | 1160644.00 / 1246975.00 / 1181690.20 / 1501971.60 | 1563103.00 / 1632564.00 / 1574950.80 / 1788021.80 | 0.743 / 0.764 | PASS |
| `github_openapi` | acc | 94.53 / 98.10 / 95.10 / 131.94 | 134.21 / 138.26 / 134.86 / 166.58 | 0.704 / 0.710 | PASS |
| `npm_react` | ptr | 26.94 / 28.91 / 27.90 / 31.97 | 58.85 / 70.28 / 59.08 / 98.31 | 0.458 / 0.411 | PASS |
| `npm_react` | obj | 522691.50 / 640152.00 / 532027.80 / 987804.60 | 783762.50 / 923881.00 / 831464.80 / 1363224.40 | 0.667 / 0.693 | PASS |
| `npm_react` | arr | 479921.50 / 514573.50 / 492290.30 / 750725.40 | 761363.50 / 797891.50 / 768428.10 / 856759.50 | 0.630 / 0.645 | PASS |
| `npm_react` | acc | 78.24 / 86.28 / 81.47 / 143.51 | 108.81 / 113.94 / 109.55 / 121.49 | 0.719 / 0.757 | PASS |
| `npm_typescript` | ptr | 27.98 / 28.81 / 28.13 / 32.78 | 60.35 / 65.11 / 60.71 / 96.43 | 0.464 / 0.443 | PASS |
| `npm_typescript` | obj | 1131440.00 / 1347504.00 / 1165368.00 / 1858754.20 | 1744200.00 / 1853679.00 / 1783380.80 / 2438822.80 | 0.649 / 0.727 | PASS |
| `npm_typescript` | arr | 1126984.00 / 1317712.00 / 1156829.40 / 1440592.60 | 1666472.00 / 1770799.00 / 1684123.40 / 2191116.40 | 0.676 / 0.744 | PASS |
| `npm_typescript` | acc | 86.33 / 92.28 / 88.42 / 118.46 | 111.43 / 118.78 / 112.87 / 155.61 | 0.775 / 0.777 | FAIL |
| `npm_webpack` | ptr | 27.83 / 29.37 / 28.17 / 40.10 | 62.85 / 64.83 / 63.12 / 80.86 | 0.443 / 0.453 | PASS |
| `npm_webpack` | obj | 245682.50 / 263431.50 / 247637.20 / 367036.50 | 397966.00 / 418129.50 / 402582.80 / 502607.40 | 0.617 / 0.630 | PASS |
| `npm_webpack` | arr | 217494.50 / 226398.00 / 222842.70 / 235268.50 | 376197.50 / 392222.50 / 379635.00 / 644062.40 | 0.578 / 0.577 | PASS |
| `npm_webpack` | acc | 80.98 / 84.60 / 82.84 / 89.93 | 112.36 / 121.19 / 115.13 / 181.45 | 0.721 / 0.698 | PASS |
| `npm_cli_package_lock` | ptr | 34.50 / 35.63 / 34.95 / 44.34 | 74.26 / 77.74 / 75.00 / 91.76 | 0.465 / 0.458 | PASS |
| `npm_cli_package_lock` | obj | 29449.60 / 31083.70 / 30101.90 / 37434.02 | 51581.10 / 60012.10 / 53395.54 / 99184.74 | 0.571 / 0.518 | PASS |
| `npm_cli_package_lock` | arr | 24943.10 / 26940.70 / 25527.24 / 35384.24 | 47830.40 / 50158.90 / 48415.76 / 56756.12 | 0.521 / 0.537 | PASS |
| `npm_cli_package_lock` | acc | 82.46 / 84.55 / 83.22 / 98.45 | 124.25 / 129.55 / 125.51 / 142.62 | 0.664 / 0.653 | PASS |
| `geojson_geo_countries` | ptr | 21.56 / 22.72 / 22.05 / 26.46 | 105.84 / 112.38 / 106.58 / 120.39 | 0.204 / 0.202 | PASS |
| `geojson_geo_countries` | obj | 2989357.00 / 3084685.00 / 3027077.80 / 4282893.20 | 5536542.00 / 6024555.00 / 5728307.40 / 9152272.20 | 0.540 / 0.512 | PASS |
| `geojson_geo_countries` | arr | 3338829.00 / 3605856.00 / 3440080.20 / 3768719.80 | 5424440.00 / 5988964.00 / 5551237.40 / 10363699.40 | 0.616 / 0.602 | PASS |
| `geojson_geo_countries` | acc | 100.04 / 104.98 / 100.57 / 129.58 | 130.23 / 134.17 / 132.55 / 143.58 | 0.768 / 0.782 | FAIL |
| `natural_earth_places` | ptr | 21.44 / 22.10 / 21.72 / 24.74 | 69.11 / 70.12 / 69.29 / 73.14 | 0.310 / 0.315 | PASS |
| `natural_earth_places` | obj | 195924.00 / 217832.33 / 201574.33 / 337358.93 | 495814.33 / 594986.67 / 505932.73 / 824314.67 | 0.395 / 0.366 | PASS |
| `natural_earth_places` | arr | 157510.00 / 161229.00 / 159721.40 / 166560.60 | 436276.67 / 443674.33 / 438560.27 / 467222.40 | 0.361 / 0.363 | PASS |
| `natural_earth_places` | acc | 96.79 / 100.46 / 97.68 / 105.89 | 130.81 / 135.73 / 132.67 / 163.15 | 0.740 / 0.740 | PASS |
| `vega_flights` | ptr | 15.96 / 17.11 / 16.37 / 19.34 | 6636.21 / 7458.07 / 6869.45 / 7778.95 | 0.002 / 0.002 | PASS |
| `vega_flights` | obj | 73208.00 / 77145.60 / 73764.30 / 82126.18 | 144859.70 / 172734.90 / 148145.12 / 279722.32 | 0.505 / 0.447 | PASS |
| `vega_flights` | arr | 73212.90 / 84086.80 / 78207.42 / 92234.38 | 130041.90 / 149922.50 / 133878.08 / 249820.24 | 0.563 / 0.561 | PASS |
| `vega_flights` | acc | 75.36 / 77.04 / 76.42 / 86.77 | 10654.86 / 11634.03 / 10779.07 / 12466.01 | 0.007 / 0.007 | PASS |
| `gemoji_emoji` | ptr | 18.13 / 21.06 / 18.55 / 24.23 | 3452.62 / 3839.27 / 3518.78 / 4357.88 | 0.005 / 0.005 | PASS |
| `gemoji_emoji` | obj | 41432.10 / 50708.20 / 41571.52 / 62974.38 | 70845.70 / 94969.40 / 71946.94 / 112068.00 | 0.585 / 0.534 | PASS |
| `gemoji_emoji` | arr | 40266.50 / 46007.50 / 40734.48 / 52893.58 | 68180.30 / 70245.70 / 68675.10 / 105128.78 | 0.591 / 0.655 | PASS |
| `gemoji_emoji` | acc | 99.12 / 114.39 / 100.83 / 165.62 | 107.95 / 112.06 / 109.98 / 206.01 | 0.918 / 1.021 | FAIL |

Result: 43 of 48 cells meet both min and median `<= 0.769x`; all 12 `ptr`
cells pass; 11/12 `obj`, 11/12 `arr` and
9/12 `acc` cells pass. Failed cells (5): `citm/arr` (0.781x / 0.841x),
`github_openapi/obj` (0.800x / 0.786x), `npm_typescript/acc` (0.775x /
0.777x), `geojson_geo_countries/acc` (0.768x / 0.782x), `gemoji_emoji/acc`
(0.918x / 1.021x).
Worst cell: `gemoji_emoji/acc` 1.021x median and `gemoji_emoji/acc` 0.918x min.

Root causes of the remaining failures (measured, not hidden):
- `acc`: `gemoji_emoji/acc` (0.918x min / 1.021x median) is the clear
  outlier; `npm_typescript/acc` (0.775x / 0.777x) and
  `geojson_geo_countries/acc` (0.768x / 0.782x) miss by only a few
  percentage points. Value handles point at fast-value records in a separate
  per-document block; object/array access goes through the per-document 8 KiB
  lookup table (key fingerprint, slot hash, 3-field compare) and zero-index
  array access. yyjson stores values inline in 16-byte `yyjson_val` structs
  and scans small/early-key objects in the same allocation. The `gemoji`
  access set is all string gets after `array[0]` and 7-key element-object
  lookups repeated each unit, where the table/fingerprint path costs more
  instructions than yyjson's inline scan; `npm_typescript` includes a 33-byte
  key that takes the out-of-line long-key lookup plus key-byte verification;
  `geojson` mixes many short object lookups. Host load was ~9.5-10 during
  this run (shared host), adding median tails; both min and median must pass.
- `obj`/`arr`: `citm/arr` (0.781x / 0.841x) and `github_openapi/obj`
  (0.800x / 0.786x) miss by roughly 1.5-4 percentage points. Whole-document
  traversal walks compact 16/32-byte fast-value records with a branch per
  entry for container recursion; `citm` has a high container fraction (41% of
  object members) and a noisy median tail, while `github_openapi` is a 14.7 MB
  document. The measured `obj`/`arr` loops execute fewer instructions than
  yyjson's type-dispatch traversal, but the gap is narrower on this P-core
  under host contention.
- `ptr` passes all 12 cells (0.002x-0.529x) because of anjson's per-document
  64-entry pointer cache versus yyjson resolving each pointer afresh (misses
  are not cached and stay in the path set); this is not a claim about uncached
  pointer resolution.
- `obj`/`arr`/`acc` ratios compare equivalent APIs implemented on different
  data structures (fast value records + lookup table vs inline yyjson values),
  not identical code.

Limitations: host load ~9.5-10 on the shared host made absolute timings and
median tails drift; min and median are both reported and either above 0.769x
counts as FAIL. Deep copy/equality and a mutable DOM are not implemented, and
INSITU/pool C ABI remains uncovered. The header inline path reads the current
64-bit Linux internal layout; define `ANJSON_NO_FAST_INLINE` for the
exported-symbols-only ABI (same semantics, slower).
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
