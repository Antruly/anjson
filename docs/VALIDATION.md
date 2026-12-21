# anjson Validation and Standard-Corpus Fairness Report

This report covers the correctness/fuzz suites and the standard-corpus
benchmark with a fairness configuration matrix. All numbers below come from
the recorded runs whose machine-readable outputs are written under `build/`:
`build/bench_corpora.json`, `build/json_testsuite_smoke.json` and
`build/fuzz_json_capi.json` (build artifacts are not committed).

## Environment and reproduction

- Machine: Linux x86_64, Intel(R) Core(TM) Ultra 5 125H (18 logical CPUs),
  clang 18.1.3, Python 3, AnLang toolchain snapshot with `anlangc`, `std/`
  and `libanlangrt.a` next to it; external yyjson 0.13.0 (`yyjson.c` sha256
  `21d00e51fa0bed0b00d39961452d848339cd04a08e11bb77733362855942bcfa`)
  and JSONTestSuite are read-only references, not redistributed here.
- Corpus benchmark protocol: `taskset -c 0`, 3 alternating passes x 5 timed
  rounds, raw round samples and load averages recorded in the JSON. Host load
  average during the recorded run: `[5.22, 5.56, 5.69]` at start
  and `[6.2, 5.73, 5.74]` at end (1/5/15-minute). The host has
  background load, so absolute timings drift between passes and small ratios
  are noisy.
- Reproduce:

```sh
make check build lib capi-test
make json-testsuite-test        # JSONTestSuite (318 files) + deep nesting
make bench-corpora              # standard corpora + fairness matrix
# ASan in fuzz-json needs relaxed virtual memory (ASan reserves shadow space):
bash -c 'ulimit -v unlimited; make fuzz-json'
```

`make check build lib capi-test`, `make json-testsuite-test` and
`make bench-corpora` were run with `ulimit -v 2000000` (2 GiB virtual memory,
timeout 300 s). `make fuzz-json` (2000 normal cases + 200 ASan cases) was run
with `ulimit -v unlimited` because ASan reserves a large shadow address range
(the same worker cgroup 4 GiB memory limit applied); a smaller run under
`ulimit -v 2000000` was also checked and the script detects the ASan
shadow-memory allocation failure, printing a skip for the ASan batch while the
normal fuzz driver still passes.

## Standard corpora and fairness (`tests/bench/bench_corpora.py`)

### Corpus sources and integrity

Standard corpora come from the `data/` directory of
[miloyip/nativejson-benchmark](https://github.com/miloyip/nativejson-benchmark).
They are not committed to this repository. The script looks in
`$JSON_CORPORA_DIR` (default `~/projects/anjson-refs/corpora`), verifies
SHA-256, and can fetch missing files with `--download`:

| Corpus | File | Bytes | SHA-256 | URL |
| --- | --- | ---: | --- | --- |
| twitter | `twitter.json` | 631514 | `a08b769f32b95f426cbc3abafcec65c1a19d3eb544d4ddf320eae142c99efc5d` | https://raw.githubusercontent.com/miloyip/nativejson-benchmark/master/data/twitter.json |
| citm | `citm_catalog.json` | 1727204 | `a73e7a883f6ea8de113dff59702975e60119b4b58d451d518a929f31c92e2059` | https://raw.githubusercontent.com/miloyip/nativejson-benchmark/master/data/citm_catalog.json |
| canada | `canada.json` | 2251051 | `f83b3b354030d5dd58740c68ac4fecef64cb730a0d12a90362a7f23077f50d78` | https://raw.githubusercontent.com/miloyip/nativejson-benchmark/master/data/canada.json |
| 34k | generated (`bench_dom_parity.make_doc_34k`) | 34297 | deterministic fixture | — |
| 5m | generated (`bench_dom_parity.make_doc_5mb`) | 5000000 | deterministic fixture | — |

### Corpus composition

`values_total` counts JSON values excluding object keys; `object_keys` counts
keys; `nodes_total_with_keys` is their sum. `string` counts string values (not
keys). `max_container_depth` counts container levels with the root container
at depth 1. `non_ascii_bytes` counts raw input bytes >= 0x80 and
`backslash_bytes` counts `\` bytes in the input (escape characters).

| Corpus | Bytes | Values | Keys | Nodes+keys | null | bool | int | real | number | string | array | object | Max depth | Non-ASCII bytes | Backslashes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| twitter | 631514 | 13914 | 13345 | 27259 | 1946 | 2791 | 2108 | 1 | 2109 | 4754 | 1050 | 1264 | 10 | 95406 | 1230 |
| citm | 1727204 | 37778 | 25869 | 63647 | 1263 | 0 | 14392 | 0 | 14392 | 735 | 10451 | 10937 | 8 | 348 | 2 |
| canada | 2251051 | 167179 | 8 | 167187 | 0 | 0 | 46 | 111080 | 111126 | 4 | 56045 | 4 | 7 | 0 | 0 |
| 34k | 34297 | 3254 | 2253 | 5507 | 0 | 501 | 501 | 250 | 751 | 1250 | 251 | 501 | 4 | 0 | 0 |
| 5m | 5000000 | 26258 | 2257 | 28515 | 0 | 501 | 20501 | 250 | 20751 | 4252 | 253 | 501 | 4 | 234 | 1705 |

### Configuration matrix (all measured; compile/runtime parameters recorded)

| Config | Build / runtime flags | Allocator | Input / copy & INSITU semantics |
| --- | --- | --- | --- |
| anjson C API baseline | `anlangc build --shared src/capi.anl -o build/libanjson.so` (default baseline CPU profile); C driver `clang -std=c11 -O3 -march=native` | AnLang runtime allocator | `anjson_parse` copies input bytes into a private handle (`bytes.new_from_raw`); strings live in that private input copy; `anjson_minify` copies input internally |
| anjson C API native | `anlangc build --shared --cpu native src/capi.anl -o build/libanjson_native.so`; same C driver `-O3 -march=native` | AnLang runtime allocator | Same copy semantics as baseline C API; loaded through `LD_LIBRARY_PATH` symlink `libanjson.so` to the native build |
| AnLang direct native | `anlangc build tests/bench/corpora/bench_anl_direct.anl --cpu native` (in-process `src/anjson.anl`; default backend `-O2`) | AnLang runtime allocator | `parse_result` pins the caller-owned input string zero-copy; parse/free timed separately with `monotonic_ns`; reference column (parse/free only) |
| yyjson native | `clang -std=c11 -O3 -march=native bench_yyjson.c yyjson.c` | `YYJSON_DEFAULT_ALLOCATOR` (libc malloc/free) | `yyjson_read_opts(..., 0)` non-insitu copies input internally; bulk free on `yyjson_doc_free` |
| yyjson native -flto | `clang -std=c11 -O3 -march=native -flto bench_yyjson.c yyjson.c` | `YYJSON_DEFAULT_ALLOCATOR` (libc malloc/free) | Same runtime mode and copy semantics as yyjson-native; whole-program LTO |
| yyjson INSITU | Same binary as yyjson-native (`-O3 -march=native`); runtime `YYJSON_READ_INSITU` | `YYJSON_DEFAULT_ALLOCATOR` (libc malloc/free) | Corpus copied into a mutable padded buffer every iteration; copy timed separately (`copy_ns`) and included in totals; `parse_ns` excludes copy; strings point into that mutable buffer |
| yyjson pool | Same binary as yyjson-native; runtime `yyjson_alc_pool_init` | Caller-preallocated pool buffer: measured minimum + 4096 bytes (`yyjson_alc_pool_init` inside parse timer) | Non-insitu `yyjson_read_opts` copies input internally; pool re-initialized each iteration; buffer sizes per corpus in the pool table below |

Checksum enforcement: every configuration's `root_chk` (FNV-1a 64 over root
type code and root length) is identical within each corpus for parse/access;
every C configuration's query checksum is identical for access. `yyjson` and
`anjson` query values align (strings are decoded UTF-8; real values are
quantized as `trunc(v * 1e6)` to signed 64-bit before mixing, so any parser
differences below 1e-6 would not show in the checksum). Stringify output
bytes/hashes are required to match within a backend but are reported rather
than forced equal across backends.

### Deterministic query paths and checksums

Queries are defined in `tests/bench/corpora/corpus_spec.h`; each corpus has 12
deterministic `/`-separated paths covering object keys, array indices,
nesting, container lengths, types, u64/i64, real, bool and string values. The
anjson side uses the C API (`anjson_path_*`); the yyjson side uses a
handwritten inline path walker with the same `/`-segment and typed-lookup
semantics (mirroring `tests/bench/cabi/yyjson_bridge.c`).

| Corpus | Queries (path: kind) | Root checksum / iter | Query checksum / iter |
| --- | --- | ---: | ---: |
| twitter | `statuses`:len; `statuses/0/id`:u64; `statuses/0/id_str`:str; `statuses/0/user/screen_name`:str; `statuses/0/user/followers_count`:u64; `statuses/0/truncated`:bool; `statuses/3/user/geo_enabled`:bool; `statuses/50/retweet_count`:u64; `statuses/1/text`:str; `search_metadata/count`:u64; `search_metadata/completed_in`:f64; `search_metadata/query`:str | 587812143448113932 | 14701824751398292877 |
| citm | `events`:len; `events/138586341/name`:str; `events/138586341/id`:u64; `events/138586341/description`:type; `events/138586341/subTopicIds`:len; `performances`:len; `performances/0/eventId`:i64; `performances/0/start`:i64; `performances/0/venueCode`:str; `performances/0/prices/0/amount`:u64; `areaNames/205705993`:str; `venueNames/PLEYEL_PLEYEL`:str | 587822039052767831 | 290772819130341962 |
| canada | `type`:str; `features`:len; `features/0/type`:str; `features/0/properties/name`:str; `features/0/geometry/type`:str; `features/0/geometry/coordinates`:len; `features/0/geometry/coordinates/0`:len; `features/0/geometry/coordinates/0/0/0`:f64; `features/0/geometry/coordinates/0/0/1`:f64; `features/0/geometry/coordinates/0/1/0`:f64; `features/0/geometry/coordinates/100/0/0`:f64; `features/0/geometry/coordinates/479/0/1`:f64 | 587812143448113932 | 1910247110859260125 |
| 34k | `items`:len; `items/123/id`:u64; `items/7/name`:str; `items/12/active`:bool; `items/42/score`:f64; `items/5/meta/ok`:bool; `items/100/meta/x`:u64; `items/5/tags`:len; `count`:u64; `items/249/meta/note`:str; `ok`:bool; `items/0/name`:str | 587813242959742143 | 9885509496863027320 |
| 5m | `items`:len; `items/123/id`:u64; `items/7/name`:str; `items/12/active`:bool; `items/42/score`:f64; `items/5/meta/ok`:bool; `items/100/meta/x`:u64; `items/5/tags`:len; `count`:u64; `items/249/meta/note`:str; `chunks`:len; `chunks/0`:str | 587808844913229299 | 12100583286773281181 |

### Timing protocol and measurement notes

- Per-iteration timing in the C drivers wraps `clock_gettime(CLOCK_MONOTONIC)`
  directly around parse, queries and free (and around the INSITU copy),
  accumulating per-round sums; the AnLang direct driver uses
  `time.monotonic_ns` around `parse_result` and `free_handle`. Root/query
  checksum computation is outside the parse/free timers.
- Reported ns/op values are `round_sum / iters`: min and median over all 15
  round samples (3 passes x 5 rounds); raw round sums per pass are stored in
  `passes_rounds` in `build/bench_corpora.json`.
- GB/s is `bytes / ns_per_op` (1 byte/ns = 1 GB/s decimal). `parse GB/s` uses
  parse plus INSITU copy for the INSITU row (and parse-includes-input-copy for
  the anjson C API); total GB/s uses parse+copy+free for parse and
  parse+copy+query+free for access. The `parse_ns` column itself excludes the
  INSITU copy; `copy_ns` is shown separately and totals include it.
- Iterations and warmup per corpus: twitter: 15 iters / 2 warmup, citm: 8 iters / 2 warmup, canada: 5 iters / 2 warmup, 34k: 200 iters / 20 warmup, 5m: 5 iters / 2 warmup.
- `--passes` and `--rounds` are clamped to at least 3 and 5.

### Results: twitter (631514 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587812143448113932` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 556693.1 / 571701.3 | 161.5 / 173.6 | 0.0 / 0.0 | 556854.6 / 571874.9 | 1.134 / 1.105 | 1.134 / 1.104 | 0.845x / 0.797x |
| anjson C API native | 527986.3 / 550930.1 | 154.0 / 190.0 | 0.0 / 0.0 | 528140.3 / 551120.1 | 1.196 / 1.146 | 1.196 / 1.146 | 0.814x / 0.768x |
| AnLang direct native | 508377.5 / 520747.6 | 86.0 / 106.4 | 0.0 / 0.0 | 508463.5 / 520854.0 | 1.242 / 1.213 | 1.242 / 1.212 | 0.769x / 0.725x |
| yyjson native | 658902.7 / 676789.3 | 40046.1 / 41144.0 | 0.0 / 0.0 | 698948.9 / 717933.3 | 0.958 / 0.933 | 0.904 / 0.880 | 1.000x / 1.000x |
| yyjson native -flto | 631626.3 / 654682.8 | 40134.1 / 42640.8 | 0.0 / 0.0 | 671760.5 / 697323.6 | 1.000 / 0.965 | 0.940 / 0.906 | 0.967x / 0.971x |
| yyjson INSITU | 297165.1 / 308733.1 | 60.3 / 74.5 | 23092.2 / 23874.7 | 320317.7 / 332682.3 | 1.972 / 1.899 | 1.972 / 1.898 | 0.456x / 0.463x |
| yyjson pool | 325038.2 / 334445.9 | 43.5 / 55.9 | 0.0 / 0.0 | 325081.7 / 334501.8 | 1.943 / 1.888 | 1.943 / 1.888 | 0.494x / 0.466x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `14701824751398292877` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 556651.1 / 583976.5 | 1035.1 / 1349.5 | 146.0 / 177.2 | 556797.1 / 584153.7 | 557832.2 / 585503.1 | 0.822x |
| anjson C API native | 527805.7 / 550331.7 | 1176.3 / 1373.2 | 157.4 / 210.3 | 527963.1 / 550542.0 | 529139.5 / 551915.2 | 0.775x |
| yyjson native | 659576.6 / 667998.4 | 1951.9 / 2142.0 | 39159.3 / 41823.9 | 698735.9 / 709822.3 | 700687.8 / 711964.3 | 1.000x |
| yyjson native -flto | 627776.6 / 656546.1 | 1981.2 / 2322.7 | 39305.7 / 42916.2 | 667082.3 / 699462.3 | 669063.5 / 701784.9 | 0.986x |
| yyjson INSITU | 299163.9 / 307299.7 | 1564.1 / 1723.5 | 46.6 / 67.6 | 321492.4 / 330479.9 | 323056.5 / 332203.4 | 0.467x |
| yyjson pool | 329077.7 / 335931.9 | 1543.1 / 1737.8 | 47.2 / 60.0 | 329124.9 / 335991.9 | 330668.0 / 337729.7 | 0.474x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `466906` B / FNV `16068712364105753698`; yyjson `466906` B / FNV `16068712364105753698`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 2660640.2 / 2749194.7 | 0.0 / 0.0 | 2660640.2 / 2749194.7 | 466906 | 16068712364105753698 |
| anjson C API native | 2653304.6 / 2733345.1 | 0.0 / 0.0 | 2653304.6 / 2733345.1 | 466906 | 16068712364105753698 |
| yyjson native | 242953.1 / 252786.7 | 42.7 / 51.3 | 242995.9 / 252838.0 | 466906 | 16068712364105753698 |
| yyjson native -flto | 204661.2 / 213561.5 | 46.0 / 59.7 | 204707.2 / 213621.2 | 466906 | 16068712364105753698 |
| yyjson INSITU | 242193.6 / 255169.9 | 44.6 / 55.9 | 242238.2 / 255225.8 | 466906 | 16068712364105753698 |
| yyjson pool | 238559.7 / 247939.0 | 43.3 / 57.7 | 238603.0 / 247996.7 | 466906 | 16068712364105753698 |

### Results: citm (1727204 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587822039052767831` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1275564.9 / 1300103.9 | 176.5 / 274.9 | 0.0 / 0.0 | 1275741.4 / 1300378.8 | 1.354 / 1.329 | 1.354 / 1.328 | 0.686x / 0.646x |
| anjson C API native | 1221690.6 / 1235994.5 | 205.5 / 305.4 | 0.0 / 0.0 | 1221896.1 / 1236299.9 | 1.414 / 1.397 | 1.414 / 1.397 | 0.652x / 0.615x |
| AnLang direct native | 1085496.9 / 1133601.1 | 131.0 / 179.9 | 0.0 / 0.0 | 1085627.9 / 1133781.0 | 1.591 / 1.524 | 1.591 / 1.523 | 0.598x / 0.564x |
| yyjson native | 1836534.2 / 1894670.4 | 110435.1 / 116936.8 | 0.0 / 0.0 | 1946969.4 / 2011607.1 | 0.940 / 0.912 | 0.887 / 0.859 | 1.000x / 1.000x |
| yyjson native -flto | 1644180.4 / 1693513.5 | 111173.9 / 116171.5 | 0.0 / 0.0 | 1755354.2 / 1809685.0 | 1.050 / 1.020 | 0.984 / 0.954 | 0.894x / 0.900x |
| yyjson INSITU | 786854.8 / 830559.2 | 139.1 / 197.2 | 119348.6 / 122433.8 | 906342.5 / 953190.2 | 1.906 / 1.812 | 1.906 / 1.812 | 0.438x / 0.474x |
| yyjson pool | 905610.5 / 931513.1 | 80.0 / 117.2 | 0.0 / 0.0 | 905690.5 / 931630.4 | 1.907 / 1.854 | 1.907 / 1.854 | 0.492x / 0.463x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `290772819130341962` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1261767.2 / 1324542.8 | 994.0 / 1253.8 | 194.6 / 269.1 | 1261961.9 / 1324811.9 | 1262955.9 / 1326065.6 | 0.656x |
| anjson C API native | 1207761.2 / 1246827.6 | 1011.1 / 1376.9 | 186.1 / 273.4 | 1207947.4 / 1247101.0 | 1208958.5 / 1248477.9 | 0.617x |
| yyjson native | 1830022.0 / 1902553.2 | 1272.2 / 2040.5 | 109995.5 / 117981.1 | 1940017.5 / 2020534.4 | 1941289.8 / 2022574.9 | 1.000x |
| yyjson native -flto | 1641298.8 / 1688968.4 | 1279.6 / 1761.5 | 108532.2 / 116037.0 | 1749831.0 / 1805005.4 | 1751110.6 / 1806766.9 | 0.893x |
| yyjson INSITU | 782021.2 / 822422.9 | 917.4 / 1321.0 | 119.1 / 174.4 | 901246.8 / 945074.0 | 902164.1 / 946395.0 | 0.468x |
| yyjson pool | 914892.0 / 950152.4 | 910.8 / 1567.5 | 63.6 / 111.5 | 914955.6 / 950263.9 | 915866.4 / 951831.4 | 0.471x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `500299` B / FNV `3293209312720290956`; yyjson `500299` B / FNV `3293209312720290956`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 4659763.8 / 4733401.8 | 0.0 / 0.0 | 4659763.8 / 4733401.8 | 500299 | 3293209312720290956 |
| anjson C API native | 5204224.9 / 5325352.6 | 0.0 / 0.0 | 5204224.9 / 5325352.6 | 500299 | 3293209312720290956 |
| yyjson native | 362364.6 / 371000.6 | 101.0 / 122.8 | 362465.6 / 371123.4 | 500299 | 3293209312720290956 |
| yyjson native -flto | 306024.4 / 315037.2 | 85.4 / 123.0 | 306109.8 / 315160.2 | 500299 | 3293209312720290956 |
| yyjson INSITU | 364809.2 / 375112.8 | 79.6 / 124.9 | 364888.9 / 375237.6 | 500299 | 3293209312720290956 |
| yyjson pool | 364771.1 / 381877.5 | 101.9 / 131.2 | 364873.0 / 382008.8 | 500299 | 3293209312720290956 |

### Results: canada (2251051 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587812143448113932` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 2043925.8 / 2071435.2 | 259.8 / 415.6 | 0.0 / 0.0 | 2044185.6 / 2071850.8 | 1.101 / 1.087 | 1.101 / 1.086 | 0.709x / 0.709x |
| anjson C API native | 1974859.8 / 1999530.0 | 236.6 / 339.4 | 0.0 / 0.0 | 1975096.4 / 1999869.4 | 1.140 / 1.126 | 1.140 / 1.126 | 0.684x / 0.684x |
| AnLang direct native | 1750049.2 / 1773747.0 | 177.8 / 285.8 | 0.0 / 0.0 | 1750227.0 / 1774032.8 | 1.286 / 1.269 | 1.286 / 1.269 | 0.607x / 0.607x |
| yyjson native | 2868089.2 / 2921579.6 | 340.0 / 435.2 | 0.0 / 0.0 | 2868429.2 / 2922014.8 | 0.785 / 0.770 | 0.785 / 0.770 | 1.000x / 1.000x |
| yyjson native -flto | 2687557.2 / 2732125.4 | 203.4 / 451.2 | 0.0 / 0.0 | 2687760.6 / 2732576.6 | 0.838 / 0.824 | 0.838 / 0.824 | 0.935x / 0.935x |
| yyjson INSITU | 2706449.6 / 2753580.0 | 188.0 / 365.0 | 157659.6 / 172762.0 | 2864297.2 / 2926707.0 | 0.786 / 0.769 | 0.786 / 0.769 | 0.942x / 1.002x |
| yyjson pool | 2874356.8 / 2911840.8 | 120.4 / 225.6 | 0.0 / 0.0 | 2874477.2 / 2912066.4 | 0.783 / 0.773 | 0.783 / 0.773 | 0.997x / 0.997x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `1910247110859260125` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 2021622.6 / 2076258.0 | 2807.2 / 3867.0 | 195.8 / 353.6 | 2021818.4 / 2076611.6 | 2024625.6 / 2080478.6 | 0.697x |
| anjson C API native | 1973168.2 / 2013913.0 | 3155.2 / 4288.0 | 182.6 / 387.6 | 1973350.8 / 2014300.6 | 1976506.0 / 2018588.6 | 0.677x |
| yyjson native | 2877889.4 / 2965693.0 | 14671.6 / 16857.0 | 231.8 / 438.6 | 2878121.2 / 2966131.6 | 2892792.8 / 2982988.6 | 1.000x |
| yyjson native -flto | 2660888.6 / 2723285.0 | 14181.2 / 15938.2 | 222.8 / 369.4 | 2661111.4 / 2723654.4 | 2675292.6 / 2739592.6 | 0.918x |
| yyjson INSITU | 2712032.0 / 2782657.8 | 14334.4 / 16043.2 | 147.8 / 319.6 | 2870719.8 / 2956054.0 | 2885054.2 / 2972097.2 | 0.996x |
| yyjson pool | 2855781.4 / 2961145.2 | 14762.6 / 16875.2 | 79.4 / 175.4 | 2855860.8 / 2961320.6 | 2870623.4 / 2978195.8 | 0.998x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `2251027` B / FNV `10206303068541759608`; yyjson `2090234` B / FNV `16242393110670391685`; byte-and-hash equal across backends: `False`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 24578846.2 / 24933355.2 | 0.0 / 0.0 | 24578846.2 / 24933355.2 | 2251027 | 10206303068541759608 |
| anjson C API native | 23994244.8 / 24477863.6 | 0.0 / 0.0 | 23994244.8 / 24477863.6 | 2251027 | 10206303068541759608 |
| yyjson native | 3402540.8 / 3503289.8 | 131.8 / 250.0 | 3402672.6 / 3503539.8 | 2090234 | 16242393110670391685 |
| yyjson native -flto | 3361900.8 / 3464255.8 | 141.6 / 241.8 | 3362042.4 / 3464497.6 | 2090234 | 16242393110670391685 |
| yyjson INSITU | 3419095.6 / 3560184.8 | 174.0 / 266.0 | 3419269.6 / 3560450.8 | 2090234 | 16242393110670391685 |
| yyjson pool | 3390344.4 / 3499794.8 | 171.8 / 250.0 | 3390516.2 / 3500044.8 | 2090234 | 16242393110670391685 |

### Results: 34k (34297 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587813242959742143` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 26116.2 / 26498.8 | 109.0 / 110.7 | 0.0 / 0.0 | 26225.3 / 26609.6 | 1.313 / 1.294 | 1.308 / 1.289 | 0.791x / 0.792x |
| anjson C API native | 24391.1 / 24995.8 | 108.4 / 113.2 | 0.0 / 0.0 | 24499.5 / 25109.0 | 1.406 / 1.372 | 1.400 / 1.366 | 0.746x / 0.748x |
| AnLang direct native | 22338.8 / 22962.9 | 53.9 / 58.2 | 0.0 / 0.0 | 22392.7 / 23021.1 | 1.535 / 1.494 | 1.532 / 1.490 | 0.685x / 0.686x |
| yyjson native | 32232.1 / 33507.9 | 64.3 / 70.7 | 0.0 / 0.0 | 32296.5 / 33578.6 | 1.064 / 1.024 | 1.062 / 1.021 | 1.000x / 1.000x |
| yyjson native -flto | 26918.6 / 27586.1 | 62.8 / 70.0 | 0.0 / 0.0 | 26981.3 / 27656.1 | 1.274 / 1.243 | 1.271 / 1.240 | 0.823x / 0.824x |
| yyjson INSITU | 30449.6 / 31303.8 | 43.3 / 45.2 | 1463.2 / 1472.4 | 31956.1 / 32821.3 | 1.075 / 1.046 | 1.073 / 1.045 | 0.934x / 0.977x |
| yyjson pool | 32206.8 / 33116.6 | 36.4 / 37.8 | 0.0 / 0.0 | 32243.2 / 33154.4 | 1.065 / 1.036 | 1.064 / 1.034 | 0.988x / 0.987x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `9885509496863027320` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 26049.5 / 26486.8 | 725.6 / 744.6 | 107.7 / 110.4 | 26157.2 / 26597.2 | 26882.8 / 27341.8 | 0.803x |
| anjson C API native | 24255.3 / 24679.1 | 695.4 / 738.1 | 106.0 / 114.1 | 24361.3 / 24793.2 | 25056.7 / 25531.2 | 0.750x |
| yyjson native | 31856.5 / 32264.6 | 1605.7 / 1724.0 | 63.6 / 65.7 | 31920.1 / 32330.3 | 33525.8 / 34054.3 | 1.000x |
| yyjson native -flto | 26703.2 / 27163.2 | 1638.0 / 1657.6 | 60.7 / 63.5 | 26763.9 / 27226.7 | 28401.9 / 28884.3 | 0.848x |
| yyjson INSITU | 31031.9 / 32320.7 | 1656.4 / 1707.6 | 43.9 / 49.9 | 32217.2 / 33521.3 | 33873.6 / 35228.8 | 1.034x |
| yyjson pool | 31886.0 / 34223.8 | 1630.4 / 1756.4 | 37.2 / 39.0 | 31923.1 / 34262.7 | 33553.5 / 36019.2 | 1.058x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `34297` B / FNV `321509901489309282`; yyjson `34297` B / FNV `321509901489309282`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 121464.9 / 124314.5 | 0.0 / 0.0 | 121464.9 / 124314.5 | 34297 | 321509901489309282 |
| anjson C API native | 121598.1 / 126158.6 | 0.0 / 0.0 | 121598.1 / 126158.6 | 34297 | 321509901489309282 |
| yyjson native | 32563.0 / 38213.1 | 41.0 / 42.5 | 32604.0 / 38255.5 | 34297 | 321509901489309282 |
| yyjson native -flto | 29307.2 / 30177.5 | 41.0 / 46.1 | 29348.3 / 30223.5 | 34297 | 321509901489309282 |
| yyjson INSITU | 36331.3 / 38118.0 | 41.1 / 43.8 | 36372.4 / 38161.8 | 34297 | 321509901489309282 |
| yyjson pool | 36283.4 / 37955.4 | 41.2 / 43.7 | 36324.6 / 37999.1 | 34297 | 321509901489309282 |

### Results: 5m (5000000 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587808844913229299` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1210765.8 / 1278775.2 | 197.6 / 311.8 | 0.0 / 0.0 | 1210963.4 / 1279087.0 | 4.130 / 3.910 | 4.129 / 3.909 | 0.447x / 0.447x |
| anjson C API native | 1215733.6 / 1288372.0 | 212.8 / 406.0 | 0.0 / 0.0 | 1215946.4 / 1288778.0 | 4.113 / 3.881 | 4.112 / 3.880 | 0.450x / 0.450x |
| AnLang direct native | 1117605.2 / 1154603.4 | 35839.6 / 39378.2 | 0.0 / 0.0 | 1153444.8 / 1193981.6 | 4.474 / 4.330 | 4.335 / 4.188 | 0.403x / 0.417x |
| yyjson native | 2789851.0 / 2861510.0 | 271.0 / 433.8 | 0.0 / 0.0 | 2790122.0 / 2861943.8 | 1.792 / 1.747 | 1.792 / 1.747 | 1.000x / 1.000x |
| yyjson native -flto | 2724219.8 / 2797848.4 | 242.2 / 461.8 | 0.0 / 0.0 | 2724462.0 / 2798310.2 | 1.835 / 1.787 | 1.835 / 1.787 | 0.978x / 0.978x |
| yyjson INSITU | 2401137.8 / 2424689.8 | 214.2 / 369.8 | 356895.2 / 406087.6 | 2758247.2 / 2831147.2 | 1.813 / 1.766 | 1.813 / 1.766 | 0.847x / 0.989x |
| yyjson pool | 2809887.8 / 2844073.0 | 95.6 / 194.0 | 0.0 / 0.0 | 2809983.4 / 2844267.0 | 1.779 / 1.758 | 1.779 / 1.758 | 0.994x / 0.994x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `12100583286773281181` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1225530.2 / 1286057.4 | 1989.6 / 2442.6 | 248.0 / 392.4 | 1225778.2 / 1286449.8 | 1227767.8 / 1288892.4 | 0.445x |
| anjson C API native | 1205116.6 / 1278777.6 | 1700.0 / 2281.2 | 162.4 / 327.2 | 1205279.0 / 1279104.8 | 1206979.0 / 1281386.0 | 0.442x |
| yyjson native | 2780292.4 / 2892033.8 | 4457.2 / 5774.8 | 294.2 / 452.0 | 2780586.6 / 2892485.8 | 2785043.8 / 2898260.6 | 1.000x |
| yyjson native -flto | 2725274.2 / 2810404.2 | 5469.8 / 6129.8 | 231.6 / 331.8 | 2725505.8 / 2810736.0 | 2730975.6 / 2816865.8 | 0.972x |
| yyjson INSITU | 2411378.0 / 2455250.0 | 4764.4 / 6084.6 | 200.6 / 335.8 | 2788412.0 / 2858958.6 | 2793176.4 / 2865043.2 | 0.989x |
| yyjson pool | 2811880.6 / 2905662.4 | 5473.4 / 6117.2 | 113.0 / 201.2 | 2811993.6 / 2905863.6 | 2817467.0 / 2911980.8 | 1.005x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `5000000` B / FNV `7922770338457422726`; yyjson `5000000` B / FNV `7922770338457422726`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 8567120.2 / 9111440.4 | 0.0 / 0.0 | 8567120.2 / 9111440.4 | 5000000 | 7922770338457422726 |
| anjson C API native | 8661576.0 / 8971584.6 | 0.0 / 0.0 | 8661576.0 / 8971584.6 | 5000000 | 7922770338457422726 |
| yyjson native | 579134.6 / 621867.2 | 144.2 / 188.8 | 579278.8 / 622056.0 | 5000000 | 7922770338457422726 |
| yyjson native -flto | 546196.4 / 595486.2 | 117.0 / 186.4 | 546313.4 / 595672.6 | 5000000 | 7922770338457422726 |
| yyjson INSITU | 552136.8 / 608799.2 | 161.2 / 185.8 | 552298.0 / 608985.0 | 5000000 | 7922770338457422726 |
| yyjson pool | 571029.8 / 616430.6 | 131.4 / 166.8 | 571161.2 / 616597.4 | 5000000 | 7922770338457422726 |

### Memory: peak RSS and VmRSS transitions

Each probe runs one parse in a fresh child process and holds the document
until after the `hold` reading. `peak KB` is the child's maximum resident set
size from `/usr/bin/time -v` (`wait4` rusage); the other columns are VmRSS
snapshots from `/proc/self/status`: process after startup, after reading the
input file, while holding the parsed document, after freeing the document,
and after freeing the input/mutable/pool buffers. Values are single probes
and include the process/library baseline; small differences between the
`peak` (wait4 maxrss) and `hold` (VmRSS) columns (~hundreds of KB) reflect
accounting granularity and dynamic loader/runtime effects.

| Corpus | Configuration | peak KB | start KB | input KB | hold KB | after free KB | after buffers free KB |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| twitter | anjson-capi-baseline | 3632 | 1760 | 2636 | 3788 | 2760 | 2140 |
| twitter | anjson-capi-native | 3688 | 1752 | 2628 | 3780 | 2752 | 2132 |
| twitter | anlang-direct | 2460 | 1416 | 2048 | 2604 | 2388 | - |
| twitter | yyjson-default | 3656 | 1900 | 2648 | 3780 | 2732 | 2112 |
| twitter | yyjson-insitu | 3508 | 1892 | 2640 | 3740 | 3312 | 2072 |
| twitter | yyjson-pool | 3684 | 1900 | 2648 | 3744 | 3744 | 2076 |
| citm | anjson-capi-baseline | 5796 | 1760 | 3704 | 6004 | 3716 | 2028 |
| citm | anjson-capi-native | 5652 | 1764 | 3708 | 6008 | 3720 | 2032 |
| citm | anlang-direct | 3740 | 1416 | 3116 | 3860 | 3272 | - |
| citm | yyjson-default | 6096 | 1892 | 3708 | 6440 | 3756 | 2068 |
| citm | yyjson-insitu | 6416 | 1896 | 3712 | 6444 | 5448 | 2072 |
| citm | yyjson-pool | 6104 | 1900 | 3716 | 6464 | 6464 | 2088 |
| canada | anjson-capi-baseline | 8820 | 1764 | 4220 | 9056 | 4232 | 2032 |
| canada | anjson-capi-native | 8808 | 1752 | 4208 | 9044 | 4220 | 2020 |
| canada | anlang-direct | 6204 | 1416 | 3628 | 6392 | 3780 | - |
| canada | yyjson-default | 8692 | 1892 | 4220 | 9064 | 4248 | 2048 |
| canada | yyjson-insitu | 9000 | 1884 | 4212 | 9076 | 6460 | 2060 |
| canada | yyjson-pool | 9020 | 1892 | 4220 | 9104 | 9104 | 2088 |
| 34k | anjson-capi-baseline | 2092 | 1752 | 2040 | 2144 | 2088 | 2088 |
| 34k | anjson-capi-native | 2104 | 1748 | 2036 | 2140 | 2084 | 2084 |
| 34k | anlang-direct | 1580 | 1412 | 1464 | 1660 | 1612 | - |
| 34k | yyjson-default | 2068 | 1888 | 2048 | 2220 | 2220 | 2188 |
| 34k | yyjson-insitu | 2256 | 1888 | 2048 | 2260 | 2260 | 2228 |
| 34k | yyjson-pool | 2068 | 1892 | 2052 | 2216 | 2216 | 2180 |
| 5m | anjson-capi-baseline | 12548 | 1748 | 6888 | 12784 | 7012 | 2128 |
| 5m | anjson-capi-native | 12420 | 1764 | 6908 | 12804 | 7032 | 2148 |
| 5m | anlang-direct | 7340 | 1416 | 6312 | 7468 | 6580 | - |
| 5m | yyjson-default | 12184 | 1884 | 6896 | 12304 | 6972 | 2088 |
| 5m | yyjson-insitu | 12004 | 1896 | 6908 | 12332 | 11884 | 2116 |
| 5m | yyjson-pool | 12196 | 1900 | 6912 | 12328 | 12328 | 2108 |

Notes: anjson C API copies the input bytes, so `input` includes the original
buffer plus the library's private copy; AnLang direct pins the input string
zero-copy (no second input copy). yyjson default copies input internally; the
INSITU probe copies into a mutable padded buffer (`rss_copy_kb` in the JSON,
reflected in `hold`); the pool probe allocates the preallocated pool buffer
(`rss_pool_alloc_kb` and `pool_bytes` in the JSON). After freeing only the
document, the AnLang runtime/anjson allocator returns most RSS to the OS in
these probes; yyjson pool/INSITU retain their caller buffers until the
buffer-free step.

#### yyjson pool allocator buffer requirements

| Corpus | Minimum pool bytes | Allocated pool bytes (min + 4096) | Allocated / input |
| --- | ---: | ---: | ---: |
| twitter | 1263200 | 1267296 | 2.01x |
| citm | 3454592 | 3458688 | 2.00x |
| canada | 8254032 | 8258128 | 3.67x |
| 34k | 125936 | 130032 | 3.79x |
| 5m | 18333520 | 18337616 | 3.67x |

### Not compared / unsupported items

- **anjson C API zero-copy / borrow / INSITU:** not available. Exposing a C
  `(rawptr u8, len)` as a zero-copy AnLang string view requires a new compiler
  primitive and is deferred; this report measures yyjson INSITU and documents
  the gap (including the per-iteration copy cost).
- **Mutable DOM modification then serialization:** anjson has no mutable DOM
  API. anjson `minify_or`/`anjson_minify` validates and strips whitespace from
  input bytes; it is not DOM-to-JSON serialization. The `stringify` workload
  therefore labels the anjson column as minify-on-input and explains why
  canada.json output differs from `yyjson_write` (yyjson re-serializes numbers,
  while minify preserves original number tokens). For twitter, citm, 34k and
  5m the bytes happen to match.
- **Incremental / streaming parsing:** anjson has no streaming API; yyjson
  0.13.0 has `yyjson_incr_*`, which is not compared here.
- **AnLang direct access/stringify:** the reference AnLang direct column is
  measured for parse/free only; access and stringify tables cover the anjson C
  API and yyjson configurations.
- **C API `anjson_validate`/`minify` are not separately benchmarked here;**
  see `docs/BENCHMARKS.md` for validation and writer benchmarks.

### Benchmark limitations

- Host background load (load average ~4-6 during the run) makes absolute
  timings drift and small ratios (<5%) noisy; raw round samples and load
  averages are recorded in `build/bench_corpora.json`.
- Single machine, Linux x86_64, one CPU pinned; no cross-architecture claims.
- `yyjson` LTO changes code generation relative to plain `-O3 -march=native`;
  both columns are reported rather than choosing one.
- The INSITU copy cost is measured separately; the copy itself uses `memcpy`
  into a padded mutable buffer and is included in totals.
- Pool buffer size is the measured minimum plus 4096 bytes of headroom; pool
  initialization is inside the parse timer.

## Correctness: JSONTestSuite (`tests/json_testsuite_smoke.py`)

Source: [nst/JSONTestSuite](https://github.com/nst/JSONTestSuite), directory
`test_parsing/`. The local read-only snapshot is at
`~/projects/anjson-refs/JSONTestSuite-master` (no `.git` metadata in the
extracted copy; `test_parsing` contains 318 `.json` files: 95 `y_`, 188 `n_`,
35 `i_`; manifest SHA-256 over sorted filenames and file contents is
`49e2c2bf3d42389cd5391a7c828a6a9b8f8d101318ea18a09c3a2ccd642fe129`).
Override the directory with `$JSON_TEST_SUITE_DIR`; if absent the script
prints a skip and exits 0. Nothing from the suite is committed.

The script runs the full suite through the C ABI (`anjson_validate`,
`anjson_parse`, `anjson_free`, `anjson_type`, `anjson_path_len`), compares
against the compiled native AnLang module (`tests/correctness/anl_eval.anl`),
and runs yyjson 0.13.0 default flags as a reference oracle. `y_` files must
pass validate and parse (and free); `n_` files must fail validate and parse
with a reasonable 1-based error offset (checked to be in `1..len+1`); `i_`
files are recorded and compared with yyjson.

### Results

| Category | Files | anjson accepted/pass | yyjson default accepted/pass |
| --- | ---: | ---: | ---: |
| `y_` must accept | 95 | 95/95 pass | 95/95 pass |
| `n_` must reject | 188 | 188/188 pass | 188/188 pass |
| `i_` implementation-defined | 35 | accepted 6, rejected 29 | accepted 6, rejected 29 |

- anjson failures: `y_` 0, `n_` 0, validate/parse consistency 0, AnLang-native vs C ABI mismatches 0.
- Native AnLang module consistency: 318/318 files matched the C ABI on validate offset, parse success, parse error offset, root type and root length.
- Error offsets on `n_` files: zero offsets 0, out-of-range offsets 0, validate-vs-parse offset differences 0. Empty input (`n_structure_no_data.json`) reports offset 1 (`len+1`), the documented 1-based error position range being `1..len+1`.
- `i_` anjson/yyjson differences: 0 (list is empty in this run).

### Deep nesting

The script generates 10,000- and 100,000-level nested arrays (`[[[...1...]]]`)
and objects (`{"a":{"a":...1...}}`) and runs the C ABI probe
(`tests/correctness/deep_probe.c`) and the native AnLang module under a 60 s
timeout; it also runs a yyjson probe with default flags and with an explicit
`-DYYJSON_READER_DEPTH_LIMIT=1024` build for comparison. Timings are
single-run under host load; peak RSS is from `/usr/bin/time -v`.

| Kind | Depth | Anjson C ABI validate ms | Anjson C ABI parse ms | Anjson C ABI free ms | Anjson peak KB | AnLang direct wall ms / RSS KB | yyjson default parse | yyjson default ms / RSS KB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- | ---: |
| array | 10000 | 0.261 | 0.165 | 0.011 | 2256 | 2.837 / 1688 | accept | 0.145 / 2284 |
| array | 100000 | 2.253 | 1.982 | 0.095 | 4200 | 6.577 / 3840 | accept | 1.372 / 3904 |
| object | 10000 | 0.335 | 0.164 | 0.015 | 2352 | 2.717 / 1748 | accept | 0.276 / 2344 |
| object | 100000 | 3.380 | 2.968 | 0.082 | 5096 | 8.563 / 4228 | accept | 3.172 / 6664 |

yyjson 0.13.0 defaults: `YYJSON_READER_DEPTH_LIMIT` is defined as `0` in
`yyjson.h` (no compile-time policy limit), so the default build also accepts
10k and 100k nesting levels for both arrays and objects (iterative reader).
With `-DYYJSON_READER_DEPTH_LIMIT=1024`, both 10k cases are rejected with
error code 15 and message `depth_limit_exceeded`. anjson accepted both 10k
and 100k arrays and objects through validate/parse/free without stack
overflow; time and memory grow linearly with depth and remain bounded well
below the 60 s timeout.

## Fuzz: differential/robustness (`tests/fuzz_json_capi.py`)

Parameters for the recorded run: `--cases 2000 --seed 20261221` (the script
default), ASan batch 200 cases; mutation strategies cycle deterministically
across `byte_flip`, `byte_set`, `insert`, `delete`, `truncate`, `splice`,
`repeat` and `original` over seeds from the 318 JSONTestSuite samples and the
three corpora (25% corpus weight). Inputs are streamed to
`tests/correctness/fuzz_driver.c` over a length-prefixed stdin protocol; each
case calls `anjson_validate` and `anjson_parse`/`anjson_free` (plus
`yyjson_read` with default flags when yyjson sources are available). A 5 s
per-case alarm detects hangs; crashes/hangs would save the offending bytes
under `build/` and exit non-zero. The driver checks the
`validate()==0 <-> parse success` invariant, validate/parse error offsets and
free after every parsed document.

- Normal driver: 2000 cases, anjson accepted 254 / rejected 1746, consistency failures 0, validate-offset failures 0, parse-offset mismatches 0, free failures 0.
- yyjson default comparison: accepted 254 / rejected 1746, disagreements 0 (anjson accept/yyjson reject 0, anjson reject/yyjson accept 0); disagreement categories: 0 (none in this run; the script records direction/strategy/yyjson-error categories when they occur).
- ASan driver batch: 200 cases, anjson accepted 21, consistency failures 0, validate-offset failures 0, parse-offset mismatches 0, free failures 0.

Mutation-strategy breakdown (normal driver):

| Strategy | Cases | anjson accepted | yyjson accepted | disagreements |
| --- | ---: | ---: | ---: | ---: |
| byte_flip | 250 | 11 | 11 | 0 |
| byte_set | 250 | 10 | 10 | 0 |
| insert | 250 | 0 | 0 | 0 |
| delete | 250 | 47 | 47 | 0 |
| truncate | 250 | 11 | 11 | 0 |
| splice | 250 | 16 | 16 | 0 |
| repeat | 250 | 35 | 35 | 0 |
| original | 250 | 124 | 124 | 0 |

Limitations of the fuzz run:

- Penetration/findings are finite: 2,000 cases with one seed (and a 200-case
  ASan prefix) found no crashes, hangs, free failures, validate/parse
  mismatches or anjson/yyjson default-flag acceptance disagreements; this is
  not a proof of equivalence across all flags/strictness modes.
- The ASan driver (`-fsanitize=address`, `detect_leaks=0`) is instrumented;
  `build/libanjson.so` itself is not ASan-instrumented, so ASan coverage of
  AnLang library internals is limited to allocator interception and the C
  driver boundary. LeakSanitizer is disabled for this batch.
- Under `ulimit -v 2000000`, ASan cannot reserve its shadow memory; the script
  detects the startup allocation failure and reports the ASan batch as
  skipped (relax `ulimit -v` to run it). `make fuzz-json` is optional and not
  part of the default CI target.

## Known limitations and gaps

- **C ABI zero-copy/borrow/INSITU:** absent in anjson; requires a compiler
  primitive to expose a C `(rawptr u8, len)` as a zero-copy AnLang string
  view. yyjson INSITU is measured with explicit copy accounting.
- **Mutable DOM and incremental/streaming parsing:** absent in anjson;
  yyjson's `yyjson_incr_*` and mutable DOM APIs are not compared.
- **Error offsets:** 1-based byte offsets in `1..len+1`; empty input reports
  offset 1. On all 188 JSONTestSuite `n_` files validate and parse offsets
  matched; no offset invariant failures were found.
- **Deep nesting:** anjson has no fixed depth limit (tested to 100k arrays and
  objects); yyjson 0.13.0 defaults to `YYJSON_READER_DEPTH_LIMIT=0` (no
  compile-time limit) and accepts the same depths, while a build with
  `-DYYJSON_READER_DEPTH_LIMIT=1024` rejects depth 10k with error code 15.
- **Stringify:** anjson C API has no DOM-to-JSON fresh-write function;
  `anjson_minify` validates/minifies input bytes and therefore differs from
  `yyjson_write` on canada.json (original float tokens vs re-serialized
  doubles).
- **Benchmark noise:** single host with background load; absolute timings and
  small differences should be read with the raw samples in
  `build/bench_corpora.json`.

