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
  average during the recorded run: `[4.26, 5.06, 5.06]` at start
  and `[4.34, 4.99, 5.03]` at end (1/5/15-minute). The host has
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
| anjson C API baseline | 1162884.1 / 1242134.6 | 45117.9 / 47245.7 | 0.0 / 0.0 | 1208002.1 / 1289380.3 | 0.543 / 0.508 | 0.523 / 0.490 | 2.393x / 2.345x |
| anjson C API native | 1065943.0 / 1236877.4 | 39944.1 / 47210.0 | 0.0 / 0.0 | 1105887.1 / 1284087.4 | 0.592 / 0.511 | 0.571 / 0.492 | 2.383x / 2.335x |
| AnLang direct native | 874825.7 / 1006426.3 | 21697.7 / 24970.0 | 0.0 / 0.0 | 896523.5 / 1031396.3 | 0.722 / 0.627 | 0.704 / 0.612 | 1.939x / 1.876x |
| yyjson native | 467738.2 / 519077.3 | 28492.8 / 30769.2 | 0.0 / 0.0 | 496231.0 / 549846.5 | 1.350 / 1.217 | 1.273 / 1.149 | 1.000x / 1.000x |
| yyjson native -flto | 445448.8 / 478993.7 | 28280.2 / 30567.7 | 0.0 / 0.0 | 473729.0 / 509561.5 | 1.418 / 1.318 | 1.333 / 1.239 | 0.923x / 0.927x |
| yyjson INSITU | 216933.5 / 230820.0 | 32.4 / 39.3 | 15631.7 / 16767.8 | 232597.6 / 247627.1 | 2.715 / 2.551 | 2.715 / 2.550 | 0.445x / 0.450x |
| yyjson pool | 228908.8 / 241782.8 | 30.1 / 37.8 | 0.0 / 0.0 | 228938.9 / 241820.6 | 2.759 / 2.612 | 2.758 / 2.611 | 0.466x / 0.440x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `14701824751398292877` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1283918.5 / 1335330.1 | 4404.3 / 4648.7 | 49671.1 / 51387.4 | 1333589.5 / 1386717.5 | 1337993.9 / 1391366.2 | 2.276x |
| anjson C API native | 1280195.4 / 1299039.3 | 4220.0 / 4530.1 | 49628.2 / 51208.7 | 1329823.6 / 1350247.9 | 1334043.6 / 1354778.1 | 2.216x |
| yyjson native | 558098.4 / 573934.1 | 1509.3 / 1749.1 | 34321.3 / 35631.9 | 592419.7 / 609566.1 | 593929.1 / 611315.1 | 1.000x |
| yyjson native -flto | 533199.1 / 552139.9 | 1623.1 / 1782.0 | 34197.1 / 35368.2 | 567396.2 / 587508.1 | 569019.3 / 589290.1 | 0.964x |
| yyjson INSITU | 253357.9 / 265501.6 | 1337.5 / 1426.9 | 37.6 / 52.3 | 271533.5 / 284808.9 | 272871.0 / 286235.8 | 0.468x |
| yyjson pool | 271482.4 / 286531.9 | 1234.7 / 1492.8 | 36.7 / 44.3 | 271519.1 / 286576.3 | 272753.8 / 288069.1 | 0.471x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `466906` B / FNV `16068712364105753698`; yyjson `466906` B / FNV `16068712364105753698`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 2893578.1 / 2949961.5 | 0.0 / 0.0 | 2893578.1 / 2949961.5 | 466906 | 16068712364105753698 |
| anjson C API native | 2808882.9 / 2879640.3 | 0.0 / 0.0 | 2808882.9 / 2879640.3 | 466906 | 16068712364105753698 |
| yyjson native | 202163.7 / 215294.9 | 34.3 / 38.7 | 202197.9 / 215333.6 | 466906 | 16068712364105753698 |
| yyjson native -flto | 168752.0 / 178454.8 | 34.5 / 41.9 | 168786.5 / 178496.7 | 466906 | 16068712364105753698 |
| yyjson INSITU | 201707.2 / 208690.3 | 35.1 / 41.1 | 201742.3 / 208731.4 | 466906 | 16068712364105753698 |
| yyjson pool | 199251.2 / 207267.1 | 34.7 / 37.9 | 199285.9 / 207305.0 | 466906 | 16068712364105753698 |

### Results: citm (1727204 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587822039052767831` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1554931.0 / 1586983.8 | 111.9 / 146.9 | 0.0 / 0.0 | 1555042.9 / 1587130.6 | 1.111 / 1.088 | 1.111 / 1.088 | 1.145x / 1.078x |
| anjson C API native | 1641170.2 / 1673964.6 | 111.0 / 159.0 | 0.0 / 0.0 | 1641281.2 / 1674123.6 | 1.052 / 1.032 | 1.052 / 1.032 | 1.208x / 1.137x |
| AnLang direct native | 1394643.1 / 1456312.1 | 73.0 / 92.5 | 0.0 / 0.0 | 1394716.1 / 1456404.6 | 1.238 / 1.186 | 1.238 / 1.186 | 1.051x / 0.989x |
| yyjson native | 1278174.5 / 1385493.1 | 76254.0 / 86367.0 | 0.0 / 0.0 | 1354428.5 / 1471860.1 | 1.351 / 1.247 | 1.275 / 1.173 | 1.000x / 1.000x |
| yyjson native -flto | 1138791.1 / 1247538.1 | 79110.4 / 86987.1 | 0.0 / 0.0 | 1217901.5 / 1334525.2 | 1.517 / 1.384 | 1.418 / 1.294 | 0.900x / 0.907x |
| yyjson INSITU | 501932.2 / 559495.6 | 72.1 / 87.6 | 73932.6 / 81001.4 | 575937.0 / 640584.6 | 2.999 / 2.697 | 2.999 / 2.696 | 0.404x / 0.435x |
| yyjson pool | 611601.5 / 707925.8 | 59.4 / 69.4 | 0.0 / 0.0 | 611660.9 / 707995.1 | 2.824 / 2.440 | 2.824 / 2.440 | 0.511x / 0.481x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `290772819130341962` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 1611646.4 / 1678303.9 | 4034.8 / 4598.2 | 147.8 / 190.8 | 1611794.1 / 1678494.6 | 1615828.9 / 1683092.9 | 1.046x |
| anjson C API native | 1693046.1 / 1734728.6 | 3884.4 / 4194.5 | 144.9 / 194.9 | 1693191.0 / 1734923.5 | 1697075.4 / 1739118.0 | 1.081x |
| yyjson native | 1412063.5 / 1513016.1 | 1250.6 / 2273.0 | 85508.9 / 93387.0 | 1497572.4 / 1606403.1 | 1498823.0 / 1608676.1 | 1.000x |
| yyjson native -flto | 1268277.4 / 1353431.1 | 927.4 / 2120.6 | 85609.6 / 91666.9 | 1353887.0 / 1445098.0 | 1354814.4 / 1447218.6 | 0.900x |
| yyjson INSITU | 597915.6 / 669057.4 | 708.0 / 1355.4 | 90.0 / 105.4 | 688010.4 / 766337.2 | 688718.4 / 767692.6 | 0.477x |
| yyjson pool | 706425.5 / 770105.4 | 676.5 / 1236.2 | 48.6 / 63.0 | 706474.1 / 770168.4 | 707150.6 / 771404.6 | 0.480x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `500299` B / FNV `3293209312720290956`; yyjson `500299` B / FNV `3293209312720290956`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 5536861.0 / 5953896.2 | 0.0 / 0.0 | 5536861.0 / 5953896.2 | 500299 | 3293209312720290956 |
| anjson C API native | 5077833.9 / 5163564.2 | 0.0 / 0.0 | 5077833.9 / 5163564.2 | 500299 | 3293209312720290956 |
| yyjson native | 296563.1 / 302887.1 | 84.5 / 97.5 | 296647.6 / 302984.6 | 500299 | 3293209312720290956 |
| yyjson native -flto | 252843.1 / 257090.1 | 78.8 / 100.8 | 252921.9 / 257190.9 | 500299 | 3293209312720290956 |
| yyjson INSITU | 298302.0 / 303427.4 | 81.9 / 101.1 | 298383.9 / 303528.5 | 500299 | 3293209312720290956 |
| yyjson pool | 298672.0 / 303305.1 | 81.4 / 93.0 | 298753.4 / 303398.1 | 500299 | 3293209312720290956 |

### Results: canada (2251051 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587812143448113932` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 3072324.4 / 3243113.0 | 177.6 / 234.0 | 0.0 / 0.0 | 3072502.0 / 3243347.0 | 0.733 / 0.694 | 0.733 / 0.694 | 1.361x / 1.361x |
| anjson C API native | 3237623.0 / 3403456.8 | 147.6 / 261.4 | 0.0 / 0.0 | 3237770.6 / 3403718.2 | 0.695 / 0.661 | 0.695 / 0.661 | 1.428x / 1.428x |
| AnLang direct native | 2926550.2 / 2995855.0 | 104.8 / 148.2 | 0.0 / 0.0 | 2926655.0 / 2996003.2 | 0.769 / 0.751 | 0.769 / 0.751 | 1.257x / 1.257x |
| yyjson native | 2344114.8 / 2382580.4 | 149.8 / 208.0 | 0.0 / 0.0 | 2344264.6 / 2382788.4 | 0.960 / 0.945 | 0.960 / 0.945 | 1.000x / 1.000x |
| yyjson native -flto | 2159175.8 / 2225342.6 | 162.6 / 221.0 | 0.0 / 0.0 | 2159338.4 / 2225563.6 | 1.043 / 1.012 | 1.042 / 1.011 | 0.934x / 0.934x |
| yyjson INSITU | 2182121.2 / 2328756.6 | 113.6 / 162.6 | 124876.4 / 132924.0 | 2307111.2 / 2461843.2 | 0.976 / 0.914 | 0.976 / 0.914 | 0.977x / 1.033x |
| yyjson pool | 2395150.0 / 2446976.8 | 73.0 / 82.6 | 0.0 / 0.0 | 2395223.0 / 2447059.4 | 0.940 / 0.920 | 0.940 / 0.920 | 1.027x / 1.027x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `1910247110859260125` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 3189362.8 / 3255325.6 | 33995.2 / 34803.8 | 135.2 / 179.4 | 3189498.0 / 3255505.0 | 3223493.2 / 3290308.8 | 1.388x |
| anjson C API native | 3246408.2 / 3401275.6 | 28335.0 / 31247.4 | 157.6 / 208.2 | 3246565.8 / 3401483.8 | 3274900.8 / 3432731.2 | 1.448x |
| yyjson native | 2308621.0 / 2357346.0 | 11894.6 / 12363.4 | 103.2 / 147.6 | 2308724.2 / 2357493.6 | 2320618.8 / 2369857.0 | 1.000x |
| yyjson native -flto | 2159627.0 / 2264860.8 | 11818.4 / 12583.8 | 150.6 / 214.2 | 2159777.6 / 2265075.0 | 2171596.0 / 2277658.8 | 0.961x |
| yyjson INSITU | 2184344.4 / 2214785.0 | 11844.4 / 12136.6 | 91.4 / 101.2 | 2308047.0 / 2341227.6 | 2319891.4 / 2353364.2 | 0.993x |
| yyjson pool | 2228501.2 / 2359338.8 | 11573.8 / 12115.2 | 70.6 / 83.6 | 2228571.8 / 2359422.4 | 2240145.6 / 2371537.6 | 1.001x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `2251027` B / FNV `10206303068541759608`; yyjson `2090234` B / FNV `16242393110670391685`; byte-and-hash equal across backends: `False`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 19239086.0 / 19809561.0 | 0.0 / 0.0 | 19239086.0 / 19809561.0 | 2251027 | 10206303068541759608 |
| anjson C API native | 18752269.0 / 19251544.8 | 0.0 / 0.0 | 18752269.0 / 19251544.8 | 2251027 | 10206303068541759608 |
| yyjson native | 2428090.8 / 2497025.8 | 88.6 / 117.8 | 2428179.4 / 2497143.6 | 2090234 | 16242393110670391685 |
| yyjson native -flto | 2409697.0 / 2417263.6 | 88.8 / 132.0 | 2409785.8 / 2417395.6 | 2090234 | 16242393110670391685 |
| yyjson INSITU | 2427298.4 / 2457449.2 | 101.4 / 120.2 | 2427399.8 / 2457569.4 | 2090234 | 16242393110670391685 |
| yyjson pool | 2400925.8 / 2434749.6 | 94.6 / 111.8 | 2401020.4 / 2434861.4 | 2090234 | 16242393110670391685 |

### Results: 34k (34297 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587813242959742143` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 17862.0 / 17952.7 | 61.5 / 62.7 | 0.0 / 0.0 | 17923.5 / 18015.4 | 1.920 / 1.910 | 1.914 / 1.904 | 0.763x / 0.764x |
| anjson C API native | 16675.9 / 16784.2 | 61.1 / 63.8 | 0.0 / 0.0 | 16737.0 / 16848.1 | 2.057 / 2.043 | 2.049 / 2.036 | 0.714x / 0.715x |
| AnLang direct native | 15757.4 / 15825.2 | 38.9 / 40.1 | 0.0 / 0.0 | 15796.4 / 15865.3 | 2.177 / 2.167 | 2.171 / 2.162 | 0.673x / 0.673x |
| yyjson native | 22860.7 / 23521.2 | 45.3 / 46.3 | 0.0 / 0.0 | 22906.0 / 23567.5 | 1.500 / 1.458 | 1.497 / 1.455 | 1.000x / 1.000x |
| yyjson native -flto | 19138.3 / 19390.1 | 44.0 / 45.0 | 0.0 / 0.0 | 19182.3 / 19435.1 | 1.792 / 1.769 | 1.788 / 1.765 | 0.824x / 0.825x |
| yyjson INSITU | 21575.9 / 22225.2 | 30.6 / 31.2 | 1045.6 / 1048.9 | 22652.1 / 23305.4 | 1.516 / 1.474 | 1.514 / 1.472 | 0.945x / 0.989x |
| yyjson pool | 22615.4 / 23398.1 | 25.5 / 26.4 | 0.0 / 0.0 | 22641.0 / 23424.5 | 1.517 / 1.466 | 1.515 / 1.464 | 0.995x / 0.994x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `9885509496863027320` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 17859.4 / 18572.8 | 2056.9 / 2238.5 | 97.8 / 101.8 | 17957.2 / 18674.5 | 20014.1 / 20913.0 | 0.829x |
| anjson C API native | 16661.0 / 17294.4 | 1955.7 / 2032.0 | 97.4 / 102.0 | 16758.4 / 17396.4 | 18714.1 / 19428.4 | 0.770x |
| yyjson native | 23222.9 / 23940.7 | 1201.4 / 1230.6 | 44.1 / 47.2 | 23267.0 / 23987.9 | 24468.4 / 25218.4 | 1.000x |
| yyjson native -flto | 19132.7 / 19956.9 | 1172.9 / 1212.4 | 44.2 / 45.1 | 19176.8 / 20002.0 | 20349.7 / 21214.4 | 0.841x |
| yyjson INSITU | 21870.0 / 22947.8 | 1166.4 / 1214.0 | 30.7 / 32.2 | 22724.0 / 23821.7 | 23890.3 / 25035.7 | 0.993x |
| yyjson pool | 22478.2 / 24083.3 | 1166.2 / 1206.7 | 25.9 / 27.2 | 22504.1 / 24110.5 | 23670.3 / 25317.3 | 1.004x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `34297` B / FNV `321509901489309282`; yyjson `34297` B / FNV `321509901489309282`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 84815.1 / 85833.7 | 0.0 / 0.0 | 84815.1 / 85833.7 | 34297 | 321509901489309282 |
| anjson C API native | 66290.9 / 82925.8 | 0.0 / 0.0 | 66290.9 / 82925.8 | 34297 | 321509901489309282 |
| yyjson native | 22449.5 / 26293.0 | 24.7 / 29.6 | 22474.2 / 26322.6 | 34297 | 321509901489309282 |
| yyjson native -flto | 17907.4 / 21439.6 | 25.2 / 29.4 | 17932.6 / 21469.0 | 34297 | 321509901489309282 |
| yyjson INSITU | 21870.9 / 26455.7 | 25.2 / 29.3 | 21896.1 / 26485.0 | 34297 | 321509901489309282 |
| yyjson pool | 23275.0 / 26093.0 | 25.1 / 29.7 | 23300.1 / 26122.6 | 34297 | 321509901489309282 |

### Results: 5m (5000000 bytes)

#### Parse + free (`parse` workload)

Root checksum per iteration: `587808844913229299` (identical across all 7 configurations).

| Configuration | parse min / med ns | free min / med ns | copy min / med ns | parse+free min / med ns | parse GB/s min / med | total GB/s min / med | vs yyjson-native (parse / total, med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 850265.0 / 954915.4 | 206.2 / 279.0 | 0.0 / 0.0 | 850471.2 / 955194.4 | 5.881 / 5.236 | 5.879 / 5.235 | 0.506x / 0.506x |
| anjson C API native | 866747.6 / 907092.2 | 147.4 / 211.4 | 0.0 / 0.0 | 866895.0 / 907303.6 | 5.769 / 5.512 | 5.768 / 5.511 | 0.481x / 0.481x |
| AnLang direct native | 544545.4 / 571410.6 | 127.0 / 162.4 | 0.0 / 0.0 | 544672.4 / 571573.0 | 9.182 / 8.750 | 9.180 / 8.748 | 0.303x / 0.303x |
| yyjson native | 1866510.6 / 1887049.4 | 251.4 / 356.6 | 0.0 / 0.0 | 1866762.0 / 1887406.0 | 2.679 / 2.650 | 2.678 / 2.649 | 1.000x / 1.000x |
| yyjson native -flto | 1836022.8 / 1850142.0 | 198.6 / 285.2 | 0.0 / 0.0 | 1836221.4 / 1850427.2 | 2.723 / 2.702 | 2.723 / 2.702 | 0.980x / 0.980x |
| yyjson INSITU | 1639178.8 / 1681957.0 | 185.2 / 325.4 | 226862.4 / 239013.4 | 1866226.4 / 1921295.8 | 2.679 / 2.603 | 2.679 / 2.602 | 0.891x / 1.018x |
| yyjson pool | 1864688.4 / 1941010.2 | 59.6 / 158.0 | 0.0 / 0.0 | 1864748.0 / 1941168.2 | 2.681 / 2.576 | 2.681 / 2.576 | 1.029x / 1.028x |

#### Random access (`access` workload: parse + 12 queries + free)

Query checksum per iteration: `12100583286773281181` (identical across all 6 C configurations; root checksum also identical).

| Configuration | parse min / med ns | query min / med ns | free min / med ns | parse+free min / med ns | parse+query+free min / med ns | vs yyjson-native total (med) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 904493.2 / 949654.6 | 8264.6 / 9311.2 | 213.4 / 348.4 | 904706.6 / 950003.0 | 912971.2 / 959314.2 | 0.489x |
| anjson C API native | 873385.8 / 926876.2 | 7567.0 / 9483.2 | 155.8 / 260.8 | 873541.6 / 927137.0 | 881108.6 / 936620.2 | 0.477x |
| yyjson native | 1909766.2 / 1958570.8 | 3163.2 / 3658.6 | 139.2 / 318.6 | 1909905.4 / 1958889.4 | 1913068.6 / 1962548.0 | 1.000x |
| yyjson native -flto | 1890643.2 / 1909100.8 | 3142.0 / 4160.0 | 143.8 / 265.6 | 1890787.0 / 1909366.4 | 1893929.0 / 1913526.4 | 0.975x |
| yyjson INSITU | 1677948.4 / 1745440.4 | 2923.2 / 4326.2 | 173.4 / 259.6 | 1921360.6 / 1993798.0 | 1924283.8 / 1998124.2 | 1.018x |
| yyjson pool | 1879044.6 / 1962139.2 | 2997.4 / 4099.4 | 64.6 / 168.0 | 1879109.2 / 1962307.2 | 1882106.6 / 1966406.6 | 1.002x |

AnLang direct is only measured in the parse/free column; access/stringify use the C API/yyjson configurations.

#### Stringify / minify (`stringify` workload)

Output bytes/hash: anjson `5000000` B / FNV `7922770338457422726`; yyjson `5000000` B / FNV `7922770338457422726`; byte-and-hash equal across backends: `True`.

| Configuration | write min / med ns | free min / med ns | total min / med ns | output bytes | output FNV-1a 64 |
| --- | ---: | ---: | ---: | ---: | ---: |
| anjson C API baseline | 5902436.4 / 6147553.6 | 0.0 / 0.0 | 5902436.4 / 6147553.6 | 5000000 | 7922770338457422726 |
| anjson C API native | 5890769.6 / 6112319.6 | 0.0 / 0.0 | 5890769.6 / 6112319.6 | 5000000 | 7922770338457422726 |
| yyjson native | 445255.8 / 483588.6 | 106.4 / 117.4 | 445362.2 / 483706.0 | 5000000 | 7922770338457422726 |
| yyjson native -flto | 407350.4 / 460288.2 | 99.8 / 121.2 | 407450.2 / 460409.4 | 5000000 | 7922770338457422726 |
| yyjson INSITU | 454437.4 / 485280.8 | 91.0 / 133.0 | 454528.4 / 485413.8 | 5000000 | 7922770338457422726 |
| yyjson pool | 455037.8 / 481960.0 | 92.2 / 126.8 | 455130.0 / 482086.8 | 5000000 | 7922770338457422726 |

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
| twitter | anjson-capi-baseline | 3604 | 1728 | 2608 | 3852 | 2828 | 2208 |
| twitter | anjson-capi-native | 3604 | 1752 | 2628 | 3872 | 2848 | 2228 |
| twitter | anlang-direct | 2428 | 1384 | 2016 | 2688 | 2284 | - |
| twitter | yyjson-default | 3648 | 1888 | 2636 | 3708 | 2660 | 2040 |
| twitter | yyjson-insitu | 3588 | 1908 | 2656 | 3756 | 3328 | 2088 |
| twitter | yyjson-pool | 3684 | 1896 | 2644 | 3744 | 3744 | 2076 |
| citm | anjson-capi-baseline | 5832 | 1732 | 3680 | 5964 | 3684 | 1996 |
| citm | anjson-capi-native | 5820 | 1724 | 3668 | 5952 | 3672 | 1984 |
| citm | anlang-direct | 3708 | 1384 | 3084 | 3820 | 3236 | - |
| citm | yyjson-default | 6424 | 1892 | 3708 | 6448 | 3764 | 2076 |
| citm | yyjson-insitu | 6420 | 1888 | 3704 | 6448 | 5452 | 2076 |
| citm | yyjson-pool | 6248 | 1900 | 3716 | 6436 | 6436 | 2060 |
| canada | anjson-capi-baseline | 8860 | 1740 | 4196 | 9016 | 4200 | 2000 |
| canada | anjson-capi-native | 8932 | 1752 | 4208 | 9028 | 4212 | 2012 |
| canada | anlang-direct | 6172 | 1380 | 3592 | 6352 | 3744 | - |
| canada | yyjson-default | 9016 | 1892 | 4220 | 9096 | 4280 | 2080 |
| canada | yyjson-insitu | 9012 | 1880 | 4208 | 9104 | 6488 | 2088 |
| canada | yyjson-pool | 9028 | 1896 | 4224 | 9112 | 9112 | 2096 |
| 34k | anjson-capi-baseline | 2136 | 1728 | 2016 | 2108 | 2056 | 2056 |
| 34k | anjson-capi-native | 2124 | 1736 | 2024 | 2116 | 2064 | 2064 |
| 34k | anlang-direct | 1548 | 1380 | 1432 | 1624 | 1580 | - |
| 34k | yyjson-default | 2300 | 1912 | 2072 | 2224 | 2224 | 2192 |
| 34k | yyjson-insitu | 2228 | 1892 | 2052 | 2204 | 2204 | 2172 |
| 34k | yyjson-pool | 2268 | 1884 | 2044 | 2256 | 2256 | 2220 |
| 5m | anjson-capi-baseline | 12592 | 1728 | 6868 | 12764 | 6996 | 2112 |
| 5m | anjson-capi-native | 12576 | 1728 | 6868 | 12764 | 6996 | 2112 |
| 5m | anlang-direct | 7308 | 1380 | 6276 | 7364 | 6480 | - |
| 5m | yyjson-default | 12188 | 1892 | 6904 | 12320 | 6988 | 2104 |
| 5m | yyjson-insitu | 11856 | 1892 | 6904 | 12288 | 11840 | 2072 |
| 5m | yyjson-pool | 12160 | 1896 | 6908 | 12276 | 12276 | 2056 |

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

