# anjson API

`src/anjson.anl` declares `(module anjson)`. Import it with a relative path or
through `ANLANG_INCLUDE_PATH`:

```anl
(import "../src/anjson.anl"
  (only parse_result free_handle path_u64 path_string valid validate quote))
```

The module exports the `doc_result` enum and all declarations listed below.
Every function has `(effects alloc)` in its signature. The writer/validator and
DOM read paths are pure AnLang over Core `str.*`, `simd.*`, `bytes.*` and
`vec.*` primitives; there are no C dependencies or file imports.

## Types

```anl
(type enum doc_result
  (variant ok (field handle i64))
  (variant err (field offset i64)))
```

`ok(handle)` carries an opaque DOM handle that must be released with
`free_handle`. `err(offset)` carries a 1-based byte error offset as computed by
`validate`.

## Writer and validator

- `escape(s string) -> string` — escape JSON string **contents** without quotes.
  Escapes `"`, `\`, `\b`, `\f`, `\n`, `\r`, `\t` and other bytes below
  `0x20` as `\u00XX`; all other bytes pass through unchanged.
- `quote(s string) -> string` — serialize a string as a quoted JSON literal.
- `unescape_or(s string, fallback string) -> string` — decode JSON string
  contents (without quotes) into raw bytes. Supports `\"`, `\\`, `\/`, `\b`,
  `\f`, `\n`, `\r`, `\t` and `\uXXXX`, including valid UTF-16 surrogate pairs
  merged into 4-byte UTF-8. Lone surrogates, invalid escapes, raw control bytes
  (`< 0x20`) and truncated input return `fallback`; other bytes pass through.
- `u64_literal(x u64) -> string`, `i64_literal(x i64) -> string`,
  `bool_literal(b bool) -> string`, `null_literal() -> string` — literal
  serializers.
- `validate(s string) -> i64` — iterative single-pass strict validator with no
  nesting-depth limit. Returns `0` for valid JSON, otherwise the 1-based byte
  offset of the error. Rejects invalid UTF-8, malformed `\uXXXX`/surrogates,
  unescaped control bytes, and invalid or out-of-range numbers (`1e999`, `01`,
  `1.`, `NaN`, etc.).
- `valid(s string) -> bool` — `validate(s) == 0`.
- `minify_or(text string, fallback string) -> string` and
  `pretty_or(text string, indent u32, fallback string) -> string` — validate and
  rewrite JSON by removing or inserting whitespace. `indent` is 0..=8; invalid
  input or an out-of-range indent returns `fallback`. Strings are preserved
  byte-for-byte, including escapes and UTF-8.

## DOM reader

- `parse_result(s string) -> doc_result` — parse into an opaque handle. On
  failure returns `err(offset)` where `offset` is `validate`'s error offset.
- `free_handle(h i64) -> unit` — release a handle. Repeated parse/free reuses
  handle storage.
- `value_type(h i64) -> u32` — root type code (`0` invalid handle, `1` null,
  `2` bool, `3` int, `4` real, `5` string, `6` array, `7` object).
- `path_type(h i64, path string) -> u32` — type code at `path`.
- `path_len(h i64, path string) -> i64` — array/object length; `-1` if the path
  is missing or not a container.
- `path_u64(h i64, path string, fallback u64) -> u64`,
  `path_i64(h i64, path string, fallback i64) -> i64`,
  `path_f64(h i64, path string, fallback f64) -> f64`,
  `path_bool(h i64, path string, fallback bool) -> bool`,
  `path_string(h i64, path string, fallback string) -> string` — typed lookup
  with fallback on missing/mismatched nodes.
- Node-level API (used by the yyjson-compatible C subset): `node_count_of(h)`,
  `node_root_of(h)`, `node_kind(h, idx)` (0 invalid, 1 null, 2 bool, 3 int,
  4 real, 5 string, 6 array, 7 object), `node_is_signed(h, idx)` (true for
  negative integers including `-0`), `node_str_escaped(h, idx)`,
  `node_len(h, idx)`, `node_bool`, `node_u64`, `node_i64`, `node_f64`,
  `node_string`, `node_child_key(h, obj_idx, key)` (exact decoded-key bytes,
  returns value node index or `-1`), and `node_child_index(h, arr_idx, idx)`
  (returns child node index or `-1`).
- Paths are `/`-separated: consecutive `/` are skipped, the empty path is the
  root, array segments must be all decimal digits (`0` is accepted, leading zeros
  are rejected), and object lookup uses the first matching key.
- The parser is single-pass and iterative (arbitrary nesting depth), zero-copy
  for unescaped strings and numbers via pinned input, and uses an arena of
  4×u32 nodes plus a per-handle 8-slot path cache. Escaped strings decode into a
  scratch vector only when needed.

## JSON Pointer (RFC 6901)

- `pointer_escape(token string) -> string` — `~` → `~0`, `/` → `~1`.
- `pointer_unescape_or(token string, fallback string) -> string` — left-to-right
  `~1` → `/`, `~0` → `~` (`~01` yields `~1`); NUL, dangling `~`, or `~` followed
  by anything other than `0`/`1` returns `fallback`.
- `pointer_join_or(pointer string, token string, fallback string) -> string` —
  append the escaped token to a valid pointer. Returns `fallback` for a
  non-empty pointer not starting with `/`, an invalid `~` escape, or NUL in
  either argument.

## Full export list

All declarations currently exported by `(module anjson)` (a superset of the
original `std.json` interface). The first group is the intended public surface,
including the node-level API added for the yyjson-compatible subset; the
remaining names are lower-level helpers that remain importable for
compatibility.

```text

(fn escape (s string) (ret string) (effects alloc))  ; escape JSON string contents without quotes
(fn quote (s string) (ret string) (effects alloc))  ; serialize string as a JSON string literal
(fn unescape_or (s string) (fallback string) (ret string) (effects alloc))  ; decode JSON string contents (without quotes) to raw bytes; invalid escape or control byte returns fallback
(fn u64_literal (x u64) (ret string) (effects alloc))
(fn i64_literal (x i64) (ret string) (effects alloc))
(fn bool_literal (b bool) (ret string) (effects alloc))
(fn null_literal (ret string) (effects alloc))
(fn validate (s string) (ret i64) (effects alloc))  ; validate JSON text; returns 0 if valid, else 1-based error byte offset
(fn valid (s string) (ret bool) (effects alloc))  ; strict JSON validation
(fn minify_or (text string) (fallback string) (ret string) (effects alloc))  ; remove whitespace outside JSON strings after validation; invalid input returns fallback
(fn pretty_or (text string) (indent u32) (fallback string) (ret string) (effects alloc))  ; reformat validated JSON with per-level indent spaces (0..8); invalid input or indent returns fallback
(fn pointer_escape (token string) (ret string) (effects alloc))  ; escape one JSON Pointer reference token per RFC 6901 (~ -> ~0, / -> ~1); other bytes pass through
(fn pointer_unescape_or (token string) (fallback string) (ret string) (effects alloc))  ; unescape one RFC 6901 JSON Pointer reference token in one left-to-right pass; NUL, dangling ~, or ~ followed by non 0/1 returns fallback
(fn pointer_join_or (pointer string) (token string) (fallback string) (ret string) (effects alloc))  ; append an escaped reference token to a valid RFC 6901 JSON Pointer; invalid pointer or NUL in either argument returns fallback
(fn parse_result (s string) (ret doc_result) (effects alloc))
(fn free_handle (h i64) (ret unit) (effects alloc))
(fn value_type (h i64) (ret u32) (effects alloc))
(fn path_type (h i64) (path string) (ret u32) (effects alloc))
(fn path_len (h i64) (path string) (ret i64) (effects alloc))
(fn path_u64 (h i64) (path string) (fallback u64) (ret u64) (effects alloc))
(fn path_i64 (h i64) (path string) (fallback i64) (ret i64) (effects alloc))
(fn path_f64 (h i64) (path string) (fallback f64) (ret f64) (effects alloc))
(fn path_bool (h i64) (path string) (fallback bool) (ret bool) (effects alloc))
(fn path_string (h i64) (path string) (fallback string) (ret string) (effects alloc))
(fn node_count_of (h i64) (ret i64) (effects alloc))
(fn node_root_of (h i64) (ret i64) (effects alloc))
(fn node_kind (h i64) (idx i64) (ret u32) (effects alloc))
(fn node_is_signed (h i64) (idx i64) (ret bool) (effects alloc))
(fn node_str_escaped (h i64) (idx i64) (ret bool) (effects alloc))
(fn node_len (h i64) (idx i64) (ret i64) (effects alloc))
(fn node_bool (h i64) (idx i64) (ret bool) (effects alloc))
(fn node_u64 (h i64) (idx i64) (ret u64) (effects alloc))
(fn node_i64 (h i64) (idx i64) (ret i64) (effects alloc))
(fn node_f64 (h i64) (idx i64) (ret f64) (effects alloc))
(fn node_string (h i64) (idx i64) (ret string) (effects alloc))
(fn node_child_key (h i64) (obj_idx i64) (key string) (ret i64) (effects alloc))
(fn node_child_index (h i64) (arr_idx i64) (idx u64) (ret i64) (effects alloc))
```


### Remaining exported helpers

```text

(fn hex_digit (n u32) (ret u32) (effects alloc))
(fn append_range_inline (h i64) (s string) (a u64) (b u64) (ret bool) (effects alloc))
(fn emit_escape_byte_native (h i64) (b u8) (ret bool) (effects alloc))
(fn escape_into_bytes_native (h i64) (s string) (ret bool) (effects alloc))
(fn json_hex_value (c u8) (ret i64) (effects alloc))
(fn json_read_hex4 (s string) (pos u64) (ret i64) (effects alloc))
(fn json_emit_utf8 (h i64) (cp u32) (ret bool) (effects alloc))
(fn put_byte_bytes_native (h i64) (v u32) (ret unit) (effects alloc))
(fn json_emit_utf8_bytes (h i64) (cp u32) (ret bool) (effects alloc))
(fn unescape_escape_at_native (h i64) (s string) (pos u64) (n u64) (ret i64) (effects alloc))
(fn err_at (pos i64) (ret i64) (effects alloc))
(fn is_hex (c u8) (ret bool) (effects alloc))
(fn is_digit (c u8) (ret bool) (effects alloc))
(fn valid_escape (c u8) (ret bool) (effects alloc))
(fn is_ws (c u8) (ret bool) (effects alloc))
(fn skip_ws (s string) (pos i64) (ret i64) (effects alloc))
(fn starts_at (s string) (pos i64) (lit string) (ret bool) (effects alloc))
(fn scan_string_valid_native (s string) (pos i64) (n i64) (ret i64) (effects alloc))
(fn parse_escape (s string) (pos i64) (ret i64) (effects alloc))
(fn parse_string (s string) (pos i64) (ret i64) (effects alloc))
(fn number_end_valid_native (s string) (start i64) (ends i64) (ret bool) (effects alloc))
(fn parse_number (s string) (pos i64) (ret i64) (effects alloc))
(fn parse_value (s string) (pos i64) (depth u64) (ret i64) (effects alloc))
(fn parse_array (s string) (pos i64) (depth u64) (ret i64) (effects alloc))
(fn parse_object (s string) (pos i64) (depth u64) (ret i64) (effects alloc))
(fn push_u8_native (sh i64) (v u32) (ret unit) (effects alloc))
(fn err_u (pos u64) (ret i64) (effects alloc))
(fn skip_ws_u (s string) (pos u64) (slen u64) (ret u64) (effects alloc))
(fn skip_ws_native (s string) (pos i64) (n i64) (ret i64) (effects alloc))
(fn utf8_len_native (s string) (pos u64) (n u64) (ret u64) (effects alloc))
(fn decode_unicode_native (s string) (sh i64) (pos i64) (n i64) (ret i64) (effects alloc))
(fn decode_escape_native (s string) (sh i64) (pos i64) (n i64) (ret i64) (effects alloc))
(fn copy_utf8_to_vec (s string) (sh i64) (pos i64) (ul u64) (ret unit) (effects alloc))
(fn decode_string_native (s string) (nh i64) (start i64) (esc i64) (n i64) (ret i64) (effects alloc))
(fn scan_string_native (s string) (nh i64) (pos u64) (slen u64) (ret i64) (effects alloc))
(fn scan_string_complex_native (s string) (nh i64) (st0 i64) (i0 i64) (n i64) (ret i64) (effects alloc))
(fn set_cell (nh i64) (idx u64) (val u32) (ret unit) (effects alloc))
(fn set2_cell (nh i64) (idx u64) (a u32) (b u32) (ret unit) (effects alloc))
(fn push_node4 (nh i64) (kf u32) (koff u32) (a u32) (b u32) (ret unit) (effects alloc))
(fn is_nan_native (x f64) (ret bool) (effects alloc))
(fn may_overflow_real_native (s string) (start i64) (end i64) (ret bool) (effects alloc))
(fn twenty_fits_u64 (s string) (start i64) (ret bool) (effects alloc))
(fn parse_number_node (s string) (nh i64) (pos u64) (slen u64) (c0 u8) (koff u32) (ret i64) (effects alloc))
(fn parse_number_slow (s string) (nh i64) (pos i64) (n i64) (koff u32) (ret i64) (effects alloc))
(fn parse_string_node_native (s string) (nh i64) (pos u64) (slen u64) (koff u32) (ret i64) (effects alloc))
(fn parse_scalar_native (s string) (nh i64) (pos u64) (slen u64) (c u8) (koff u32) (ret i64) (effects alloc))
(fn node_total (nh i64) (ret i64) (effects alloc))
(fn parse_scalar_root_native (s string) (nh i64) (pos u64) (slen u64) (c u8) (ret i64) (effects alloc))
(fn parse_doc_native (s string) (nh i64) (ret i64) (effects alloc))
(fn valid_handle_native (h i64) (ret bool) (effects alloc))
(fn node_word (h i64) (idx i64) (w u64) (ret u32) (effects alloc))
(fn src_handle_of (h i64) (ret i64) (effects alloc))
(fn source_pin_of (h i64) (ret i64) (effects alloc))
(fn key_matches (src string) (sh i64) (key_off u32) (path string) (seg_start i64) (seg_len i64) (ret bool) (effects alloc))
(fn next_sibling (h i64) (idx i64) (ret i64) (effects alloc))
(fn find_member (h i64) (src string) (sh i64) (obj_idx i64) (path string) (seg_start i64) (seg_len i64) (ret i64) (effects alloc))
(fn cache_vec_of (h i64) (ret i64) (effects alloc))
(fn array_child (h i64) (arr_idx i64) (idx u64) (ret i64) (effects alloc))
(fn next_slash_or_end_native (path string) (start i64) (plen i64) (ret i64) (effects alloc))
(fn path_cache_slot_native (path string) (plen i64) (ret u64) (effects alloc))
(fn path_cache_get_native (h i64) (path string) (plen i64) (ret i64) (effects alloc))
(fn path_cache_put_native (h i64) (path string) (plen i64) (node i64) (ret unit) (effects alloc))
(fn find_path_native (h i64) (path string) (ret i64) (effects alloc))
(fn fast_f64_or_native (s string) (off u64) (len u64) (fallback f64) (ret f64) (effects alloc))
(fn write_newline_indent (h i64) (depth u64) (width u64) (ret bool) (effects alloc))
(fn valid_fast_native (s string) (ret bool) (effects alloc))
```


## Benchmarks and verification


See [`docs/BENCHMARKS.md`](BENCHMARKS.md) for measurement protocol and

reproduction commands. `make test` runs the 113-case native/interpreter

parity gate (`tests/json_native_parity.py`), deep nesting (2000/10000

levels), parse/free reuse with ASan leak checks, and the smoke suites.
