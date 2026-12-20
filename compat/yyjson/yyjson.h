#ifndef YYJSON_H
#define YYJSON_H

/*
 * anjson yyjson-compatible C API subset (read/query only).
 *
 * This header is an independent source-level compatibility subset written for
 * anjson. The interface names, type constants and function semantics follow
 * yyjson 0.13.0 (Copyright (c) 2020 YaoYuan, MIT License), but this file and
 * compat/yyjson/src/compat.anl contain no yyjson source code. See
 * compat/yyjson/README.md and THIRD_PARTY_NOTICES.md.
 *
 * Supported: yyjson_read() with flags == YYJSON_READ_NOFLAG, yyjson_doc_free,
 * yyjson_doc_get_root, object/array lookup and size, type predicates and
 * scalar getters, yyjson_equals_str/strn.
 *
 * Not supported in this subset (v0): other read flags, iterators, type
 * descriptors/raw values, mutable documents, writer, JSON Pointer/Patch,
 * allocator hooks, yyjson_read_opts/read_file/read_fp, and direct access to
 * yyjson_val/yyjson_doc fields (the types are opaque here). Callers using the
 * field layout of upstream yyjson structs are not source-compatible.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** yyjson version whose interface this subset follows. */
#define YYJSON_VERSION_MAJOR 0
#define YYJSON_VERSION_MINOR 13
#define YYJSON_VERSION_PATCH 0
#define YYJSON_VERSION_HEX 0x000D00
#define YYJSON_VERSION_STRING "0.13.0"

/* ---- JSON types (values match yyjson 0.13.0) ---- */

typedef uint8_t yyjson_type;
#define YYJSON_TYPE_NONE ((uint8_t)0)
#define YYJSON_TYPE_RAW  ((uint8_t)1)
#define YYJSON_TYPE_NULL ((uint8_t)2)
#define YYJSON_TYPE_BOOL ((uint8_t)3)
#define YYJSON_TYPE_NUM  ((uint8_t)4)
#define YYJSON_TYPE_STR  ((uint8_t)5)
#define YYJSON_TYPE_ARR  ((uint8_t)6)
#define YYJSON_TYPE_OBJ  ((uint8_t)7)

typedef uint8_t yyjson_subtype;
#define YYJSON_SUBTYPE_NONE  ((uint8_t)(0 << 3))
#define YYJSON_SUBTYPE_FALSE ((uint8_t)(0 << 3))
#define YYJSON_SUBTYPE_TRUE  ((uint8_t)(1 << 3))
#define YYJSON_SUBTYPE_UINT  ((uint8_t)(0 << 3))
#define YYJSON_SUBTYPE_SINT  ((uint8_t)(1 << 3))
#define YYJSON_SUBTYPE_REAL  ((uint8_t)(2 << 3))
#define YYJSON_SUBTYPE_NOESC ((uint8_t)(1 << 3))

#define YYJSON_TYPE_MASK     ((uint8_t)0x07)
#define YYJSON_TYPE_BIT      ((uint8_t)3)
#define YYJSON_SUBTYPE_MASK  ((uint8_t)0x18)
#define YYJSON_SUBTYPE_BIT   ((uint8_t)2)
#define YYJSON_RESERVED_MASK ((uint8_t)0xE0)
#define YYJSON_RESERVED_BIT  ((uint8_t)3)
#define YYJSON_TAG_MASK      ((uint8_t)0xFF)
#define YYJSON_TAG_BIT       ((uint8_t)8)

/* ---- Reader flags ---- */

typedef uint32_t yyjson_read_flag;

/** Default option (RFC 8259 compliant). Other flags are not supported. */
static const yyjson_read_flag YYJSON_READ_NOFLAG = 0;

/* ---- Opaque document and value types ---- */

typedef struct yyjson_doc yyjson_doc;
typedef struct yyjson_val yyjson_val;

/* ---- Reader and document API ---- */

/**
 * Parse len bytes of JSON.
 *
 * Only flg == YYJSON_READ_NOFLAG (0) is accepted; any other flag returns NULL.
 * dat == NULL or len == 0 returns NULL. Invalid JSON returns NULL. The input
 * bytes are copied by the library, so the caller may free or reuse dat
 * immediately after yyjson_read() returns.
 */
yyjson_doc *yyjson_read(const char *dat, size_t len, yyjson_read_flag flg);

/** Release a document and all values/strings it owns. NULL is a no-op. */
void yyjson_doc_free(yyjson_doc *doc);

/** Root value, or NULL when doc is NULL. Valid until yyjson_doc_free(doc). */
yyjson_val *yyjson_doc_get_root(const yyjson_doc *doc);

/* ---- Object API ---- */

/** Number of key-value pairs in obj, or 0 when obj is NULL/not an object. */
size_t yyjson_obj_size(const yyjson_val *obj);

/** Look up a NUL-terminated key in obj; returns NULL when missing/invalid. */
yyjson_val *yyjson_obj_get(const yyjson_val *obj, const char *key);

/** Look up key_len bytes of key in obj; returns NULL when missing/invalid. */
yyjson_val *yyjson_obj_getn(const yyjson_val *obj, const char *key,
                            size_t key_len);

/* ---- Array API ---- */

/** Number of elements in arr, or 0 when arr is NULL/not an array. */
size_t yyjson_arr_size(const yyjson_val *arr);

/** Element at idx, or NULL when arr is NULL/not an array/out of range. */
yyjson_val *yyjson_arr_get(const yyjson_val *arr, size_t idx);

/** First element of arr, or NULL when arr is NULL/not an array/empty. */
yyjson_val *yyjson_arr_get_first(const yyjson_val *arr);

/** Last element of arr, or NULL when arr is NULL/not an array/empty. */
yyjson_val *yyjson_arr_get_last(const yyjson_val *arr);

/* ---- Type predicates (false for NULL) ---- */

bool yyjson_is_null(const yyjson_val *val);
bool yyjson_is_true(const yyjson_val *val);
bool yyjson_is_false(const yyjson_val *val);
bool yyjson_is_bool(const yyjson_val *val);
bool yyjson_is_uint(const yyjson_val *val);
bool yyjson_is_sint(const yyjson_val *val);
bool yyjson_is_int(const yyjson_val *val);
bool yyjson_is_real(const yyjson_val *val);
bool yyjson_is_num(const yyjson_val *val);
bool yyjson_is_str(const yyjson_val *val);
bool yyjson_is_arr(const yyjson_val *val);
bool yyjson_is_obj(const yyjson_val *val);

/* ---- Value content API ---- */

/** Type code (YYJSON_TYPE_*), or YYJSON_TYPE_NONE for NULL. */
yyjson_type yyjson_get_type(const yyjson_val *val);

/** Subtype bits (YYJSON_SUBTYPE_*), or YYJSON_SUBTYPE_NONE for NULL. */
yyjson_subtype yyjson_get_subtype(const yyjson_val *val);

/** String/raw byte length or array/object element count; 0 for NULL/other. */
size_t yyjson_get_len(const yyjson_val *val);

/** Integer value cast to int (may truncate); 0 for non-integers. */
int yyjson_get_int(const yyjson_val *val);

/** Integer value as int64_t; 0 for non-integers. */
int64_t yyjson_get_sint(const yyjson_val *val);

/** Integer value as uint64_t; 0 for non-integers. */
uint64_t yyjson_get_uint(const yyjson_val *val);

/** Real value as double; 0.0 for non-reals (integers are not converted). */
double yyjson_get_real(const yyjson_val *val);

/** Boolean value; false for non-bools. */
bool yyjson_get_bool(const yyjson_val *val);

/**
 * Decoded NUL-terminated string, or NULL for non-strings. The returned
 * pointer stays valid until yyjson_doc_free(); the string may contain
 * embedded NUL bytes whose length is reported by yyjson_get_len().
 */
const char *yyjson_get_str(const yyjson_val *val);

/** Whether val is a string equal to a NUL-terminated C string. */
bool yyjson_equals_str(const yyjson_val *val, const char *str);

/** Whether val is a string equal to len bytes at str. */
bool yyjson_equals_strn(const yyjson_val *val, const char *str, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* YYJSON_H */
