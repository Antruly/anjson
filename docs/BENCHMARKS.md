# anjson Benchmark Report

## Environment and compiler flags

- Machine: Intel(R) Core(TM) Ultra 5 125H (Linux 6.14.0-37-generic, x86_64)
- clang: Ubuntu clang 18.1.3 (1ubuntu1)
- AnLang toolchain snapshot: `/home/zwy/projects/anjson-refs/toolchain/anlangc`
  with stdlib `/home/zwy/projects/anjson-refs/toolchain/std` and
  `libanlangrt.a` next to `anlangc`
- `anlangc build` compiles the generated LLVM IR with clang `-O2`
- CPU pinning: `taskset -c 0`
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

## DOM parse + free + queries (`tests/bench/bench_dom_parity.py`)

Method: each backend is compiled and run pinned to CPU 0. Warmup is 50
iterations for 34KB (2 for 5MB), then 5 timed rounds of 1000 iterations
(34KB) or 10 iterations (5MB). Every iteration performs
`parse_result + free_handle + /count + /items length`, and checksums
(`ok`, `count_sum`, `items_sum`, bytes) must match across backends. Times are
microseconds per parse.

Latest run on this host:

| Input | Backend | min µs | median µs | min ns/B | median ns/B |
| --- | --- | ---: | ---: | ---: | ---: |
| 34KB | AnLang native | 32.131 | 32.388 | 0.937 | 0.944 |
| 34KB | C yyjson | 30.412 | 30.788 | 0.887 | 0.898 |
| 5MB | AnLang native | 754.449 | 794.182 | 0.151 | 0.159 |
| 5MB | C yyjson | 2465.758 | 2527.912 | 0.493 | 0.506 |

Relative results (native vs C yyjson): 34KB median **-5.20%** (min -5.65%),
5MB median **+68.58%** (min +69.40%, positive means native is faster).

Validation control (no DOM, `bench_valid_inproc.anl` vs hand-written
`bench_c_valid.c`):

| Input | Backend | min µs | median µs | median ns/B |
| --- | --- | ---: | ---: | ---: |
| 34KB | AnLang native | 79.442 | 80.075 | 2.335 |
| 34KB | C validate | 61.585 | 62.815 | 1.832 |
| 5MB | AnLang native | 858.235 | 870.404 | 0.174 |
| 5MB | C validate | 4944.261 | 4951.659 | 0.990 |

Relative validation: 34KB median **-27.48%**; 5MB median **+82.42%**.
The 34KB document is dense with short tokens; its per-token string/key scan and
node-arena writes dominate, while long 5MB scans are SIMD-friendly.

## Path queries, writer/format ops, RSS, size and compile time

`tests/bench/bench_json_dimensions.py` (C yyjson for queries, bundled C
equivalents for writer ops; writer parity is checked byte-for-byte in `emit`
mode before timing):

### Path queries (100,000 × 6 mixed queries, 34KB document)

| Backend | ns/mix min | ns/mix med | ns/query med |
| --- | ---: | ---: | ---: |
| anlang-native | 85.4 | 86.4 | 14.4 |
| C yyjson direct | 262.5 | 264.8 | 44.1 |

anlang-native leads C direct by **+67.4%** (median).

### Writer/format ops (1000 iterations, 34KB input, indent=2)

| Op | anlang min / med µs/op | C equiv min / med µs/op | Parity |
| --- | ---: | ---: | --- |
| `minify_or` | 26.5 / 26.9 | 103.2 / 104.2 | ok |
| `pretty_or` | 105.9 / 108.5 | 164.9 / 171.7 | ok |
| `escape` | 42.6 / 43.9 | 63.3 / 65.5 | ok |
| `quote` | 40.7 / 43.7 | 68.0 / 69.7 | ok |
| `unescape_or` | 57.8 / 58.1 | 59.1 / 62.1 | ok |

### Peak RSS, binary size and compile time

| Dimension | anjson native | C yyjson / clang |
| --- | ---: | ---: |
| Peak RSS 34KB (KB) | 2048 | 1808 |
| Peak RSS 5MB (KB) | 7628 | 11808 |
| Stripped binary `dom` (KB) | 34.3 | 290.4 |
| Stripped binary `query` (KB) | 38.3 | 294.4 |
| Compile time median (ms) | 1101.5 (`dom`) / 1227.2 (`query`) | 5440.0 (`clang -O2` + yyjson) |

## Cross-language validation benchmark (`tests/bench/bench_json.py`)

34,297-byte document × 100 iterations; `anlang` is strict validation only,
`anlang-native-dom` builds the DOM; all rows verify their expected output:

| Toolchain | Run ms | Compile ms | Binary KB | Status |
| --- | ---: | ---: | ---: | --- |
| anlang | 8.142 | 456.404 | 20.7 | ok |
| anlang-native-dom | 4.906 | 927.882 | 37.3 | ok |
| C/clang | 6.813 | 137.180 | 16.2 | ok |
| C/gcc | 7.388 | 101.668 | 16.1 | ok |
| C++/clang++ | 7.154 | 171.324 | 16.2 | ok |
| C++/g++ | 6.789 | 147.139 | 16.0 | ok |
| Rust/rustc | 7.351 | 181.489 | 4398.0 | ok |
| Go/go | - | - | - | skipped (toolchain missing) |
| Python | 56.726 | 55.982 | 0.0 | ok |

Optional jsoncpp and nlohmann/json rows appear only when `JSON_LIBS_DIR`
contains `jsoncpp/include` + `jsoncpp-build/lib/libjsoncpp.a` or
`nlohmann/json.hpp`. Note that the machine load varies between runs; treat the
numbers as order-of-magnitude and relative comparisons measured in one pass.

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

## Historical context

These files were extracted from the AnLang standard library `std.json`, which
replaced its earlier yyjson C backend after this pure-AnLang implementation
passed the parity gate. The original performance work optimized dense-document
parsing, SIMD string scanning, an 8-slot path cache, a size-tiered node arena,
16-byte SIMD writer scans, `bytes.*` compact output buffers, and `unescape_or`
control-byte fast paths.
