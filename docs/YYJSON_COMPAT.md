# yyjson-compatible C API subset

anjson also ships a **source-level compatible read/query subset** of the
[yyjson 0.13.0](https://github.com/ibireme/yyjson) C API so C programs that only
use common parsing and query functions can switch with a header/library change:

- header: [`compat/yyjson/yyjson.h`](../compat/yyjson/yyjson.h)
- implementation: [`compat/yyjson/src/compat.anl`](../compat/yyjson/src/compat.anl)
  (`(module anjson.yyjson_compat)`, built with `anlangc build --shared`)
- shared library: `build/libanjson_yyjson.so`

The library is self-contained, imports `src/anjson.anl`, and exports 33 plain C
symbols named exactly `yyjson_read`, `yyjson_obj_get`, and so on. Both the header
and implementation are independent AnLang code; no yyjson source is vendored or
distributed. Attribution and known differences are described below and in
[`compat/yyjson/README.md`](../compat/yyjson/README.md).

## Build, test and benchmark

```sh
make yyjson-compat             # build/libanjson_yyjson.so
make yyjson-compat-test        # C11 smoke test + exported-symbol check
make bench-yyjson-compat       # same C program vs reference yyjson
```

Compile an application against the compatible header and library:

```sh
cc -std=c11 -O2 -Icompat/yyjson app.c \
   -Lbuild -lanjson_yyjson -Wl,-rpath,'$ORIGIN' -lm -o app
```

The header is a **source-level subset**, not an ABI-compatible replacement for
upstream yyjson: `yyjson_doc` and `yyjson_val` are opaque, only the declarations
listed below exist, and objects/binaries compiled against upstream yyjson's
struct layout cannot be relinked against this library.

## Supported subset

### Constants and types

- `yyjson_type`: `YYJSON_TYPE_NONE/RAW/NULL/BOOL/NUM/STR/ARR/OBJ` (0, 1, 2, 3,
  4, 5, 6, 7).
- `yyjson_subtype`: `YYJSON_SUBTYPE_NONE/FALSE/TRUE/UINT/SINT/REAL/NOESC`
  (0, 0, 8, 0, 8, 16, 8), matching the upstream tag bit layout.
- Tag masks (`YYJSON_TYPE_MASK`, `YYJSON_SUBTYPE_MASK`, `YYJSON_TAG_MASK`, ...)
  and version macros (`YYJSON_VERSION_*` = 0.13.0) are provided.
- `yyjson_read_flag` with only `YYJSON_READ_NOFLAG = 0`. Any non-zero flag is
  rejected by `yyjson_read()` (returns `NULL`).

Upstream does not define `YYJSON_TYPE_INT`, `YYJSON_TYPE_REAL` or
`YYJSON_TYPE_UNKNOWN`; numbers use `YYJSON_TYPE_NUM` with subtypes, and type
descriptions are not part of this subset.

### Functions

- Reader/document:
  - `yyjson_doc *yyjson_read(const char *dat, size_t len, yyjson_read_flag flg)`
  - `void yyjson_doc_free(yyjson_doc *doc)`
  - `yyjson_val *yyjson_doc_get_root(const yyjson_doc *doc)`
- Object/array lookup:
  - `yyjson_obj_get`, `yyjson_obj_getn`, `yyjson_obj_size`
  - `yyjson_arr_get`, `yyjson_arr_get_first`, `yyjson_arr_get_last`,
    `yyjson_arr_size`
- Predicates: `yyjson_is_null`, `is_true`, `is_false`, `is_bool`, `is_int`,
  `is_sint`, `is_uint`, `is_real`, `is_num`, `is_str`, `is_arr`, `is_obj`
- Content: `yyjson_get_type`, `yyjson_get_subtype`, `yyjson_get_len`,
  `yyjson_get_int`, `yyjson_get_sint`, `yyjson_get_uint`, `yyjson_get_real`,
  `yyjson_get_bool`, `yyjson_get_str`, `yyjson_equals_str`,
  `yyjson_equals_strn`

Signatures and semantics follow yyjson 0.13.0: `yyjson_type` and
`yyjson_subtype` are `uint8_t` typedefs, `yyjson_get_int()` returns `int` and
truncates as upstream does, `yyjson_get_uint()/get_sint()` return the integer
bit pattern for signed/unsigned integers, `yyjson_get_real()` returns `0.0` for
integers (use the type predicates; only real values return a double), `-0` is a
signed integer zero, integers outside the 64-bit range are parsed as `double`,
and unescaped strings have subtype `YYJSON_SUBTYPE_NOESC` while escape-decoded
strings have `YYJSON_SUBTYPE_NONE`.

`yyjson_read` copies the input bytes; the caller can free or reuse the input
buffer immediately. `NULL` data, `len == 0`, invalid JSON, trailing non-space
content, and non-zero flags return `NULL`. `yyjson_doc_free(NULL)` is a no-op.

`yyjson_obj_get`/`yyjson_obj_getn` perform exact decoded-key byte matching
(keys containing `/`, quotes, digits, escapes, empty keys, UTF-8 and embedded
NUL bytes via `getn` work). Duplicate keys return the first match, as upstream.
`yyjson_get_str` returns a NUL-terminated decoded string valid until
`yyjson_doc_free`; `yyjson_get_len` reports the byte length, which may exclude
trailing bytes after an embedded NUL.

### Not supported in this v0 subset

- All read flags other than `YYJSON_READ_NOFLAG` (`INSITU`, comments, trailing
  commas, JSON5, `NUMBER_AS_RAW`, `BIGNUM_AS_RAW`, etc.), and
  `yyjson_read_opts`/`yyjson_read_file`/`yyjson_read_fp`/error reporting.
- Iterators (`yyjson_arr_iter*`, `yyjson_obj_iter*`, foreach macros),
  `yyjson_equals`, `yyjson_get_tag/get_type_desc/get_num/get_raw`,
  `yyjson_is_raw`, `yyjson_is_ctn`, `yyjson_doc_get_read_size`,
  `yyjson_doc_get_val_count`, `yyjson_version()`.
- Mutable documents/values, the writer/formatter, JSON Pointer/Patch, allocator
  hooks, and all other yyjson APIs.
- Direct access to `yyjson_val`/`yyjson_doc` fields (`val->tag`, `val->uni`,
  `doc->root`, struct sizes/layouts). These types are opaque in this header.

## Known differences from yyjson 0.13.0

- **Source subset, not full ABI**: only the 33 functions above are declared or
  exported. Code using inline field access or unsupported names will not
  compile, and binaries built against upstream yyjson headers must not be linked
  against `libanjson_yyjson.so`.
- **Non-zero flags are rejected**: upstream ignores `YYJSON_READ_INSITU` in
  `yyjson_read` and accepts many other flags; this subset returns `NULL` for any
  `flg != 0` instead of silently ignoring options.
- **`yyjson_get_str` ownership**: our implementation lazily copies the decoded
  string into a document-owned, NUL-terminated buffer on the first call for that
  value (upstream points into document-owned storage allocated while parsing).
  The pointer is cached, equal across repeated calls for the same value, and
  valid until `yyjson_doc_free`, but the first call on a large string costs a
  copy and uses extra memory.
- **Value pointers are proxies**: `yyjson_val*` points to a document-owned proxy
  node created on demand; pointers remain stable for the life of the document,
  but their addresses and memory layout differ from upstream.
- **Numeric parsing**: the same strict RFC 8259 grammar is enforced, and
  integer/real typing follows upstream for the tested edge cases (including
  `-0`, 64-bit bounds and overflow to real). Floating-point conversion uses the
  AnLang runtime's `str.parse_f64_or`; extreme decimal rounding could differ
  from yyjson's custom `strtod`-based parser. No extended number formats,
  `Inf`/`NaN` or raw-number flags exist in this subset.
- **Threading**: like the rest of the anjson C ABI, a document is a
  single-threaded object and the AnLang runtime's allocator is not internally
  locked; synchronize calls across threads externally.

## Benchmark: same C program, reference yyjson vs compat library

[`tests/bench/cabi/yyjson_compat_query.c`](../tests/bench/cabi/yyjson_compat_query.c)
includes only `"yyjson.h"` and uses only the supported subset. The harness
[`tests/bench/bench_yyjson_compat.py`](../tests/bench/bench_yyjson_compat.py)
(`make bench-yyjson-compat`) compiles that one source twice:

1. reference: `-I $JSON_LIBS_DIR/yyjson/src` plus `yyjson.c`, flags
   `-std=c11 -O3 -march=native`;
2. compat: `-I compat/yyjson` linked against `build/libanjson_yyjson.so`
   (built by `anlangc build --shared`, default baseline profile), same C flags.

Protocol: fixtures generated by `tests/bench/bench_dom_parity.py` (34,297-byte
dense document and 5,000,000-byte mixed document); CPU pinned with
`taskset -c 0`; 3 alternating passes × 5 rounds after warmup; reported as
min / median ns per operation. Both binaries must print identical query
checksums on every pass.

Host: Linux x86_64, Intel Core Ultra 5 125H, clang 18.1.3, host load average
`[4.97, 4.59, 4.55]` at start and `[5.13, 4.64, 4.57]` at end (background load
is present). Results from one complete run (raw data:
`build/bench_yyjson_compat.json`):

| Workload | Program | min ns/op | median ns/op | compat / yyjson (min / median) | checksum |
| --- | --- | ---: | ---: | ---: | --- |
| W1 34KB parse + query (1000 iters) | yyjson 0.13.0 reference | 34917.54 | 35987.00 | — | `13169767657833343000` |
| W1 34KB parse + query | anjson yyjson-compat | 30118.52 | 30287.98 | **0.863x / 0.842x** | `13169767657833343000` |
| W2 5MB parse + traverse/query (10 iters) | yyjson 0.13.0 reference | 2861553.10 | 2936532.90 | — | `10276131861242930566` |
| W2 5MB parse + traverse/query | anjson yyjson-compat | 1567973.60 | 1594206.40 | **0.548x / 0.543x** | `10276131861242930566` |

Checksums and ok counts were identical across all passes and both binaries
(W1: `1000 / 13169767657833343000`; W2: `10 / 10276131861242930566`).

Interpretation, without overstating the result:

- On this run the compat library was faster than reference yyjson in both
  workloads (about 14–16% lower median time on 34KB parse+query, and about 46%
  lower on 5MB parse+traverse/query). The 5MB workload is dominated by parsing;
  the 34KB workload includes many object/array getters. The comparison uses the
  same C query source and identical checksums verified the exercised values,
  subtypes and lengths.
- This is **not** a pure parser benchmark: anjson's DOM parser and query
  implementation differ substantially from yyjson's, the compat library is
  compiled with the toolchain's default baseline profile while the C harness
  uses `-march=native`, and host background load affects absolute times. The
  numbers are from one recorded run and will drift with host load.
- The 5MB query deliberately inspects `blob` (5MB) only via its type, subtype
  and length because `yyjson_get_str` in this subset lazily copies a string on
  first call; callers that read very large strings through `yyjson_get_str`
  pay that copy once per value per document. `escaped` (~120KB) exercises
  `yyjson_get_str` in the 5MB workload.
