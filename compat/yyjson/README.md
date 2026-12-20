# compat/yyjson — yyjson-compatible C API subset

This directory provides `yyjson.h` and `libanjson_yyjson.so`, a small
**source-level compatible subset** of the yyjson 0.13.0 read/query C API built
on top of the anjson DOM. It is intended for C programs that only parse JSON
and query values with common functions, so they can compile against this header
and link the anjson library instead of embedding yyjson.

```sh
make yyjson-compat             # builds build/libanjson_yyjson.so
make yyjson-compat-test        # C11 smoke test (tests/yyjson_compat_c_smoke.c)
make bench-yyjson-compat       # same C program vs reference yyjson 0.13.0
```

Example:

```c
#include "yyjson.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *json = "{\"items\":[{\"id\":7,\"name\":\"x\"}]}";
    yyjson_doc *doc = yyjson_read(json, strlen(json), YYJSON_READ_NOFLAG);
    if (!doc) return 1;
    yyjson_val *root = yyjson_doc_get_root(doc);
    yyjson_val *items = yyjson_obj_get(root, "items");
    yyjson_val *first = yyjson_arr_get_first(items);
    printf("%llu %s\n",
           (unsigned long long)yyjson_get_uint(yyjson_obj_get(first, "id")),
           yyjson_get_str(yyjson_obj_get(first, "name")));
    yyjson_doc_free(doc);
    return 0;
}
```

Compile and link:

```sh
cc -std=c11 -O2 -Icompat/yyjson app.c \
   -Lbuild -lanjson_yyjson -Wl,-rpath,'$ORIGIN' -lm -o app
```

## Supported subset

- Types/constants: `yyjson_type` (`NONE/RAW/NULL/BOOL/NUM/STR/ARR/OBJ`),
  `yyjson_subtype` (`NONE/FALSE/TRUE/UINT/SINT/REAL/NOESC`), tag masks and
  version macros, `yyjson_read_flag` with `YYJSON_READ_NOFLAG = 0`.
- Document: `yyjson_read`, `yyjson_doc_free`, `yyjson_doc_get_root`.
- Query: `yyjson_obj_size`, `yyjson_obj_get`, `yyjson_obj_getn`,
  `yyjson_arr_size`, `yyjson_arr_get`, `yyjson_arr_get_first`,
  `yyjson_arr_get_last`.
- Predicates: `yyjson_is_null/true/false/bool/uint/sint/int/real/num/str/arr/obj`.
- Content: `yyjson_get_type`, `yyjson_get_subtype`, `yyjson_get_len`,
  `yyjson_get_int`, `yyjson_get_sint`, `yyjson_get_uint`, `yyjson_get_real`,
  `yyjson_get_bool`, `yyjson_get_str`, `yyjson_equals_str`,
  `yyjson_equals_strn`.

`yyjson_doc` and `yyjson_val` are opaque. Values and strings returned by the
API stay valid until `yyjson_doc_free(doc)`; the input buffer passed to
`yyjson_read` is copied and may be freed immediately. `yyjson_obj_get`/`getn`
match decoded keys byte-for-byte (including keys with `/`, digits, quotes,
escapes, empty keys and embedded NUL bytes via `getn`). `yyjson_get_str`
returns a NUL-terminated decoded string whose byte length is `yyjson_get_len`.

## Differences and unsupported APIs (v0)

- Only the subset above is declared/exported (33 C symbols); this is not a full
  ABI replacement and does not support direct `yyjson_val`/`yyjson_doc` field
  access such as `val->tag` or `val->uni`.
- Any `flg` other than `YYJSON_READ_NOFLAG` (0) makes `yyjson_read` return
  `NULL`; `YYJSON_READ_INSITU`, comments, trailing commas, JSON5, raw-number
  flags, `yyjson_read_opts`, `yyjson_read_file` and error reporting are not
  supported.
- Iterators/foreach macros, mutable documents, writer/formatter, JSON
  Pointer/Patch, allocator hooks, `yyjson_equals`, `yyjson_get_num`,
  `yyjson_get_tag`, `yyjson_get_type_desc`, `yyjson_get_raw`, `yyjson_is_raw`,
  `yyjson_is_ctn`, `yyjson_doc_get_read_size`, `yyjson_doc_get_val_count` and
  `yyjson_version()` are not provided.
- `yyjson_get_str` copies the decoded string lazily into a document-owned
  NUL-terminated cache on first use per value (upstream points into storage
  allocated at parse time); large strings incur a one-time copy and extra memory
  per document. Numeric floating-point conversion uses AnLang's
  `str.parse_f64_or` and could round differently from yyjson on extreme decimal
  edge cases; integer typing and `-0` follow yyjson.
- `yyjson_get_int` returns `int` and truncates like upstream 0.13.0 (the header
  follows upstream typedefs rather than widening the return type).
- A document is single-threaded and the AnLang runtime allocator is not
  internally locked; synchronize concurrent calls externally.

Full details and the same-source benchmark table are in
[`docs/YYJSON_COMPAT.md`](../../docs/YYJSON_COMPAT.md).

## Attribution

The compatible interface (function names, constants, prototypes and semantics)
follows **yyjson 0.13.0**, Copyright (c) 2020 YaoYuan, MIT License
(<https://github.com/ibireme/yyjson>). This directory contains an independent
AnLang implementation and a hand-written subset header; no yyjson source code is
vendored or distributed. See [`THIRD_PARTY_NOTICES.md`](../../THIRD_PARTY_NOTICES.md).
