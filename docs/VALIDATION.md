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
  average during the recorded run: `[6.13, 6.17, 6.27]` at start
  and `[6.61, 6.27, 6.30]` at end (1/5/15-minute). The host has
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
| anjson C API baseline | 517642.2 / 534482.2 | 153.3 / 200.7 | 0.0 / 0.0 | 517795.5 / 534682.9 | 1.220 / 1.182 | 1.220 / 1.181 | 0.804x / 0.758x |
| anjson C API native | 495495.1 / 502259.1 | 133.5 / 154.3 | 0.0 / 0.0 | 495628.5 / 502413.4 | 1.275 / 1.257 | 1.274 / 1.257 | 0.756x / 0.712x |
| AnLang direct native | 481704.9 / 494008.3 | 83.5 / 115.8 | 0.0 / 0.0 | 481788.4 / 494124.1 | 1.311 / 1.278 | 1.311 / 1.278 | 0.744x / 0.701x |
| yyjson native | 640831.7 / 664411.3 | 38362.7 / 40825.0 | 0.0 / 0.0 | 679194.4 / 705236.3 | 0.985 / 0.950 | 0.930 / 0.895 | 1.000x / 1.000x |
| yyjson native -flto | 610763.0 / 654130.3 | 39891.5 / 44194.4 | 0.0 / 0.0 | 650654.5 / 698324.7 | 1.034 / 0.965 | 0.971 / 0.904 | 0.985x / 0.990x |
| yyjson INSITU | 285607.0 / 310818.9 | 52.5 / 80.9 | 20959.0 / 23117.4 | 306618.5 / 334017.3 | 2.060 / 1.891 | 2.060 / 1.891 | 0.468x / 0.474x |
| yyjson pool | 311670.4 / 322259.4 | 44.7 / 75.0 | 0.0 / 0.0 | 311715.1 / 322334.4 | 2.026 / 1.960 | 2.026 / 1.959 | 0.485x / 0.457x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `14701824751398292877` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 520522.5 / 560811.9 | 949.9 / 1407.3 | 125.0 / 241.5 | 520647.5 / 561053.5 | 521597.4 / 562460.8 | 0.770x |
| anjson C API native | 503115.8 / 521349.3 | 1075.1 / 1204.5 | 145.5 / 190.7 | 503261.3 / 521540.0 | 504336.5 / 522744.5 | 0.716x |
| yyjson native | 638178.9 / 684379.5 | 2083.9 / 2305.4 | 38776.1 / 43587.1 | 676955.1 / 727966.6 | 679038.9 / 730272.0 | 1.000x |
| yyjson native -flto | 608859.2 / 654696.6 | 1858.9 / 2193.3 | 38839.1 / 42612.9 | 647698.3 / 697309.5 | 649557.2 / 699502.7 | 0.958x |
| yyjson INSITU | 289235.7 / 312833.3 | 1595.4 / 1862.9 | 65.7 / 87.1 | 310380.5 / 335975.9 | 311975.9 / 337838.7 | 0.463x |
| yyjson pool | 312974.1 / 346482.8 | 1531.7 / 1889.3 | 44.7 / 62.2 | 313018.7 / 346545.0 | 314550.4 / 348434.3 | 0.477x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `466906` B / FNV `16068712364105753698`; yyjson `466906` B / FNV `16068712364105753698`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 2576419.0 / 2647850.4 | 0.0 / 0.0 | 2576419.0 / 2647850.4 | 466906 | 16068712364105753698 |
| anjson C API native | 2479516.4 / 2567310.5 | 0.0 / 0.0 | 2479516.4 / 2567310.5 | 466906 | 16068712364105753698 |
| yyjson native | 226952.0 / 245148.5 | 44.3 / 59.2 | 226996.3 / 245207.7 | 466906 | 16068712364105753698 |
| yyjson native -flto | 191821.3 / 206344.4 | 39.5 / 45.6 | 191860.9 / 206390.0 | 466906 | 16068712364105753698 |
| yyjson INSITU | 225649.8 / 238784.0 | 44.4 / 51.8 | 225694.2 / 238835.8 | 466906 | 16068712364105753698 |
| yyjson pool | 224451.9 / 241598.3 | 37.0 / 60.3 | 224488.9 / 241658.7 | 466906 | 16068712364105753698 |

### Results: citm (1727204 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587822039052767831` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1082107.0 / 1112631.0 | 193.8 / 255.5 | 0.0 / 0.0 | 1082300.8 / 1112886.5 | 1.596 / 1.552 | 1.596 / 1.552 | 0.667x / 0.629x |
| anjson C API native | 1012358.6 / 1029750.2 | 176.2 / 275.5 | 0.0 / 0.0 | 1012534.9 / 1030025.8 | 1.706 / 1.677 | 1.706 / 1.677 | 0.617x / 0.582x |
| AnLang direct native | 943164.2 / 978241.2 | 121.5 / 185.1 | 0.0 / 0.0 | 943285.8 / 978426.4 | 1.831 / 1.766 | 1.831 / 1.765 | 0.586x / 0.553x |
| yyjson native | 1632544.0 / 1668743.1 | 98637.5 / 101532.6 | 0.0 / 0.0 | 1731181.5 / 1770275.8 | 1.058 / 1.035 | 0.998 / 0.976 | 1.000x / 1.000x |
| yyjson native -flto | 1478576.0 / 1505169.6 | 98594.5 / 104336.0 | 0.0 / 0.0 | 1577170.5 / 1609505.6 | 1.168 / 1.148 | 1.095 / 1.073 | 0.902x / 0.909x |
| yyjson INSITU | 691160.8 / 722879.9 | 126.8 / 167.9 | 107755.6 / 110151.8 | 799043.1 / 833199.5 | 2.162 / 2.073 | 2.162 / 2.073 | 0.433x / 0.471x |
| yyjson pool | 793905.2 / 828870.4 | 81.8 / 132.4 | 0.0 / 0.0 | 793987.0 / 829002.8 | 2.176 / 2.084 | 2.175 / 2.083 | 0.497x / 0.468x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `290772819130341962` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1081733.4 / 1105562.8 | 1004.9 / 1121.9 | 207.6 / 246.6 | 1081941.0 / 1105809.4 | 1082945.9 / 1106931.2 | 0.615x |
| anjson C API native | 1008410.4 / 1031396.5 | 770.4 / 1041.0 | 154.8 / 237.9 | 1008565.1 / 1031634.4 | 1009335.5 / 1032675.4 | 0.573x |
| yyjson native | 1615084.9 / 1692560.2 | 1447.5 / 1790.9 | 98487.9 / 106448.1 | 1713572.8 / 1799008.4 | 1715020.2 / 1800799.2 | 1.000x |
| yyjson native -flto | 1465003.4 / 1485347.1 | 1126.6 / 1472.1 | 96552.5 / 101233.5 | 1561555.9 / 1586580.6 | 1562682.5 / 1588052.8 | 0.882x |
| yyjson INSITU | 679352.6 / 704343.4 | 915.9 / 1841.8 | 90.6 / 118.5 | 785438.9 / 813669.6 | 786354.8 / 815511.4 | 0.453x |
| yyjson pool | 795033.5 / 829799.9 | 840.0 / 1247.6 | 56.4 / 96.6 | 795089.9 / 829896.5 | 795929.9 / 831144.1 | 0.462x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `500299` B / FNV `3293209312720290956`; yyjson `500299` B / FNV `3293209312720290956`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 4062820.4 / 4297784.2 | 0.0 / 0.0 | 4062820.4 / 4297784.2 | 500299 | 3293209312720290956 |
| anjson C API native | 3933406.5 / 4029816.9 | 0.0 / 0.0 | 3933406.5 / 4029816.9 | 500299 | 3293209312720290956 |
| yyjson native | 321569.1 / 326446.5 | 97.1 / 111.4 | 321666.2 / 326557.9 | 500299 | 3293209312720290956 |
| yyjson native -flto | 272865.1 / 281961.4 | 98.5 / 125.9 | 272963.6 / 282087.2 | 500299 | 3293209312720290956 |
| yyjson INSITU | 320463.6 / 343291.9 | 99.8 / 124.1 | 320563.4 / 343416.0 | 500299 | 3293209312720290956 |
| yyjson pool | 454814.0 / 469473.9 | 105.4 / 118.0 | 454919.4 / 469591.9 | 500299 | 3293209312720290956 |

### Results: canada (2251051 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587812143448113932` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1782781.8 / 1903362.2 | 112.2 / 361.6 | 0.0 / 0.0 | 1782894.0 / 1903723.8 | 1.263 / 1.183 | 1.263 / 1.182 | 0.677x / 0.677x |
| anjson C API native | 1785389.8 / 1901232.0 | 254.4 / 422.4 | 0.0 / 0.0 | 1785644.2 / 1901654.4 | 1.261 / 1.184 | 1.261 / 1.184 | 0.676x / 0.676x |
| AnLang direct native | 1656962.8 / 1713870.2 | 208.2 / 340.8 | 0.0 / 0.0 | 1657171.0 / 1714211.0 | 1.359 / 1.313 | 1.358 / 1.313 | 0.610x / 0.610x |
| yyjson native | 2702954.4 / 2811774.6 | 279.8 / 649.2 | 0.0 / 0.0 | 2703234.2 / 2812423.8 | 0.833 / 0.801 | 0.833 / 0.800 | 1.000x / 1.000x |
| yyjson native -flto | 2468987.6 / 2533429.0 | 292.4 / 424.8 | 0.0 / 0.0 | 2469280.0 / 2533853.8 | 0.912 / 0.889 | 0.912 / 0.888 | 0.901x / 0.901x |
| yyjson INSITU | 2469041.4 / 2650975.8 | 195.8 / 348.6 | 156406.4 / 184118.4 | 2625643.6 / 2835442.8 | 0.857 / 0.794 | 0.857 / 0.794 | 0.943x / 1.008x |
| yyjson pool | 2616084.6 / 2778196.2 | 91.8 / 206.0 | 0.0 / 0.0 | 2616176.4 / 2778402.2 | 0.860 / 0.810 | 0.860 / 0.810 | 0.988x / 0.988x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `1910247110859260125` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1778897.2 / 1932577.4 | 2457.6 / 4064.8 | 210.8 / 285.4 | 1779108.0 / 1932862.8 | 1781565.6 / 1936927.6 | 0.705x |
| anjson C API native | 1836136.0 / 1865374.4 | 2818.0 / 3848.8 | 133.8 / 271.4 | 1836269.8 / 1865645.8 | 1839087.8 / 1869494.6 | 0.680x |
| yyjson native | 2556764.8 / 2732502.0 | 13318.8 / 15773.8 | 141.4 / 359.4 | 2556906.2 / 2732861.4 | 2570225.0 / 2748635.2 | 1.000x |
| yyjson native -flto | 2516507.4 / 2571331.0 | 13836.4 / 15040.2 | 242.0 / 392.0 | 2516749.4 / 2571723.0 | 2530585.8 / 2586763.2 | 0.941x |
| yyjson INSITU | 2508066.8 / 2584378.4 | 13778.6 / 15527.2 | 205.8 / 317.6 | 2646642.6 / 2748417.8 | 2660421.2 / 2763945.0 | 1.006x |
| yyjson pool | 2604822.6 / 2754865.4 | 13544.2 / 16846.4 | 124.4 / 208.0 | 2604947.0 / 2755073.4 | 2618491.2 / 2771919.8 | 1.008x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `2251027` B / FNV `10206303068541759608`; yyjson `2090234` B / FNV `16242393110670391685`; byte-and-hash equal across backends: `False`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 21330433.0 / 22267070.4 | 0.0 / 0.0 | 21330433.0 / 22267070.4 | 2251027 | 10206303068541759608 |
| anjson C API native | 21848935.6 / 22885609.0 | 0.0 / 0.0 | 21848935.6 / 22885609.0 | 2251027 | 10206303068541759608 |
| yyjson native | 3003432.0 / 3230032.6 | 136.6 / 329.2 | 3003568.6 / 3230361.8 | 2090234 | 16242393110670391685 |
| yyjson native -flto | 3080026.8 / 3178164.6 | 119.4 / 261.6 | 3080146.2 / 3178426.2 | 2090234 | 16242393110670391685 |
| yyjson INSITU | 3019196.0 / 3313735.6 | 267.0 / 363.0 | 3019463.0 / 3314098.6 | 2090234 | 16242393110670391685 |
| yyjson pool | 3118240.6 / 3163210.2 | 145.2 / 295.8 | 3118385.8 / 3163506.0 | 2090234 | 16242393110670391685 |

### Results: 34k (34297 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587813242959742143` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 21862.0 / 23548.5 | 79.5 / 88.5 | 0.0 / 0.0 | 21941.5 / 23637.0 | 1.569 / 1.456 | 1.563 / 1.451 | 0.784x / 0.786x |
| anjson C API native | 20851.9 / 21864.8 | 78.4 / 86.8 | 0.0 / 0.0 | 20930.3 / 21951.7 | 1.645 / 1.569 | 1.639 / 1.562 | 0.728x / 0.730x |
| AnLang direct native | 19695.3 / 20630.5 | 49.1 / 52.1 | 0.0 / 0.0 | 19744.4 / 20682.6 | 1.741 / 1.662 | 1.737 / 1.658 | 0.687x / 0.688x |
| yyjson native | 28736.0 / 30019.6 | 56.5 / 59.7 | 0.0 / 0.0 | 28792.5 / 30079.3 | 1.194 / 1.142 | 1.191 / 1.140 | 1.000x / 1.000x |
| yyjson native -flto | 24086.4 / 25797.3 | 55.3 / 60.8 | 0.0 / 0.0 | 24141.7 / 25858.1 | 1.424 / 1.329 | 1.421 / 1.326 | 0.859x / 0.860x |
| yyjson INSITU | 28215.8 / 29297.0 | 39.5 / 42.9 | 1337.6 / 1353.7 | 29592.9 / 30693.5 | 1.161 / 1.119 | 1.159 / 1.117 | 0.976x / 1.020x |
| yyjson pool | 29293.5 / 30884.0 | 33.8 / 35.4 | 0.0 / 0.0 | 29327.3 / 30919.4 | 1.171 / 1.111 | 1.169 / 1.109 | 1.029x / 1.028x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `9885509496863027320` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 22664.1 / 23392.5 | 831.3 / 870.3 | 82.8 / 85.3 | 22746.9 / 23477.7 | 23578.2 / 24348.0 | 0.756x |
| anjson C API native | 21821.4 / 22590.4 | 765.3 / 805.8 | 81.8 / 88.9 | 21903.3 / 22679.3 | 22668.6 / 23485.1 | 0.730x |
| yyjson native | 29366.8 / 30562.4 | 1494.7 / 1556.9 | 60.2 / 70.1 | 29427.0 / 30632.5 | 30921.7 / 32189.4 | 1.000x |
| yyjson native -flto | 24818.7 / 25392.5 | 1498.0 / 1555.8 | 57.2 / 60.1 | 24875.9 / 25452.6 | 26373.9 / 27008.4 | 0.839x |
| yyjson INSITU | 28044.4 / 29090.9 | 1514.0 / 1563.7 | 40.0 / 41.5 | 29134.8 / 30192.6 | 30648.8 / 31756.3 | 0.987x |
| yyjson pool | 28852.4 / 29937.3 | 1458.6 / 1500.6 | 33.4 / 34.3 | 28885.9 / 29971.6 | 30344.4 / 31472.2 | 0.978x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `34297` B / FNV `321509901489309282`; yyjson `34297` B / FNV `321509901489309282`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 109355.8 / 117185.8 | 0.0 / 0.0 | 109355.8 / 117185.8 | 34297 | 321509901489309282 |
| anjson C API native | 106477.4 / 108779.1 | 0.0 / 0.0 | 106477.4 / 108779.1 | 34297 | 321509901489309282 |
| yyjson native | 32498.2 / 35000.2 | 37.6 / 40.5 | 32535.8 / 35040.7 | 34297 | 321509901489309282 |
| yyjson native -flto | 25926.1 / 27610.2 | 36.2 / 40.4 | 25962.3 / 27650.6 | 34297 | 321509901489309282 |
| yyjson INSITU | 32968.2 / 34658.0 | 36.7 / 40.4 | 33004.9 / 34698.4 | 34297 | 321509901489309282 |
| yyjson pool | 33144.2 / 38165.2 | 37.4 / 52.3 | 33181.6 / 38217.5 | 34297 | 321509901489309282 |

### Results: 5m (5000000 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587808844913229299` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1096383.6 / 1286323.0 | 249.4 / 425.2 | 0.0 / 0.0 | 1096633.0 / 1286748.2 | 4.560 / 3.887 | 4.559 / 3.886 | 0.474x / 0.474x |
| anjson C API native | 1072302.4 / 1225784.8 | 198.6 / 376.6 | 0.0 / 0.0 | 1072501.0 / 1226161.4 | 4.663 / 4.079 | 4.662 / 4.078 | 0.452x / 0.452x |
| AnLang direct native | 1042098.8 / 1148850.0 | 32949.2 / 35765.6 | 0.0 / 0.0 | 1075048.0 / 1184615.6 | 4.798 / 4.352 | 4.651 / 4.221 | 0.423x / 0.437x |
| yyjson native | 2529941.4 / 2712831.2 | 234.2 / 473.0 | 0.0 / 0.0 | 2530175.6 / 2713304.2 | 1.976 / 1.843 | 1.976 / 1.843 | 1.000x / 1.000x |
| yyjson native -flto | 2570582.6 / 2680502.2 | 243.4 / 509.0 | 0.0 / 0.0 | 2570826.0 / 2681011.2 | 1.945 / 1.865 | 1.945 / 1.865 | 0.988x / 0.988x |
| yyjson INSITU | 2126232.2 / 2216654.8 | 276.2 / 360.8 | 400281.8 / 440685.8 | 2526790.2 / 2657701.4 | 1.979 / 1.882 | 1.979 / 1.881 | 0.817x / 0.980x |
| yyjson pool | 2644105.0 / 2712980.0 | 88.4 / 163.0 | 0.0 / 0.0 | 2644193.4 / 2713143.0 | 1.891 / 1.843 | 1.891 / 1.843 | 1.000x / 1.000x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `12100583286773281181` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1088791.0 / 1212747.8 | 1353.4 / 2261.4 | 190.2 / 375.6 | 1088981.2 / 1213123.4 | 1090334.6 / 1215384.8 | 0.448x |
| anjson C API native | 1119186.6 / 1203299.8 | 1370.2 / 1843.6 | 171.6 / 325.6 | 1119358.2 / 1203625.4 | 1120728.4 / 1205469.0 | 0.445x |
| yyjson native | 2633758.0 / 2705451.4 | 4358.6 / 5082.0 | 263.0 / 350.2 | 2634021.0 / 2705801.6 | 2638379.6 / 2710883.6 | 1.000x |
| yyjson native -flto | 2577784.4 / 2696853.8 | 4580.6 / 5839.0 | 177.0 / 440.0 | 2577961.4 / 2697293.8 | 2582542.0 / 2703132.8 | 0.997x |
| yyjson INSITU | 2227512.8 / 2293088.4 | 4957.0 / 6047.4 | 216.8 / 399.4 | 2613361.4 / 2773105.4 | 2618318.4 / 2779152.8 | 1.025x |
| yyjson pool | 2627293.2 / 2758010.8 | 4030.0 / 5470.8 | 70.2 / 138.8 | 2627363.4 / 2758149.6 | 2631393.4 / 2763620.4 | 1.019x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `5000000` B / FNV `7922770338457422726`; yyjson `5000000` B / FNV `7922770338457422726`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 8274534.8 / 8666953.2 | 0.0 / 0.0 | 8274534.8 / 8666953.2 | 5000000 | 7922770338457422726 |
| anjson C API native | 8386836.0 / 8681244.2 | 0.0 / 0.0 | 8386836.0 / 8681244.2 | 5000000 | 7922770338457422726 |
| yyjson native | 566541.0 / 606509.0 | 138.6 / 205.6 | 566679.6 / 606714.6 | 5000000 | 7922770338457422726 |
| yyjson native -flto | 559951.4 / 606743.8 | 148.8 / 276.0 | 560100.2 / 607019.8 | 5000000 | 7922770338457422726 |
| yyjson INSITU | 570903.0 / 615696.6 | 116.4 / 210.2 | 571019.4 / 615906.8 | 5000000 | 7922770338457422726 |
| yyjson pool | 541530.0 / 592572.4 | 124.8 / 183.6 | 541654.8 / 592756.0 | 5000000 | 7922770338457422726 |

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
| twitter | anjson-capi-baseline | 3808 | 1716 | 2592 | 3832 | 2804 | 2184 |
| twitter | anjson-capi-native | 3544 | 1748 | 2624 | 3816 | 2788 | 2168 |
| twitter | anlang-direct | 2588 | 1412 | - | 2600 | 2384 | - |
| twitter | yyjson-default | 3664 | 1892 | 2640 | 3720 | 2672 | 2052 |
| twitter | yyjson-insitu | 3588 | 1908 | 2656 | 3752 | 3324 | 2084 |
| twitter | yyjson-pool | 3712 | 1896 | 2644 | 3768 | 3768 | 2100 |
| citm | anjson-capi-baseline | 5848 | 1748 | 3692 | 6032 | 3744 | 2056 |
| citm | anjson-capi-native | 5792 | 1760 | 3704 | 6024 | 3736 | 2048 |
| citm | anlang-direct | 3740 | 1412 | - | 3856 | 3268 | - |
| citm | yyjson-default | 6280 | 1868 | 3684 | 6428 | 3744 | 2056 |
| citm | yyjson-insitu | 6412 | 1888 | 3704 | 6436 | 5440 | 2064 |
| citm | yyjson-pool | 6312 | 1896 | 3712 | 6460 | 6460 | 2084 |
| canada | anjson-capi-baseline | 8984 | 1764 | 4220 | 9084 | 4260 | 2060 |
| canada | anjson-capi-native | 8676 | 1760 | 4220 | 9080 | 4256 | 2056 |
| canada | anlang-direct | 6204 | 1412 | - | 6388 | 3776 | - |
| canada | yyjson-default | 8832 | 1908 | 4236 | 9092 | 4276 | 2076 |
| canada | yyjson-insitu | 8960 | 1896 | 4224 | 9112 | 6496 | 2096 |
| canada | yyjson-pool | 8992 | 1896 | 4224 | 9072 | 9072 | 2056 |
| 34k | anjson-capi-baseline | 2244 | 1776 | 2064 | 2208 | 2152 | 2152 |
| 34k | anjson-capi-native | 1968 | 1776 | 2064 | 2208 | 2152 | 2152 |
| 34k | anlang-direct | 1640 | 1412 | - | 1660 | 1612 | - |
| 34k | yyjson-default | 2252 | 1896 | 2056 | 2236 | 2236 | 2204 |
| 34k | yyjson-insitu | 2264 | 1864 | 2024 | 2212 | 2212 | 2180 |
| 34k | yyjson-pool | 2264 | 1892 | 2052 | 2260 | 2260 | 2224 |
| 5m | anjson-capi-baseline | 12736 | 1768 | 6908 | 12840 | 7068 | 2184 |
| 5m | anjson-capi-native | 12552 | 1756 | 6896 | 12832 | 7060 | 2176 |
| 5m | anlang-direct | 7340 | 1412 | - | 7464 | 6576 | - |
| 5m | yyjson-default | 12172 | 1880 | 6892 | 12280 | 6948 | 2064 |
| 5m | yyjson-insitu | 12144 | 1908 | 6920 | 12320 | 11872 | 2104 |
| 5m | yyjson-pool | 11940 | 1912 | 6924 | 12292 | 12292 | 2072 |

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

- Host background load (load average ~6.1-6.6 during the run) makes absolute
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

## INSITU, pool and read flags

The extended read ABI (`anjson_parse_ex`, `anjson_parse_insitu`, pool
`anjson_pool_init/free/reset/used/parse`, and `anjson_path_raw`) is covered by
`tests/json_read_modes_smoke.py` (ctypes) and `tests/read_modes_c_smoke.c`
(C11, `make read-modes-test`).

### Tests and observed results

- `make check build lib builder-test capi-test read-modes-test` (under
  `ulimit -v 2000000`): `capi_smoke ok (92 checks)`, `capi_c_smoke ok
  (82 checks)`, `builder_smoke: 789 checks ok`, `builder_c_smoke: 64 checks
  ok`, `json_read_modes_smoke ok (1008 checks)`, `read_modes_c_smoke ok (3379
  checks)`.
- `make json-testsuite-test`: JSONTestSuite y 95/95, n 188/188, i accepted
  6/rejected 29; C ABI consistency failures 0; native AnLang 318/318 matched;
  yyjson 0.13.0 default y 95/95, n 188/188, i 6/29; i_ differences 0; deep
  10k/100k arrays and objects pass (C ABI and direct).
- INSITU/pool mode sweep over the same 318 JSONTestSuite files (ctypes
  script): y 95/95 accepted, n 188/188 rejected, i accepted 6/rejected 29 in
  default, INSITU and pool modes; acceptance/root-type/root-len mismatches 0.
  Error offsets matched default on 313/318 files; 5 malformed-escape files
  differ in which position inside the escape the in-place string decoder
  reports (all remain 1-based in `1..len+1`, same `ANJSON_ERR_PARSE`).
- Flag differential against yyjson 0.13.0 (`json_read_modes_smoke.py`):
  3,240 input/flag pairs (all 15 supported flags bits 0..14 individually,
  combinations including composite JSON5, and INSITU), acceptance differences
  0, canonical root value differences 0 (raw tokens, strings, numbers,
  booleans, null, container roots). Error offsets on rejected pairs:
  1,685 matched `anjson_offset == yyjson_pos + 1`; 321 differed (1-based
  parser position vs yyjson's error position on malformed escapes,
  structures and literals). A separate audit of the 89 JSON5 official
  `.json/.json5/.js` files with the composite JSON5 flags gives 0
  acceptance/value differences against yyjson 0.13.0.
- `make parity` (113 cases, deep=2000/10000, reuse=1000, ASan batched) passes;
  `make fuzz-json` 2000 normal cases seed 20261221 matches yyjson default with
  0 disagreements / 0 consistency/free failures; the 200-case ASan batch passes
  when run with relaxed `ulimit -v` (ASan shadow reservation requires it).
- INSITU buffer/lifetime checks: sample mutation matches yyjson
  (`"a\0:12,"s\0:"hi\nA\0u0041",...`); guard bytes before/after an exact-length
  buffer stay untouched; an unaligned `data` pointer parses; `anjson_free`
  leaves the input buffer byte-identical; embedded NUL works with
  `ALLOW_INVALID_UNICODE` (explicit length preserved); C11 guard-page tests
  (`mmap` + `PROT_NONE` before/after the input page boundary) pass for INSITU,
  `parse_ex` and pool-insitu.
- Pool checks: invalid init NULL/too-small returns 0; parse/query/type values
  match default; `used` includes copied input and excludes borrowed input;
  `anjson_free` sets `used` to 0; failed parse returns `ANJSON_ERR_PARSE` with
  positive offset and `used=0`, and the pool is reusable; too-small pool
  returns `ANJSON_ERR_NO_MEMORY`; freed pool handles are rejected; 1000
  parse/free cycles on one pool pass with `used` reset each cycle and measured
  VmRSS before/after `1792/1792 KB` (delta 0; second 1000-cycle batch delta 0).
- Deep nesting 10k/100k in default, INSITU and pool modes passes (C11 and
  ctypes); maximum input length for new read modes is 16,777,215 bytes.

### Flags classification vs yyjson 0.13.0

| Class | Items |
| --- | --- |
| Aligned semantics (differential acceptance/value 0 diffs) | `INSITU` in-place mutation/unescaping, `STOP_WHEN_DONE`, `ALLOW_TRAILING_COMMAS`, `ALLOW_COMMENTS`, `ALLOW_INF_AND_NAN` (case-insensitive inf/infinity/nan, optional leading `-`; `+Infinity` rejected without `ALLOW_EXT_NUMBER`, accepted as `+inf` with it), `NUMBER_AS_RAW` (all numbers and inf/nan literals as raw tokens), `ALLOW_INVALID_UNICODE` (invalid UTF-8 and unescaped control bytes allowed; invalid escapes still rejected), `BIGNUM_AS_RAW` (integers outside 64-bit signed/unsigned and real numbers outside finite double range; overridden by `NUMBER_AS_RAW`), `ALLOW_BOM` (one leading BOM), `ALLOW_EXT_NUMBER` (hex `0x`, leading `+`, leading/trailing dot), `ALLOW_EXT_ESCAPE` (extra/hex/line-continuation/unknown escapes), `ALLOW_EXT_WHITESPACE` (VT/FF and Unicode separators), `ALLOW_SINGLE_QUOTED_STR`, `ALLOW_UNQUOTED_KEY` (identifier plus `\u` escapes), `ALLOW_UNESCAPED_CTRL` (non-EOL controls), and composite `ANJSON_READ_JSON5`. |
| Documented differences / limits | anjson error codes use negative `anjson_status` values (`-4` parse, `-2` no memory, `-1` invalid argument) rather than yyjson positive read codes; offsets are 1-based and 321/3,240 differential pairs report a different error position; extension/JSON5 flags use the in-place flag parser and are not performance-tuned; unsupported bits are 15 and above; new read modes cap input at 16,777,215 bytes; pool uses a caller-provided arena (no allocator callback API); `anjson_parse_ex`/pool support only one live document per pool. |

## Known limitations and gaps

- **C ABI zero-copy/borrow/INSITU:** now implemented via
  `anjson_parse_insitu`/`ANJSON_READ_INSITU` and `anjson_parse_ex`; input is
  borrowed for string/raw tokens, unescaped in place with NUL termination, and
  must stay alive until `anjson_free`. Pool mode uses a caller-provided fixed
  arena (minimum 512 bytes), not a callback allocator; pool parse allocates
  nothing from the AnLang heap.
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


### Follow-up round results

The follow-up round (`results/evidence_insitu_pool_final.json/.csv`, EVIDENCE
§14) implements read flags bits 9..14/JSON5 and measures the parser/free/RSS
work. The 12 representative corpora still do **not** reach all-metrics
<=0.769x on either INSITU or pool (0/12 full-pass each; partial pass counts and
full ratios are in EVIDENCE §14.1), 34KB isolated free minimum was 47-51 ns vs
the 45.9 ns target, and 5MB peak RSS remained above yyjson-default (12188 vs
11860 KB; insitu 12144 vs 11996 KB; pool 12124 vs 12080 KB in that run).
Tests after the final changes: json_read_modes_smoke 1008 checks,
read_modes_c_smoke 3379 checks, JSONTestSuite 318 files with 0 mode
mismatches, flag differential 3,240 pairs with 0 acceptance/value differences
(321 offset differences), 89 JSON5 files with 0 diffs, parity 113
cases/deep=2000/10000/reuse=1000 ASan under relaxed ulimit, fuzz 2000 normal +
200 ASan, pool 1000-cycle VmRSS delta 0 KB (1792 -> 1792 KB).

### Second follow-up round results

The second follow-up round (`results/evidence_insitu_pool_opt2.json/.csv`,
EVIDENCE §15) replaces the strict default/INSITU/pool parser with the
cached-window `parse_doc_strict_v2` and records 3 alternating passes x 15
rounds. The 12 representative corpora still do **not** reach all five metrics
<=0.769x on either mode (0/12 full-pass each; partial passes 19/60 INSITU and
23/60 pool; query and pool-free pass most cells, parse/parse+free still miss on
string/whitespace-heavy corpora and pool parse includes the input copy). 34KB
isolated free minimum was 48.9 ns on CPU2 (56.6 ns loaded CPU0; tiny `{}`
floor 32.3-37.4 ns) vs the 45.9 ns target; 5MB default peak RSS was 12068 KB vs
yyjson-default 11700 KB (insitu 12140 vs 11860 KB; pool 12164 vs 12080 KB;
recorded as unmet with run variance in §14).

Correctness after the final changes (`7a3fdf8`): full `TMPDIR=/tmp make
test` passed (exit 0) and `make check build lib builder-test capi-test
read-modes-test yyjson-compat-test` passed
(`capi_smoke 92`, `capi_c_smoke 82`, `builder_smoke 789`,
`builder_c_smoke 64`, `json_read_modes_smoke 1008`, `read_modes_c_smoke
3379`, `yyjson_compat_c_smoke 487`/33 symbols); `json_smoke.py`,
`json_corpus.py` (43 cases), `json_query_smoke.py`, `json_writer_smoke.py`,
`json_unescape_smoke.py`, `json_pointer_smoke.py` passed; JSONTestSuite 318
files y 95/95, n 188/188, i accepted 6/rejected 29, 318/318 native consistency,
mode sweep 0 mismatches; flag differential 3,240 pairs 0 acceptance/value
diffs and 89 JSON5 files 0 diffs; parity 113 cases with deep=2000/10000 and
reuse=1000 passed under relaxed `ulimit -v`; fuzz 2000 normal + 200 ASan passed;
pool 1000-cycle VmRSS delta 0 KB (1796 -> 1796 KB). ASan tests require relaxed
`ulimit -v` because the shadow mapping does not fit under the 2 GiB cap.

### Third follow-up round results

The third follow-up round (`results/evidence_insitu_pool_opt3.json/.csv`,
EVIDENCE §16) uses the same 12 representative corpora, manifest iteration
counts, 3 alternating passes x 15 rounds and pinned CPU 0 protocol after
streamlining the strict scanner, UTF-8 validation and strict in-place string
decoder (`bf1d36a`, `44137b6`). It records **0/12 full-pass INSITU and 0/12
full-pass pool** (partial passes 14/60 and 16/60); parse/parse+free/
parse+query+free still exceed 0.769x on most corpora and query misses some
object-heavy corpora in this high-load run. Raw per-round samples and all
min/median/p10/p90 values are in the JSON/CSV; host load was
`[10.47, 10.69, 10.27]` -> `[13.72, 11.94, 10.85]` and checksums matched
(0 anomalies).

`results/evidence_mem_opt3.txt` records the same-session probes: 5MB peak RSS
native `12184` vs yyjson-default `12188` KB (pass), insitu `11888` vs
`12168` KB (pass), pool `12140` vs `11848` KB (miss in the saved rerun;
earlier probe 11836 vs 12004 KB, run variance ~0.3 MB). Isolated 34KB native
free minimum was `44 ns` in the saved CPU2 rerun (earlier probe `37 ns`;
range `37-61 ns` under concurrent load; pool O(1) `20-31 ns`) vs the `45.9 ns`
target, and pool 1000-cycle VmRSS delta remained 0 KB.

Correctness after the final changes (`44137b6`): `make check` passed;
`TMPDIR=/tmp make test` under `ulimit -v 2000000` reached parity and failed at
ASan shadow allocation, so ASan-touching gates were rerun without the virtual
memory cap: parity passed `113 cases, deep=2000/10000, reuse=1000` (including
ASan leak checks), `make smoke` passed all six scripts plus
`build/anjson_smoke`, and `make capi-test builder-test read-modes-test`
passed (`capi_smoke 92`, `capi_c_smoke 82`, `builder_smoke 789`,
`builder_c_smoke 64`, `json_read_modes_smoke 1008`, `read_modes_c_smoke
3379` with pool 1000-cycle VmRSS delta 0 KB). `make yyjson-compat-test`
passed (`487` C checks, 33 exported symbols); JSONTestSuite 318 files
(y 95/95, n 188/188, i accepted 6 / rejected 29, 318/318 native consistency,
mode sweep 0 mismatches, 5 offset differences) and the 3,240-pair yyjson flags
differential (0 acceptance/value diffs) passed; `fuzz_json_capi.py --cases
2000 --no-asan` and the 200-case ASan fuzz batch passed with 0
disagreements/consistency/free failures. ASan requires removing `ulimit -v`
because its shadow mapping cannot fit under 2 GiB.
