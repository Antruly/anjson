#ifndef ANJSON_H
#define ANJSON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#if defined(__x86_64__) && defined(__BMI__)
#include <immintrin.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * anjson C ABI
 *
 * Shared library: build/libanjson.so (Linux ELF x86-64, System V ABI).
 * Link with -lanjson or load with dlopen(); all symbols are plain C symbols.
 *
 * Ownership and lifetimes:
 *   - anjson_parse() returns an opaque document handle (> 0) that owns the
 *     parsed DOM and a private copy of the input bytes. Release it exactly
 *     once with anjson_free(). Returning 0 means failure.
 *   - anjson_free(doc) is a no-op for doc <= 0. A handle must not be used
 *     after it is freed; double free is undefined behavior.
 *   - Input buffers passed to anjson_parse(), anjson_validate() and
 *     anjson_minify() are not retained after the call returns: the library
 *     copies the bytes internally. Likewise path buffers are only read for
 *     the duration of the call.
 *   - Output is written only to caller-provided buffers. The library never
 *     returns pointers into its internal storage.
 *
 * Threading:
 *   - Each document handle is an independent, single-threaded object: do not
 *     call functions on the same handle concurrently from multiple threads.
 *   - Handles do not share ownership, but the underlying AnLang runtime keeps
 *     process-global allocation state without a lock; synchronize externally
 *     if you call the library from multiple threads at the same time.
 *
 * Arguments:
 *   - A byte pointer with a length is always (ptr, len). ptr == NULL is valid
 *     only when len == 0. The path "" (including NULL with path_len == 0) is
 *     the root path.
 *   - APIs taking a "size_t *out_len" require a non-NULL out_len pointer.
 */

typedef int64_t anjson_doc;

typedef enum anjson_status {
    ANJSON_OK = 0,
    ANJSON_ERR_INVALID_ARGUMENT = -1,
    ANJSON_ERR_NO_MEMORY = -2,
    ANJSON_ERR_MISSING = -3,
    ANJSON_ERR_PARSE = -4,
    ANJSON_ERR_BUFFER_TOO_SMALL = -5,
    ANJSON_ERR_STATE = -6,
    ANJSON_ERR_NONFINITE = -7,
    ANJSON_ERR_INVALID_STRING = -8
} anjson_status;

typedef enum anjson_type_code {
    ANJSON_TYPE_INVALID = 0,
    ANJSON_TYPE_NULL = 1,
    ANJSON_TYPE_BOOL = 2,
    ANJSON_TYPE_INT = 3,
    ANJSON_TYPE_REAL = 4,
    ANJSON_TYPE_STRING = 5,
    ANJSON_TYPE_ARRAY = 6,
    ANJSON_TYPE_OBJECT = 7,
    ANJSON_TYPE_RAW = 8 /* raw number (NUMBER_AS_RAW / BIGNUM_AS_RAW) */
} anjson_type_code;

/* Read flags for anjson_parse_ex / anjson_parse_insitu / anjson_pool_parse.
 * Bit positions match yyjson 0.13.0 for bits 0..14; bit 15 and above are
 * rejected as invalid arguments.  ANJSON_READ_JSON5 is the composite of the
 * JSON5-style extension bits. */
typedef enum anjson_read_flag {
    ANJSON_READ_NOFLAG = 0,
    ANJSON_READ_INSITU = 1u << 0,
    ANJSON_READ_STOP_WHEN_DONE = 1u << 1,
    ANJSON_READ_ALLOW_TRAILING_COMMAS = 1u << 2,
    ANJSON_READ_ALLOW_COMMENTS = 1u << 3,
    ANJSON_READ_ALLOW_INF_AND_NAN = 1u << 4,
    ANJSON_READ_NUMBER_AS_RAW = 1u << 5,
    ANJSON_READ_ALLOW_INVALID_UNICODE = 1u << 6,
    ANJSON_READ_BIGNUM_AS_RAW = 1u << 7,
    ANJSON_READ_ALLOW_BOM = 1u << 8,
    ANJSON_READ_ALLOW_EXT_NUMBER = 1u << 9,
    ANJSON_READ_ALLOW_EXT_ESCAPE = 1u << 10,
    ANJSON_READ_ALLOW_EXT_WHITESPACE = 1u << 11,
    ANJSON_READ_ALLOW_SINGLE_QUOTED_STR = 1u << 12,
    ANJSON_READ_ALLOW_UNQUOTED_KEY = 1u << 13,
    ANJSON_READ_ALLOW_UNESCAPED_CTRL = 1u << 14,
    ANJSON_READ_JSON5 = (1u << 2) | (1u << 3) | (1u << 4) |
                        (1u << 9) | (1u << 10) | (1u << 11) |
                        (1u << 12) | (1u << 13) | (1u << 14)
} anjson_read_flag;

/* Extended parse status used by the read-mode entry points. */
typedef struct anjson_parse_error {
    int64_t code;   /* ANJSON_OK, ANJSON_ERR_PARSE, ANJSON_ERR_NO_MEMORY,
                       or ANJSON_ERR_INVALID_ARGUMENT */
    size_t offset;  /* 1-based byte offset for parse errors, else 0 */
} anjson_parse_error;

/* External arena for pool reading.  The caller owns the memory passed to
 * anjson_pool_init(); the pool is reused by anjson_pool_parse() and reset in
 * O(1) by anjson_pool_reset() / anjson_free() of a pool document. */
typedef int64_t anjson_pool;

/*
 * Parse len bytes of JSON text.
 *
 * Returns a positive document handle on success, or 0 on failure.
 * If error_offset is non-NULL it is set to 0 on success and on invalid
 * arguments, and to a 1-based byte offset of the first parse error when the
 * input is invalid JSON. Invalid arguments (data == NULL with len > 0, or a
 * length beyond the supported limit) return 0 with *error_offset = 0.
 * The input buffer is copied; the caller may reuse or free it immediately.
 */
int64_t anjson_parse(const uint8_t *data, size_t len, size_t *error_offset);

/*
 * Extended read API (YYJSON-compatible INSITU / pool / flags).
 *
 * anjson_parse_ex(data, len, flags, pool, error):
 *   Parses len bytes with the read flags.  pool == 0 uses the default
 *   allocator; pool > 0 uses an arena created with anjson_pool_init().
 *   With ANJSON_READ_INSITU the input buffer is mutated in place (unescaped
 *   strings are compacted and NUL-terminated inside the buffer, matching
 *   yyjson INSITU) and strings/real-number tokens borrow that buffer; the
 *   caller must keep it alive until anjson_free(doc).  Without INSITU the
 *   input is copied into private storage owned by the document.  On success
 *   returns a positive handle (0 on failure); error->code / error->offset
 *   receive the status (error may be NULL).  Returns 0 with code
 *   ANJSON_ERR_INVALID_ARGUMENT for unsupported flag bits or null data with
 *   len > 0, ANJSON_ERR_NO_MEMORY for allocation/pool exhaustion, and
 *   ANJSON_ERR_PARSE with a 1-based offset for invalid JSON.
 *
 * anjson_parse_insitu(data, len, flags, error):
 *   Convenience wrapper for anjson_parse_ex(data, len, flags |
 *   ANJSON_READ_INSITU, 0, error).  data must be writable.
 *
 * anjson_pool_init(buffer, size):
 *   Initializes an arena in caller-provided memory and returns a positive
 *   pool handle, or 0 on invalid arguments.  anjson_pool_free() forgets the
 *   handle without freeing buffer.
 *
 * anjson_pool_parse(pool, data, len, flags, error):
 *   Parses into the pool.  A pool holds one live document at a time: each
 *   parse resets the arena (invalidating any earlier document) and frees
 *   are O(1).  Without ANJSON_READ_INSITU the input is copied into the
 *   pool; with INSITU the input borrows the caller buffer (which must stay
 *   alive until anjson_free).  The pool buffer must be large enough for the
 *   document; ANJSON_ERR_NO_MEMORY is returned otherwise.
 */
int64_t anjson_parse_ex(const uint8_t *data, size_t len, uint32_t flags,
                        anjson_pool pool, anjson_parse_error *error);
int64_t anjson_parse_insitu(uint8_t *data, size_t len, uint32_t flags,
                            anjson_parse_error *error);
anjson_pool anjson_pool_init(void *buffer, size_t size);
void anjson_pool_free(anjson_pool pool);
int64_t anjson_pool_reset(anjson_pool pool);
size_t anjson_pool_used(anjson_pool pool);
int64_t anjson_pool_parse(anjson_pool pool, const uint8_t *data, size_t len,
                          uint32_t flags, anjson_parse_error *error);

/*
 * Release a document handle and its private input copy.
 * doc <= 0 is a no-op. Using doc after this call is undefined behavior.
 */
void anjson_free(int64_t doc);

/*
 * Return the root type code, or ANJSON_TYPE_INVALID (0) for an invalid handle.
 */
uint32_t anjson_type(int64_t doc);

/*
 * Return the type code at a /-separated path, or ANJSON_TYPE_INVALID (0) if
 * the path is missing or the handle/arguments are invalid.
 */
uint32_t anjson_path_type(int64_t doc, const uint8_t *path, size_t path_len);

/*
 * Return the element count of an array/object at path, or -1 if the path is
 * missing, the value is not a container, or the handle/arguments are invalid.
 */
int64_t anjson_path_len(int64_t doc, const uint8_t *path, size_t path_len);

/*
 * Typed lookups with explicit fallbacks. A missing path, type mismatch, or
 * invalid handle/arguments returns the supplied fallback unchanged.
 */
uint64_t anjson_path_u64(int64_t doc, const uint8_t *path, size_t path_len,
                         uint64_t fallback);
int64_t anjson_path_i64(int64_t doc, const uint8_t *path, size_t path_len,
                        int64_t fallback);
double anjson_path_f64(int64_t doc, const uint8_t *path, size_t path_len,
                       double fallback);
bool anjson_path_bool(int64_t doc, const uint8_t *path, size_t path_len,
                      bool fallback);

/*
 * Copy the string at path into a caller buffer.
 *
 * Return codes:
 *   ANJSON_OK (0)                     success; *out_len receives the byte
 *                                     length (not counting a NUL terminator)
 *   ANJSON_ERR_INVALID_ARGUMENT (-1)  out_len == NULL, out == NULL with
 *                                     cap > 0, invalid handle, or NULL path
 *                                     with path_len > 0
 *   ANJSON_ERR_NO_MEMORY (-2)         allocation failure
 *   ANJSON_ERR_MISSING (-3)           path missing or value is not a string;
 *                                     *out_len is set to 0
 *   ANJSON_ERR_BUFFER_TOO_SMALL (-5)  cap is smaller than the byte length;
 *                                     nothing is written to out and *out_len
 *                                     receives the required byte length
 *
 * Buffer semantics (no NUL is included in *out_len):
 *   - If out != NULL and cap >= len + 1, the len bytes are written and a
 *     trailing NUL is written at out[len]. Return 0.
 *   - If out != NULL and cap == len, exactly len bytes are written with no
 *     NUL. Return 0.
 *   - If cap < len, out is not modified. Return ANJSON_ERR_BUFFER_TOO_SMALL
 *     with *out_len = len.
 *   - out == NULL with cap == 0 is a size query: if len == 0 it returns
 *     ANJSON_OK with *out_len = 0; otherwise it returns
 *     ANJSON_ERR_BUFFER_TOO_SMALL with *out_len = len.
 *   - out == NULL with cap > 0 is ANJSON_ERR_INVALID_ARGUMENT.
 *   - On any error other than NO_MEMORY, *out_len is set to 0 (except for
 *     BUFFER_TOO_SMALL, which sets the required length).
 */
int64_t anjson_path_string(int64_t doc, const uint8_t *path, size_t path_len,
                           uint8_t *out, size_t cap, size_t *out_len);

/*
 * DOM access, iteration and RFC 6901 JSON Pointer
 * ================================================
 *
 * anjson_val is an opaque borrowed value handle owned by its document. It is
 * valid until anjson_free(doc) is called. NULL means "no value" (missing key,
 * out-of-range index, unresolved pointer, invalid argument, allocation
 * failure). A JSON null value is a non-NULL handle with type ANJSON_TYPE_NULL.
 * Passing NULL or a handle from a different document to a value function is
 * invalid (most functions return 0/-1/false/fallback; forged pointers are UB).
 *
 * Lifetime/ownership notes:
 *   - Value handles and iterator structs do not own memory; they borrow the
 *     document. They are invalidated by anjson_free(doc).
 *   - anjson_str_data(), anjson_obj_iter_key() and anjson_kv.key return
 *     borrowed contiguous byte pointers owned by the document (decoded escaped
 *     strings/keys are materialized on first access). They stay valid until
 *     anjson_free(doc); bytes may contain embedded NULs (always use lengths).
 *     They are NULL on type mismatch / invalid arguments / allocation failure.
 *   - Iterators are caller-allocated stack structs; free is a no-op. They walk
 *     members/elements in DOM (parse) order, including duplicate object keys;
 *     do not use an iterator after anjson_free(doc).
 *
 * Error/boundary semantics:
 *   - anjson_obj_len()/anjson_arr_len()/anjson_str_len() return -1 for NULL,
 *     invalid handles or a mismatched type (0 for a valid empty container or
 *     empty string).
 *   - anjson_obj_get()/anjson_obj_getn() return the first matching member
 *     (duplicate keys preserve parse order, first wins) or NULL. Empty keys
 *     are valid; key == NULL is invalid for anjson_obj_get(), and for
 *     anjson_obj_getn() is valid only with key_len == 0. Keys are exact raw
 *     bytes and may contain embedded NULs.
 *   - anjson_arr_get() takes a non-negative index; out of range, wrong type,
 *     or NULL returns NULL.
 *   - anjson_obj_iter_next_kv() returns 1 on an entry (writes key/key_len/val),
 *     0 at end, -1 for iter == NULL or out == NULL. anjson_obj_iter_next()
 *     returns the next value handle (NULL at end); anjson_obj_iter_key()
 *     returns the key of the most recently returned value.
 *   - Numeric getters take a fallback returned unchanged on NULL, wrong type,
 *     or out-of-range conversion. anjson_val_i64() accepts signed integers and
 *     unsigned values <= INT64_MAX; anjson_val_u64() accepts only
 *     non-negative integers; anjson_val_f64() reads reals and converts
 *     integers; anjson_val_bool() reads booleans; anjson_val_raw() returns
 *     the raw 64-bit payload (int bits, IEEE-754 bits for real, 0/1 for bool,
 *     0 for null) or fallback for other types.
 *   - anjson_str_copy() uses the same return codes and buffer/NUL rules as
 *     anjson_path_string() (ANJSON_OK, -1, -2, -3, -5).
 *
 * RFC 6901 JSON Pointer (anjson_ptr_get):
 *   - ptr_len == 0 (including ptr == NULL) addresses the document root.
 *   - A non-empty pointer must start with '/'; otherwise NULL is returned.
 *   - Reference tokens are separated by '/'; empty tokens are valid. "~1"
 *     decodes to '/', "~0" decodes to '~' in one left-to-right pass; any other
 *     '~' escape (or a trailing '~') fails resolution (NULL). NUL is treated
 *     as an ordinary pointer byte (matching yyjson_ptr_getn).
 *   - Object tokens compare against decoded key bytes; the first duplicate
 *     key wins. Array tokens must be "0" or a decimal integer without leading
 *     zeros; "-" (append), negative, empty, non-numeric, and out-of-range
 *     tokens fail resolution. Scalar/type mismatches fail resolution.
 *   - A successful pointer to JSON null returns a non-NULL handle of type
 *     ANJSON_TYPE_NULL. The result is cached per document; resolution is
 *     read-only and can be called repeatedly.
 */

typedef const void *anjson_val;

/* Stack-allocated iterators; treat the contents as opaque. */
typedef struct anjson_arr_iter { uint64_t _state[8]; } anjson_arr_iter;
typedef struct anjson_obj_iter { uint64_t _state[8]; } anjson_obj_iter;

/* Combined object-iterator entry output (written by anjson_obj_iter_next_kv). */
typedef struct anjson_kv {
    const uint8_t *key;
    size_t key_len;
    anjson_val val;
    uint32_t val_type;  /* same as anjson_val_type(val) */
    uint32_t _reserved;
} anjson_kv;

anjson_val anjson_doc_root(int64_t doc);
uint32_t anjson_val_type(anjson_val val);
bool anjson_val_is_null(anjson_val val);

int64_t anjson_obj_len(anjson_val obj);
anjson_val anjson_obj_get(anjson_val obj, const char *key);
anjson_val anjson_obj_getn(anjson_val obj, const uint8_t *key, size_t key_len);
int64_t anjson_arr_len(anjson_val arr);
anjson_val anjson_arr_get(anjson_val arr, size_t idx);
anjson_val anjson_arr_get_first(anjson_val arr);
anjson_val anjson_arr_get_last(anjson_val arr);

int64_t anjson_str_len(anjson_val val);
const uint8_t *anjson_str_data(anjson_val val, size_t *out_len);
int64_t anjson_str_copy(anjson_val val, uint8_t *out, size_t cap,
                        size_t *out_len);

int64_t anjson_val_i64(anjson_val val, int64_t fallback);
uint64_t anjson_val_u64(anjson_val val, uint64_t fallback);
double anjson_val_f64(anjson_val val, double fallback);
bool anjson_val_bool(anjson_val val, bool fallback);
uint64_t anjson_val_raw(anjson_val val, uint64_t fallback);

bool anjson_obj_iter_init(anjson_val obj, anjson_obj_iter *iter);
bool anjson_obj_iter_has_next(const anjson_obj_iter *iter);
anjson_val anjson_obj_iter_next(anjson_obj_iter *iter);
const uint8_t *anjson_obj_iter_key(const anjson_obj_iter *iter,
                                   size_t *out_len);
int64_t anjson_obj_iter_next_kv(anjson_obj_iter *iter, anjson_kv *out);
void anjson_obj_iter_free(anjson_obj_iter *iter);

bool anjson_arr_iter_init(anjson_val arr, anjson_arr_iter *iter);
bool anjson_arr_iter_has_next(const anjson_arr_iter *iter);
anjson_val anjson_arr_iter_next(anjson_arr_iter *iter);
anjson_val anjson_arr_iter_next_info(anjson_arr_iter *iter, uint32_t *out_type);
void anjson_arr_iter_free(anjson_arr_iter *iter);
bool anjson_obj_iter_init_unchecked(anjson_val obj, anjson_obj_iter *iter);
bool anjson_arr_iter_init_unchecked(anjson_val arr, anjson_arr_iter *iter);

anjson_val anjson_ptr_get(int64_t doc, const uint8_t *ptr, size_t ptr_len);

/*
 * Copy the raw number token at path (ANJSON_TYPE_RAW, created with
 * ANJSON_READ_NUMBER_AS_RAW or ANJSON_READ_BIGNUM_AS_RAW) into out.  The
 * return codes and buffer semantics are identical to anjson_path_string();
 * a missing path or a non-raw value returns ANJSON_ERR_MISSING (-3).
 */
int64_t anjson_path_raw(int64_t doc, const uint8_t *path, size_t path_len,
                        uint8_t *out, size_t cap, size_t *out_len);

/*
 * Validate len bytes of JSON text.
 *
 * Returns 0 if the input is valid JSON or if the arguments are invalid
 * (data == NULL with len > 0, or an unsupported length). Returns the 1-based
 * byte offset of the first error when the input is invalid JSON.
 * If error_offset is non-NULL it receives the same value as the return value
 * (0 when valid or on invalid arguments). The input is copied internally.
 */
int64_t anjson_validate(const uint8_t *data, size_t len, size_t *error_offset);

/*
 * Minify valid JSON bytes by removing whitespace outside strings.
 *
 * Return codes:
 *   ANJSON_OK (0)                     success; *out_len receives the byte
 *                                     length (not counting a NUL terminator)
 *   ANJSON_ERR_INVALID_ARGUMENT (-1)  out_len == NULL, data == NULL with
 *                                     len > 0, out == NULL with cap > 0, or
 *                                     an unsupported input length
 *   ANJSON_ERR_NO_MEMORY (-2)         allocation failure
 *   ANJSON_ERR_PARSE (-4)             input is not valid JSON;
 *                                     *out_len is set to 0
 *   ANJSON_ERR_BUFFER_TOO_SMALL (-5)  cap is smaller than the byte length;
 *                                     nothing is written to out and *out_len
 *                                     receives the required byte length
 *
 * Buffer semantics match anjson_path_string(): *out_len excludes the optional
 * trailing NUL; a NUL is written at out[len] only when out != NULL and
 * cap >= len + 1; cap == len writes exactly len bytes; out == NULL with
 * cap == 0 is a size query (returns ANJSON_OK with *out_len = 0 only if the
 * minified length is 0, otherwise ANJSON_ERR_BUFFER_TOO_SMALL with the
 * required length). The input buffer is copied internally.
 */
int64_t anjson_minify(const uint8_t *data, size_t len,
                      uint8_t *out, size_t cap, size_t *out_len);


/*
 * Parsed-DOM JSON writer
 * ======================
 *
 * anjson_doc_write() serializes an already parsed document handle.  Unlike
 * anjson_minify(), it emits JSON from the parsed DOM: numbers are normalized
 * with the same shortest round-trip rules as yyjson's writer (integers keep
 * their 64-bit value, reals are formatted from the parsed double, strings are
 * re-escaped according to flags) and object member order is preserved.
 *
 * Write flags follow yyjson 0.13.0 bit positions:
 *   ANJSON_WRITE_NOFLAG                0       compact, no extra escaping
 *   ANJSON_WRITE_PRETTY                1 << 0  4-space indent
 *   ANJSON_WRITE_ESCAPE_UNICODE        1 << 1  escape non-ASCII as \uXXXX
 *   ANJSON_WRITE_ESCAPE_SLASHES        1 << 2  escape '/' as '\/'
 *   ANJSON_WRITE_ALLOW_INF_AND_NAN     1 << 3  emit Infinity/-Infinity/NaN
 *   ANJSON_WRITE_INF_AND_NAN_AS_NULL   1 << 4  emit null for non-finite values
 *   ANJSON_WRITE_ALLOW_INVALID_UNICODE 1 << 5  copy/\ufffd invalid UTF-8
 *   ANJSON_WRITE_PRETTY_TWO_SPACES     1 << 6  2-space indent
 *   ANJSON_WRITE_NEWLINE_AT_END        1 << 7  append trailing newline
 *   ANJSON_WRITE_LOWERCASE_HEX         1 << 8  lowercase \uXXXX hex
 *   ANJSON_WRITE_PRETTY_TABS           1 << 9  tab indentation
 *
 * Buffer semantics match anjson_builder_write_into() / anjson_minify():
 * out == NULL with cap == 0 is a size query returning
 * ANJSON_ERR_BUFFER_TOO_SMALL with *out_len = required (or OK when empty);
 * out == NULL with cap > 0 and out_len == NULL return
 * ANJSON_ERR_INVALID_ARGUMENT; cap < required returns
 * ANJSON_ERR_BUFFER_TOO_SMALL without modifying out; cap >= required writes
 * exactly required bytes and, when cap > required, a trailing NUL.  Unknown
 * flag bits return ANJSON_ERR_INVALID_ARGUMENT.  A non-finite real without
 * ALLOW_INF_AND_NAN / INF_AND_NAN_AS_NULL returns ANJSON_ERR_NONFINITE; invalid
 * UTF-8 without ALLOW_INVALID_UNICODE returns ANJSON_ERR_INVALID_STRING.
 */
typedef uint32_t anjson_write_flag;
enum {
    ANJSON_WRITE_NOFLAG = 0,
    ANJSON_WRITE_PRETTY = 1u << 0,
    ANJSON_WRITE_ESCAPE_UNICODE = 1u << 1,
    ANJSON_WRITE_ESCAPE_SLASHES = 1u << 2,
    ANJSON_WRITE_ALLOW_INF_AND_NAN = 1u << 3,
    ANJSON_WRITE_INF_AND_NAN_AS_NULL = 1u << 4,
    ANJSON_WRITE_ALLOW_INVALID_UNICODE = 1u << 5,
    ANJSON_WRITE_PRETTY_TWO_SPACES = 1u << 6,
    ANJSON_WRITE_NEWLINE_AT_END = 1u << 7,
    ANJSON_WRITE_LOWERCASE_HEX = 1u << 8,
    ANJSON_WRITE_PRETTY_TABS = 1u << 9
};

int64_t anjson_doc_write(int64_t doc, uint32_t flags, uint8_t *out,
                         size_t cap, size_t *out_len);


/*
 * Mutable DOM API
 * ===============
 *
 * A mutable document owns an arena of value nodes, copied key/string bytes and
 * dynamic child arrays.  Handles are opaque non-zero int64 values:
 *   anjson_mut_doc  document handle (anjson_mut_new / anjson_mut_parse)
 *   anjson_mut_val  value handle owned by a document
 * A value belongs to exactly one document; mixing documents returns
 * ANJSON_ERR_INVALID_ARGUMENT.  Call anjson_mut_free(doc) exactly once to
 * release all nodes/strings/arrays; value handles become invalid and must not
 * be used afterwards.  Values are identified by handle (not raw pointers);
 * inserting the same value handle as a child of two parents is not supported
 * because object member keys are stored on the child value node.
 *
 * Keys and string values passed to this API are copied into the document.
 * Object member order is insertion order; duplicates are allowed via
 * obj_add / obj_add_* and removed/replaced by obj_put / put_*.
 * anjson_mut_write() uses the same flags and buffer semantics as
 * anjson_doc_write(); an unset root returns ANJSON_ERR_STATE.
 */
typedef int64_t anjson_mut_doc;
typedef int64_t anjson_mut_val;

/* Document lifecycle and serialization. */
int64_t anjson_mut_new(void);
void    anjson_mut_free(int64_t doc);
int64_t anjson_mut_parse(const uint8_t *data, size_t len, size_t *error_offset);
int64_t anjson_mut_write(int64_t doc, uint32_t flags, uint8_t *out,
                         size_t cap, size_t *out_len);
int64_t anjson_mut_get_root(int64_t doc);
int64_t anjson_mut_set_root(int64_t doc, int64_t val);

/* Value constructors (return 0 on failure). */
int64_t anjson_mut_new_null(int64_t doc);
int64_t anjson_mut_new_bool(int64_t doc, bool value);
int64_t anjson_mut_new_i64(int64_t doc, int64_t value);
int64_t anjson_mut_new_u64(int64_t doc, uint64_t value);
int64_t anjson_mut_new_f64(int64_t doc, double value);
int64_t anjson_mut_new_strn(int64_t doc, const uint8_t *str, size_t len);
int64_t anjson_mut_new_obj(int64_t doc);
int64_t anjson_mut_new_arr(int64_t doc);

/* Object access/mutation.  Return codes are ANJSON_OK or negative status. */
int64_t anjson_mut_obj_get(int64_t obj, const uint8_t *key, size_t key_len);
int64_t anjson_mut_obj_get_ptr(int64_t obj, const uint8_t *key, size_t key_len);
int64_t anjson_mut_obj_add(int64_t obj, const uint8_t *key, size_t key_len,
                           int64_t val);
int64_t anjson_mut_obj_put(int64_t obj, const uint8_t *key, size_t key_len,
                           int64_t val);
int64_t anjson_mut_obj_remove(int64_t obj, const uint8_t *key, size_t key_len);

/* Replace-with-scalar conveniences (one C ABI crossing). */
int64_t anjson_mut_put_null(int64_t doc, int64_t obj,
                            const uint8_t *key, size_t key_len);
int64_t anjson_mut_put_bool(int64_t doc, int64_t obj,
                            const uint8_t *key, size_t key_len, bool value);
int64_t anjson_mut_put_i64(int64_t doc, int64_t obj,
                           const uint8_t *key, size_t key_len, int64_t value);
int64_t anjson_mut_put_u64(int64_t doc, int64_t obj,
                           const uint8_t *key, size_t key_len, uint64_t value);
int64_t anjson_mut_put_f64(int64_t doc, int64_t obj,
                           const uint8_t *key, size_t key_len, double value);
int64_t anjson_mut_put_string(int64_t doc, int64_t obj,
                              const uint8_t *key, size_t key_len,
                              const uint8_t *str, size_t len);
int64_t anjson_mut_put_obj(int64_t doc, int64_t obj,
                           const uint8_t *key, size_t key_len);
int64_t anjson_mut_put_arr(int64_t doc, int64_t obj,
                           const uint8_t *key, size_t key_len);

/* Append-conveniences (duplicates allowed for objects). */
int64_t anjson_mut_obj_add_null(int64_t doc, int64_t obj,
                                const uint8_t *key, size_t key_len);
int64_t anjson_mut_obj_add_bool(int64_t doc, int64_t obj,
                                const uint8_t *key, size_t key_len, bool value);
int64_t anjson_mut_obj_add_i64(int64_t doc, int64_t obj,
                               const uint8_t *key, size_t key_len,
                               int64_t value);
int64_t anjson_mut_obj_add_u64(int64_t doc, int64_t obj,
                               const uint8_t *key, size_t key_len,
                               uint64_t value);
int64_t anjson_mut_obj_add_f64(int64_t doc, int64_t obj,
                               const uint8_t *key, size_t key_len,
                               double value);
int64_t anjson_mut_obj_add_string(int64_t doc, int64_t obj,
                                  const uint8_t *key, size_t key_len,
                                  const uint8_t *str, size_t len);
int64_t anjson_mut_obj_add_obj(int64_t doc, int64_t obj,
                               const uint8_t *key, size_t key_len);
int64_t anjson_mut_obj_add_arr(int64_t doc, int64_t obj,
                               const uint8_t *key, size_t key_len);

/* Array access/mutation. */
int64_t anjson_mut_arr_get(int64_t arr, int64_t idx);
int64_t anjson_mut_arr_append(int64_t arr, int64_t val);
int64_t anjson_mut_arr_set(int64_t arr, int64_t idx, int64_t val);
int64_t anjson_mut_arr_remove(int64_t arr, int64_t idx);
int64_t anjson_mut_arr_insert(int64_t arr, int64_t idx, int64_t val);
int64_t anjson_mut_arr_add_null(int64_t doc, int64_t arr);
int64_t anjson_mut_arr_add_bool(int64_t doc, int64_t arr, bool value);
int64_t anjson_mut_arr_add_i64(int64_t doc, int64_t arr, int64_t value);
int64_t anjson_mut_arr_add_u64(int64_t doc, int64_t arr, uint64_t value);
int64_t anjson_mut_arr_add_f64(int64_t doc, int64_t arr, double value);
int64_t anjson_mut_arr_add_string(int64_t doc, int64_t arr,
                                  const uint8_t *str, size_t len);
int64_t anjson_mut_arr_add_obj(int64_t doc, int64_t arr);
int64_t anjson_mut_arr_add_arr(int64_t doc, int64_t arr);

/* Value inspection. */
uint32_t anjson_mut_get_type(int64_t val);
int64_t  anjson_mut_get_len(int64_t val);
int64_t  anjson_mut_get_string(int64_t val, uint8_t *out, size_t cap,
                               size_t *out_len);
int64_t  anjson_mut_get_number(int64_t val, double *out);
int64_t  anjson_mut_get_i64(int64_t val, int64_t fallback);
uint64_t anjson_mut_get_u64(int64_t val, uint64_t fallback);
double   anjson_mut_get_f64(int64_t val, double fallback);
bool     anjson_mut_get_bool(int64_t val, bool fallback);

/* Deep-copy a value subtree into dst_doc; mem_copy is an alias. */
int64_t anjson_mut_deep_copy(int64_t dst_doc, int64_t val);
int64_t anjson_mut_mem_copy(int64_t dst_doc, int64_t val);

/*
 * JSON builder/writer
 * ===================
 *
 * A builder appends compact JSON directly into an internal growable byte
 * buffer (no DOM allocation per value).  The handle is opaque; passing an
 * invalid handle to any builder function returns ANJSON_ERR_INVALID_ARGUMENT
 * (or 0/false/NULL where the function has no status return).
 *
 * Contract:
 *   - Values are added in streaming order.  begin_object/begin_array open a
 *     container; end_object/end_array close the innermost container.
 *   - Inside an object each value must be preceded by key(); inside an array
 *     no key is allowed.  Insertion order is preserved; duplicate keys are
 *     allowed.
 *   - The root may be any JSON value (object, array, scalar).  A complete
 *     builder has exactly one finished root value and no open containers.
 *   - Keys, strings and booleans/numbers are appended verbatim except that
 *     strings and keys are escaped with the same rules as yyjson's default
 *     writer: '"', '\', \b, \f, \n, \r, \t use short escapes and other
 *     bytes below 0x20 become \u00XX (uppercase hex).  Bytes >= 0x20
 *     (including UTF-8 and '/') pass through unchanged.  Strings are
 *     length-delimited and may contain embedded NUL bytes.
 *   - Integers: add_i64/add_u64 cover the full 64-bit ranges including
 *     INT64_MIN and UINT64_MAX.
 *   - Reals (add_f64): NaN and +/-Infinity are rejected with
 *     ANJSON_ERR_NONFINITE and make the builder sticky-error until reset.
 *     Finite values are emitted in yyjson/ECMAScript compact notation
 *     (shortest round-tripping decimal, a decimal point on fixed-form
 *     integral reals such as 1.0 and 100.0, and scientific notation outside
 *     [1e-6, 1e21) such as 1e-7 and 1e21).
 *   - Structural errors (key outside an object, two consecutive keys,
 *     missing key for an object value, mismatched/unclosed containers,
 *     values after the root) return ANJSON_ERR_STATE.  Validation errors are
 *     checked before writing; any error after a valid handle is sticky: the
 *     builder remembers the first error, subsequent mutating calls return
 *     it, and anjson_builder_reset() clears it.  anjson_builder_free() is
 *     always safe and releases all memory.
 *   - anjson_builder_reset() truncates the output to length 0, resets the
 *     state stack/depth and clears the sticky error, while keeping the
 *     allocated output and stack buffers for reuse.
 *   - anjson_builder_data() returns a borrowed pointer into the internal
 *     buffer only when the builder is complete and error-free; the pointer
 *     is valid until the next mutation, reset or free.  It is not NUL
 *     terminated.  anjson_builder_len() returns the byte length under the
 *     same conditions (0 otherwise).
 *   - anjson_builder_write_into() copies the completed output using the same
 *     buffer semantics as anjson_minify() (size query with out == NULL and
 *     cap == 0, NUL terminator when cap >= len + 1, cap == len writes exactly
 *     len bytes; returns ANJSON_ERR_STATE if the builder is incomplete).
 */

typedef int64_t anjson_builder;

/* Create a builder, or return 0 on allocation failure. */
int64_t anjson_builder_new(void);

/* Release a builder and its buffers.  b <= 0 or invalid is a no-op. */
void anjson_builder_free(int64_t b);

/* Reset output/state/error while keeping allocated buffers. */
int64_t anjson_builder_reset(int64_t b);

/* Ensure the output buffer can hold at least cap bytes without reallocating. */
int64_t anjson_builder_reserve(int64_t b, size_t cap);

/* Container delimiters. */
int64_t anjson_builder_begin_object(int64_t b);
int64_t anjson_builder_end_object(int64_t b);
int64_t anjson_builder_begin_array(int64_t b);
int64_t anjson_builder_end_array(int64_t b);

/* Write an object key (nullptr is valid only when len == 0). */
int64_t anjson_builder_key(int64_t b, const uint8_t *key, size_t len);

/* Append scalar values. */
int64_t anjson_builder_add_null(int64_t b);
int64_t anjson_builder_add_bool(int64_t b, bool value);
int64_t anjson_builder_add_i64(int64_t b, int64_t value);
int64_t anjson_builder_add_u64(int64_t b, uint64_t value);
int64_t anjson_builder_add_f64(int64_t b, double value);
int64_t anjson_builder_add_string(int64_t b, const uint8_t *str, size_t len);

/*
 * Combined key + value convenience calls.  These are equivalent to calling
 * anjson_builder_key() followed by the corresponding builder_add_*() or
 * begin_*() in the same object.  All validation happens before any bytes are
 * written, so an invalid value argument (NULL with non-zero length, or a
 * non-finite f64) leaves the object unchanged.
 */
int64_t anjson_builder_key_null(int64_t b, const uint8_t *key, size_t key_len);
int64_t anjson_builder_key_bool(int64_t b, const uint8_t *key, size_t key_len,
                                bool value);
int64_t anjson_builder_key_i64(int64_t b, const uint8_t *key, size_t key_len,
                               int64_t value);
int64_t anjson_builder_key_u64(int64_t b, const uint8_t *key, size_t key_len,
                               uint64_t value);
int64_t anjson_builder_key_f64(int64_t b, const uint8_t *key, size_t key_len,
                               double value);
int64_t anjson_builder_key_string(int64_t b, const uint8_t *key,
                                  size_t key_len, const uint8_t *str,
                                  size_t len);
int64_t anjson_builder_key_begin_object(int64_t b, const uint8_t *key,
                                        size_t key_len);
int64_t anjson_builder_key_begin_array(int64_t b, const uint8_t *key,
                                       size_t key_len);

/* Borrowed view of a complete builder's compact JSON bytes. */
const uint8_t *anjson_builder_data(int64_t b);
size_t anjson_builder_len(int64_t b);
bool anjson_builder_complete(int64_t b);

/* Current sticky error (0 if none), or ANJSON_ERR_INVALID_ARGUMENT. */
int64_t anjson_builder_error(int64_t b);

/* Copy the completed JSON into out; two-phase size query supported. */
int64_t anjson_builder_write_into(int64_t b, uint8_t *out, size_t cap,
                                  size_t *out_len);


/*
 * Optional inline fast paths (same semantics as the exported ABI symbols).
 * Define ANJSON_NO_FAST_INLINE before including this header to force calls to
 * the shared-library symbols instead. Exported symbols always remain available
 * for FFI/ctypes users. These inline helpers read the library's documented
 * value/iterator layout for the current 64-bit Linux ABI.
 */
/* Internal helpers used by the optional inline fast paths below. */
uint64_t anjson__ensure_proxies_for(anjson_val val);
const uint8_t *anjson__val_key(anjson_val val, size_t *out_len);

#ifndef ANJSON_NO_FAST_INLINE

#if defined(__GNUC__) || defined(__clang__)
#define ANJSON__INLINE static inline __attribute__((always_inline))
#else
#define ANJSON__INLINE static inline
#endif

ANJSON__INLINE uint64_t anjson__ld64(const void *p) {
    uint64_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
ANJSON__INLINE uint32_t anjson__ld32(const void *p) {
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}
ANJSON__INLINE void anjson__st64(void *p, uint64_t v) {
    memcpy(p, &v, sizeof(v));
}

/* Fast value node (FN), 16 or 32 bytes, 16-byte aligned; value handles point
 * to an FN with low 4 bits carrying kind (bits 0..2) and flag (bit 3):
 *   +0  head: kind bits 0..2 | flag bit 3 | byte delta (bits 4..35) | key
 *       length (bits 36..63, 28 bits). Containers store the next-sibling
 *       delta in bits 4..35 and set flag bit 3; object-member leaves store
 *       their key delta in bits 4..35; other leaves have delta 0. Key length
 *       is non-zero only for object members.
 *   +8  payload: int bits / f64 bits / bool / string packed ptr48|len<<48
 *       (or length sentinel 0xffff at ptr-8) / container: count (bits 0..31)
 *       | (table_address - record_address) << 32
 *   +16 container only: key byte delta (bits 0..31) | first-child tag
 *       (bits 32..35)
 *   +24 container only: first-child value handle (0 when empty)
 * Leaves are 16-byte records; every container is a 32-byte record. Container
 * handles therefore end in 14 (array: kind 6 | flag 8) or 15 (object:
 * kind 7 | flag 8); leaf bit 3 marks signed integers. */
#define ANJSON__NEXT_MASK 0x0000FFFFFFFFFFF0ull
#define ANJSON__PTR48_MASK 0x0000FFFFFFFFFFFFull


ANJSON__INLINE uint64_t anjson__core(anjson_val v) {
    return ((uint64_t)(uintptr_t)v) & ~(uint64_t)15u;
}
ANJSON__INLINE uint64_t anjson__w0(uint64_t fn) {
    return anjson__ld64((const void *)(uintptr_t)fn);
}
ANJSON__INLINE uint32_t anjson__tag(anjson_val v) {
    return (uint32_t)((uintptr_t)v & 7u);
}
ANJSON__INLINE uint32_t anjson__flag(anjson_val v) {
    return (uint32_t)(((uintptr_t)v >> 3) & 3u);
}
ANJSON__INLINE anjson_val anjson__fn_val(uint64_t fn) {
    return (anjson_val)(uintptr_t)(fn | (anjson__w0(fn) & 15u));
}
ANJSON__INLINE uint32_t anjson__delta32(uint64_t w0) {
#if defined(__x86_64__) && defined(__BMI__)
    return (uint32_t)_bextr_u64(w0, 4, 32);
#else
    return (uint32_t)(w0 >> 4);
#endif
}
ANJSON__INLINE uint64_t anjson__cont_next(uint64_t cur, uint64_t w0) {
    return cur + anjson__delta32(w0);
}
ANJSON__INLINE uint64_t anjson__next_obj(uint64_t cur, uint64_t w0) {
    if ((w0 & 6u) == 6u) {
        return anjson__cont_next(cur, w0);
    }
    return cur + 16u;
}
ANJSON__INLINE uint64_t anjson__next_arr(uint64_t cur, uint64_t w0) {
    return anjson__next_obj(cur, w0);
}
ANJSON__INLINE bool anjson__val_is_empty_container(anjson_val v) {
    if (!v) return false;
    uint32_t k = anjson__tag(v);
    if (k != 6u && k != 7u) return false;
    uint64_t w1 = anjson__ld64((const void *)(uintptr_t)(anjson__core(v) + 8));
    return (uint32_t)w1 == 0;
}

ANJSON__INLINE anjson_val anjson__doc_root(int64_t doc) {
    if (doc <= 0) return NULL;
    if ((uintptr_t)doc & 1u) return (anjson_doc_root)(doc);
    const uint8_t *base = *(const uint8_t *const *)(uintptr_t)doc;
    if (!base) return NULL;
    uint64_t root = anjson__ld64(base + 56);
    if (!root) return (anjson_doc_root)(doc);
    return (anjson_val)(uintptr_t)root;
}
ANJSON__INLINE uint32_t anjson__val_type(anjson_val v) {
    return anjson__tag(v);
}
ANJSON__INLINE bool anjson__val_is_null(anjson_val v) {
    return anjson__val_type(v) == 1u;
}
ANJSON__INLINE int64_t anjson__obj_len(anjson_val obj) {
    if (anjson__tag(obj) != 7u) return -1;
    return (int64_t)(uint32_t)anjson__ld64((const void *)(uintptr_t)(anjson__core(obj) + 8));
}
ANJSON__INLINE int64_t anjson__arr_len(anjson_val arr) {
    if (anjson__tag(arr) != 6u) return -1;
    return (int64_t)(uint32_t)anjson__ld64((const void *)(uintptr_t)(anjson__core(arr) + 8));
}
ANJSON__INLINE int64_t anjson__str_len(anjson_val val) {
    if (anjson__tag(val) != 5u) return -1;
    uint64_t w1 = anjson__ld64((const void *)(uintptr_t)((uintptr_t)val + 3u));
    uint64_t n = w1 >> 48;
    if (n == 0xffffu) {
        uint64_t p = w1 & ANJSON__PTR48_MASK;
        return p ? (int64_t)anjson__ld64((const void *)(uintptr_t)(p - 8)) : 0;
    }
    return (int64_t)n;
}
ANJSON__INLINE const uint8_t *anjson__str_data(anjson_val val, size_t *out_len) {
    if (anjson__tag(val) != 5u) {
        if (out_len) *out_len = 0;
        return NULL;
    }
    uint64_t w1 = anjson__ld64((const void *)(uintptr_t)((uintptr_t)val + 3u));
    uint64_t p = w1 & ANJSON__PTR48_MASK;
    uint64_t n = w1 >> 48;
    if (n == 0xffffu) n = p ? anjson__ld64((const void *)(uintptr_t)(p - 8)) : 0;
    if (out_len) *out_len = (size_t)n;
    return (const uint8_t *)(uintptr_t)p;
}
ANJSON__INLINE uint64_t anjson__val_raw(anjson_val val, uint64_t fallback) {
    uint32_t k = anjson__tag(val);
    if (k == 0u) return fallback;
    uint64_t fn = anjson__core(val);
    if (k == 3u || k == 4u) return anjson__ld64((const void *)(uintptr_t)(fn + 8));
    if (k == 2u) return anjson__ld64((const void *)(uintptr_t)(fn + 8)) ? 1u : 0u;
    if (k == 1u) return 0u;
    return fallback;
}
ANJSON__INLINE int64_t anjson__val_i64(anjson_val val, int64_t fallback) {
    if (anjson__tag(val) != 3u) return fallback;
    uint64_t bits = anjson__ld64((const void *)(uintptr_t)(anjson__core(val) + 8));
    if ((uintptr_t)val & 8u) return (int64_t)bits;
    if (bits <= (uint64_t)INT64_MAX) return (int64_t)bits;
    return fallback;
}
ANJSON__INLINE uint64_t anjson__val_u64(anjson_val val, uint64_t fallback) {
    if (anjson__tag(val) != 3u) return fallback;
    if ((uintptr_t)val & 8u) return fallback;
    return anjson__ld64((const void *)(uintptr_t)(anjson__core(val) + 8));
}
ANJSON__INLINE bool anjson__val_bool(anjson_val val, bool fallback) {
    if (anjson__tag(val) != 2u) return fallback;
    return anjson__ld64((const void *)(uintptr_t)(anjson__core(val) + 8)) != 0;
}
ANJSON__INLINE double anjson__val_f64(anjson_val val, double fallback) {
    uint32_t k = anjson__tag(val);
    if (k == 4u) {
        uint64_t w;
        double d;
        memcpy(&w, (const void *)(uintptr_t)(anjson__core(val) + 8), 8);
        memcpy(&d, &w, 8);
        return d;
    }
    if (k == 3u) {
        uint64_t w = anjson__ld64((const void *)(uintptr_t)(anjson__core(val) + 8));
        if ((uintptr_t)val & 8u) return (double)(int64_t)w;
        return (double)w;
    }
    return fallback;
}

/* Injective fingerprint for keys up to 16 bytes (and first/last 8 for longer
 * keys); x covers the first bytes, y the last bytes. */
ANJSON__INLINE void anjson__key_fp2(const uint8_t *k, size_t n,
                                    uint64_t *out_x, uint64_t *out_y) {
    uint64_t x = 0, y = 0;
    if (n >= 8) {
        memcpy(&x, k, 8);
        memcpy(&y, k + n - 8, 8);
    } else if (n >= 4) {
        uint32_t p, q;
        memcpy(&p, k, 4);
        memcpy(&q, k + n - 4, 4);
        x = (uint64_t)p | ((uint64_t)q << 32);
    } else if (n != 0) {
        x = (uint64_t)k[0] | ((uint64_t)k[n - 1] << 8) |
            ((uint64_t)k[n >> 1] << 16);
    }
    *out_x = x;
    *out_y = y;
}
ANJSON__INLINE int anjson__bytes_eq(const uint8_t *a, const uint8_t *b, size_t n) {
    size_t i = 0;
    while (i + 8 <= n) {
        if (anjson__ld64(a + i) != anjson__ld64(b + i)) return 0;
        i += 8;
    }
    while (i < n) {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return 1;
}
ANJSON__INLINE int anjson__eq_bytes16(const uint8_t *a, const uint8_t *b, size_t n) {
#if defined(__SSE2__)
    if (n >= 16) {
        __m128i a0 = _mm_loadu_si128((const __m128i *)(const void *)a);
        __m128i b0 = _mm_loadu_si128((const __m128i *)(const void *)b);
        __m128i a1 = _mm_loadu_si128((const __m128i *)(const void *)(a + n - 16));
        __m128i b1 = _mm_loadu_si128((const __m128i *)(const void *)(b + n - 16));
        uint32_t ok = (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(a0, b0)) &
                      (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(a1, b1));
        if (ok != 0xffffu) return 0;
        size_t i = 16, end = n - 16;
        while (i < end) {
            if (anjson__ld64(a + i) != anjson__ld64(b + i)) return 0;
            i += 8;
        }
        return 1;
    }
#endif
    return anjson__bytes_eq(a, b, n);
}
ANJSON__INLINE uint64_t anjson__obj_slot(uint64_t fn, size_t klen,
                                         const uint8_t *key) {
    (void)klen;
    uint32_t p = (uint32_t)(uintptr_t)key;
    uint32_t f = (uint32_t)fn;
    uint32_t h = (p * 0x9e3779b1u) ^ (f * 0x85ebca6bu);
    return (uint64_t)(h >> 21);
}
ANJSON__INLINE uint64_t anjson__arr_slot(uint64_t fn, size_t idx) {
    uint64_t h = (((uint64_t)idx ^ (fn >> 4)) + 0x9e3779b97f4a7c15ULL)
                 * 0xbf58476d1ce4e5b9ULL;
    return h >> 55;
}
ANJSON__INLINE uint64_t anjson__long_fp(uint64_t x, uint64_t y) {
    return x ^ ((y << 17) | (y >> 47));
}
ANJSON__INLINE const uint8_t *anjson__key_ptr(uint64_t cur, uint64_t w0) {
    uint64_t delta = ((w0 & 6u) == 6u)
        ? (uint64_t)anjson__ld32((const void *)(uintptr_t)(cur + 16))
        : (uint64_t)anjson__delta32(w0);
    return (const uint8_t *)(uintptr_t)(cur + delta);
}
ANJSON__INLINE int anjson__long_key_eq(uint64_t h, const uint8_t *key, size_t klen) {
    uint64_t fn = h & ~(uint64_t)15u;
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)fn);
    uint64_t kp = (uint64_t)(uintptr_t)anjson__key_ptr(fn, w0);
    size_t sklen = (size_t)(w0 >> 36);
    if (sklen != klen || !kp) return 0;
    if (klen == 0) return 1;
    if (!key) return 0;
    return anjson__bytes_eq((const uint8_t *)(uintptr_t)kp, key, klen);
}
ANJSON__INLINE int anjson__key_mid_eq(uint64_t h, const uint8_t *key, size_t klen) {
    uint64_t fn = anjson__core((anjson_val)(uintptr_t)h);
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)fn);
    const uint8_t *kp = anjson__key_ptr(fn, w0);
    if (!kp) return 0;
    return anjson__eq_bytes16(kp + 8, key + 8, klen - 16);
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static anjson_val anjson__obj_getn_long(anjson_val obj, const uint8_t *key, size_t klen) {
    if (klen > 0xfffeu) return (anjson_obj_getn)(obj, key, klen);
    uint64_t uv = (uint64_t)(uintptr_t)obj;
    uint64_t fnp = uv & ~(uint64_t)15u;
    uint64_t tbl = uv + (uint64_t)anjson__ld32((const void *)(uintptr_t)(uv - 3u));
    uint64_t f0, f1;
    memcpy(&f0, key, 8);
    memcpy(&f1, key + klen - 8, 8);
    uint64_t eb = tbl + (anjson__obj_slot(fnp, klen, key) << 6);
    uint64_t tag = (fnp | 15u) | ((uint64_t)klen << 48);
    uint64_t d0 = (anjson__ld64((const void *)(uintptr_t)eb) ^ tag) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 8)) ^ f0) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 16)) ^ f1);
    if (d0 == 0) {
        uint64_t h0 = anjson__ld64((const void *)(uintptr_t)(eb + 24));
        if (anjson__key_mid_eq(h0, key, klen)) return (anjson_val)(uintptr_t)h0;
    }
    uint64_t d1 = (anjson__ld64((const void *)(uintptr_t)(eb + 32)) ^ tag) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 40)) ^ f0) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 48)) ^ f1);
    if (d1 == 0) {
        uint64_t h1 = anjson__ld64((const void *)(uintptr_t)(eb + 56));
        if (anjson__key_mid_eq(h1, key, klen)) return (anjson_val)(uintptr_t)h1;
    }
    return (anjson_obj_getn)(obj, key, klen);
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static anjson_val anjson__obj_getn_slow(anjson_val obj, const uint8_t *key, size_t klen) {
    uint64_t uv = (uint64_t)(uintptr_t)obj;
    uint64_t fnp = uv & ~(uint64_t)15u;
    uint64_t tbl = uv + (uint64_t)anjson__ld32((const void *)(uintptr_t)(uv - 3u));
    uint64_t f0 = 0, f1 = 0;
    int shortk;
    if (klen <= 8) {
        if (klen >= 4) {
            uint32_t p, q;
            memcpy(&p, key, 4);
            memcpy(&q, key + klen - 4, 4);
            f0 = (uint64_t)p | ((uint64_t)q << 32);
        } else if (klen == 3) {
            uint16_t w;
            memcpy(&w, key, 2);
            f0 = (uint64_t)w | ((uint64_t)key[2] << 16);
        } else if (klen == 2) {
            uint16_t w;
            memcpy(&w, key, 2);
            f0 = (uint64_t)w;
        } else if (klen == 1) {
            f0 = (uint64_t)key[0];
        }
        shortk = 1;
    } else if (klen <= 16) {
        memcpy(&f0, key, 8);
        memcpy(&f1, key + klen - 8, 8);
        shortk = 0;
    } else {
        return anjson__obj_getn_long(obj, key, klen);
    }
    uint64_t tag = shortk ? (fnp | (uint64_t)klen)
                          : ((fnp | 15u) | ((uint64_t)klen << 48));
    uint64_t eb = tbl + (anjson__obj_slot(fnp, klen, key) << 6);
    uint64_t d0 = (anjson__ld64((const void *)(uintptr_t)eb) ^ tag) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 8)) ^ f0) |
                  (shortk ? 0 : (anjson__ld64((const void *)(uintptr_t)(eb + 16)) ^ f1));
    uint64_t h0 = anjson__ld64((const void *)(uintptr_t)(eb + 24));
    if (d0 == 0) return (anjson_val)(uintptr_t)h0;
    uint64_t d1 = (anjson__ld64((const void *)(uintptr_t)(eb + 32)) ^ tag) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 40)) ^ f0) |
                  (shortk ? 0 : (anjson__ld64((const void *)(uintptr_t)(eb + 48)) ^ f1));
    uint64_t h1 = anjson__ld64((const void *)(uintptr_t)(eb + 56));
    if (d1 == 0) return (anjson_val)(uintptr_t)h1;
    return (anjson_obj_getn)(obj, key, klen);
}
ANJSON__INLINE anjson_val anjson__obj_getn(anjson_val obj, const uint8_t *key, size_t klen) {
    uintptr_t uv = (uintptr_t)obj;
    if (((uv - 7u) & 7u) != 0u) return NULL;
    if (!key && klen != 0) return NULL;
    uint64_t fnp = uv & ~(uint64_t)15u;
    if (klen <= 8) {
        uint64_t tbl = uv + (uint64_t)anjson__ld32((const void *)(uintptr_t)(uv - 3u));
        uint64_t f0 = 0;
        if (klen >= 4) {
            uint32_t p, q;
            memcpy(&p, key, 4);
            memcpy(&q, key + klen - 4, 4);
            f0 = (uint64_t)p | ((uint64_t)q << 32);
        } else if (klen == 3) {
            uint16_t w;
            memcpy(&w, key, 2);
            f0 = (uint64_t)w | ((uint64_t)key[2] << 16);
        } else if (klen == 2) {
            uint16_t w;
            memcpy(&w, key, 2);
            f0 = (uint64_t)w;
        } else if (klen == 1) {
            f0 = (uint64_t)key[0];
        }
        uint64_t eb = tbl + (anjson__obj_slot(fnp, klen, key) << 6);
        uint64_t tag = fnp | (uint64_t)klen;
        uint64_t d0 = (anjson__ld64((const void *)(uintptr_t)eb) ^ tag) |
                      (anjson__ld64((const void *)(uintptr_t)(eb + 8)) ^ f0);
        if (d0 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 24));
        uint64_t d1 = (anjson__ld64((const void *)(uintptr_t)(eb + 32)) ^ tag) |
                      (anjson__ld64((const void *)(uintptr_t)(eb + 40)) ^ f0);
        if (d1 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 56));
        return anjson__obj_getn_slow(obj, key, klen);
    }
    if (klen > 16) {
        if (klen > 0xffffffffu) return NULL;
        return anjson__obj_getn_long(obj, key, klen);
    }
    uint64_t tbl = uv + (uint64_t)anjson__ld32((const void *)(uintptr_t)(uv - 3u));
    uint64_t f0, f1;
    memcpy(&f0, key, 8);
    memcpy(&f1, key + klen - 8, 8);
    uint64_t eb = tbl + (anjson__obj_slot(fnp, klen, key) << 6);
    uint64_t tag = uv | ((uint64_t)klen << 48);
    uint64_t d0 = (anjson__ld64((const void *)(uintptr_t)eb) ^ tag) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 8)) ^ f0) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 16)) ^ f1);
    if (d0 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 24));
    uint64_t d1 = (anjson__ld64((const void *)(uintptr_t)(eb + 32)) ^ tag) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 40)) ^ f0) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 48)) ^ f1);
    if (d1 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 56));
    return anjson__obj_getn_slow(obj, key, klen);
}
ANJSON__INLINE anjson_val anjson__obj_get(anjson_val obj, const char *key) {
    if (!obj || !key) return NULL;
    return anjson__obj_getn(obj, (const uint8_t *)key, strlen(key));
}
#if defined(__GNUC__) || defined(__clang__)
static __attribute__((noinline)) anjson_val anjson__arr_get_slow(
        anjson_val arr, size_t idx, uint64_t fn, uint64_t w1) {
    if (idx >= (size_t)(uint32_t)w1) return NULL;
    uint64_t child = fn + 32u;
    if (idx <= 3) {
        for (size_t i = 0; i < idx; i++) {
            uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
            if ((w0 & 6u) == 6u) child += anjson__delta32(w0);
            else child += 16u;
        }
        uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
        return (anjson_val)(uintptr_t)(child | (w0 & 15u));
    }
    uint64_t tbl = fn + 15u + (w1 >> 32);
    uint64_t eb = tbl + (anjson__arr_slot(fn, idx) << 6);
    uint64_t d0 = (anjson__ld64((const void *)(uintptr_t)eb) ^ fn) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 8)) ^ (uint64_t)idx);
    if (d0 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 24));
    uint64_t d1 = (anjson__ld64((const void *)(uintptr_t)(eb + 32)) ^ fn) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 40)) ^ (uint64_t)idx);
    if (d1 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 56));
    return (anjson_arr_get)(arr, idx);
}
#else
ANJSON__INLINE anjson_val anjson__arr_get_slow(
        anjson_val arr, size_t idx, uint64_t fn, uint64_t w1) {
    if (idx >= (size_t)(uint32_t)w1) return NULL;
    uint64_t child = fn + 32u;
    if (idx <= 3) {
        for (size_t i = 0; i < idx; i++) {
            uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
            if ((w0 & 6u) == 6u) child += anjson__delta32(w0);
            else child += 16u;
        }
        uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
        return (anjson_val)(uintptr_t)(child | (w0 & 15u));
    }
    uint64_t tbl = fn + 15u + (w1 >> 32);
    uint64_t eb = tbl + (anjson__arr_slot(fn, idx) << 6);
    uint64_t d0 = (anjson__ld64((const void *)(uintptr_t)eb) ^ fn) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 8)) ^ (uint64_t)idx);
    if (d0 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 24));
    uint64_t d1 = (anjson__ld64((const void *)(uintptr_t)(eb + 32)) ^ fn) |
                  (anjson__ld64((const void *)(uintptr_t)(eb + 40)) ^ (uint64_t)idx);
    if (d1 == 0) return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(eb + 56));
    return (anjson_arr_get)(arr, idx);
}
#endif
ANJSON__INLINE anjson_val anjson__arr_get(anjson_val arr, size_t idx) {
    uintptr_t uv = (uintptr_t)arr;
    if (((uv - 6u) & 7u) != 0u) return NULL;
    if (idx != 0) {
        if (idx > 3) {
            uint64_t fn = uv - 14u;
            return anjson__arr_get_slow(arr, idx, fn,
                anjson__ld64((const void *)(uintptr_t)(fn + 8)));
        }
        if ((uint64_t)anjson__ld32((const void *)(uintptr_t)(uv - 6u)) <= idx)
            return NULL;
        uint64_t child = uv + 18u;
        for (size_t i = 0; i < idx; i++) {
            uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
            child += ((w0 & 6u) == 6u) ? (uint64_t)anjson__delta32(w0) : 16u;
        }
        uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
        return (anjson_val)(uintptr_t)(child | (w0 & 15u));
    }
    return (anjson_val)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(uv + 10u));
}
ANJSON__INLINE anjson_val anjson__arr_get_first(anjson_val arr) {
    return anjson__arr_get(arr, 0);
}
ANJSON__INLINE anjson_val anjson__arr_get_last(anjson_val arr) {
    int64_t n = anjson__arr_len(arr);
    if (n <= 0) return NULL;
    return anjson__arr_get(arr, (size_t)(n - 1));
}

/* Iterator state: _state[0] current FN, _state[1] remaining, _state[2] last FN. */
ANJSON__INLINE bool anjson__obj_iter_init(anjson_val obj, anjson_obj_iter *iter) {
    if (!iter) return false;
    if (anjson__tag(obj) != 7u) {
        iter->_state[0] = 0; iter->_state[1] = 0; iter->_state[2] = 0;
        return false;
    }
    uintptr_t uv = (uintptr_t)obj;
    uint64_t cnt = (uint32_t)anjson__ld32((const void *)(uintptr_t)(uv - 7u));
    iter->_state[0] = uv + 17u;
    iter->_state[1] = cnt;
    iter->_state[2] = 0;
    return true;
}
ANJSON__INLINE bool anjson__obj_iter_has_next(const anjson_obj_iter *iter) {
    return iter && iter->_state[1] > 0;
}
ANJSON__INLINE int64_t anjson__obj_iter_next_kv(anjson_obj_iter *iter, anjson_kv *out) {
    if (!iter || !out) return -1;
    uint64_t rem = iter->_state[1];
    if (rem == 0) return 0;
    uint64_t cur = iter->_state[0];
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kind = (uint32_t)(w0 & 7u);
    const uint8_t *kp = anjson__key_ptr(cur, w0);
    iter->_state[0] = anjson__next_obj(cur, w0);
    size_t klen = (size_t)(w0 >> 36);
    iter->_state[1] = rem - 1;
    iter->_state[2] = cur;
    out->key = kp;
    out->key_len = klen;
    out->val = (anjson_val)(uintptr_t)(cur | (w0 & 15u));
    out->val_type = kind;
    out->_reserved = 0;
    return 1;
}
ANJSON__INLINE anjson_val anjson__obj_iter_next(anjson_obj_iter *iter) {
    if (!iter || iter->_state[1] == 0) return NULL;
    uint64_t cur = iter->_state[0];
    uint64_t w0 = anjson__w0(cur);
    iter->_state[0] = anjson__next_obj(cur, w0);
    iter->_state[1] -= 1;
    iter->_state[2] = cur;
    return (anjson_val)(uintptr_t)(cur | (w0 & 15u));
}
ANJSON__INLINE const uint8_t *anjson__obj_iter_key(const anjson_obj_iter *iter,
                                                   size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!iter) return NULL;
    uint64_t cur = iter->_state[2];
    if (!cur) return NULL;
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    const uint8_t *kp = anjson__key_ptr(cur, w0);
    size_t klen = (size_t)(w0 >> 36);
    if (out_len) *out_len = klen;
    return kp;
}
ANJSON__INLINE void anjson__obj_iter_free(anjson_obj_iter *iter) {
    (void)iter;
}

ANJSON__INLINE bool anjson__arr_iter_init(anjson_val arr, anjson_arr_iter *iter) {
    if (!iter) return false;
    if (anjson__tag(arr) != 6u) {
        iter->_state[0] = 0; iter->_state[1] = 0;
        return false;
    }
    uintptr_t uv = (uintptr_t)arr;
    uint64_t cnt = (uint32_t)anjson__ld32((const void *)(uintptr_t)(uv - 6u));
    iter->_state[0] = uv + 18u;
    iter->_state[1] = cnt;
    return true;
}
ANJSON__INLINE bool anjson__arr_iter_has_next(const anjson_arr_iter *iter) {
    return iter && iter->_state[1] > 0;
}
ANJSON__INLINE anjson_val anjson__arr_iter_next_info(anjson_arr_iter *iter,
                                                    uint32_t *out_type) {
    if (!iter) {
        if (out_type) *out_type = 0;
        return NULL;
    }
    uint64_t rem = iter->_state[1];
    if (rem == 0) {
        if (out_type) *out_type = 0;
        return NULL;
    }
    uint64_t cur = iter->_state[0];
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kind = (uint32_t)(w0 & 7u);
    if (out_type) *out_type = kind;
    iter->_state[0] = anjson__next_arr(cur, w0);
    iter->_state[1] = rem - 1;
    return (anjson_val)(uintptr_t)(cur | (w0 & 15u));
}
ANJSON__INLINE anjson_val anjson__arr_iter_next(anjson_arr_iter *iter) {
    return anjson__arr_iter_next_info(iter, NULL);
}
ANJSON__INLINE void anjson__arr_iter_free(anjson_arr_iter *iter) {
    (void)iter;
}

ANJSON__INLINE bool anjson__obj_iter_init_unchecked(anjson_val obj, anjson_obj_iter *iter) {
    uintptr_t uv = (uintptr_t)obj;
    uint64_t cnt = (uint32_t)anjson__ld32((const void *)(uintptr_t)(uv - 7u));
    iter->_state[0] = uv + 17u;
    iter->_state[1] = cnt;
    iter->_state[2] = 0;
    return true;
}
ANJSON__INLINE bool anjson__arr_iter_init_unchecked(anjson_val arr, anjson_arr_iter *iter) {
    uintptr_t uv = (uintptr_t)arr;
    uint64_t cnt = (uint32_t)anjson__ld32((const void *)(uintptr_t)(uv - 6u));
    iter->_state[0] = uv + 18u;
    iter->_state[1] = cnt;
    return true;
}

#define anjson_doc_root(doc) anjson__doc_root(doc)
#define anjson_val_type(val) anjson__val_type(val)
#define anjson_val_is_empty_container(val) anjson__val_is_empty_container(val)
#define anjson_val_is_null(val) anjson__val_is_null(val)
#define anjson_obj_len(obj) anjson__obj_len(obj)
#define anjson_arr_len(arr) anjson__arr_len(arr)
#define anjson_str_len(val) anjson__str_len(val)
#define anjson_str_data(val, out_len) anjson__str_data(val, out_len)
#define anjson_obj_get(obj, key) anjson__obj_get(obj, key)
#define anjson_obj_getn(obj, key, key_len) anjson__obj_getn(obj, key, key_len)
#define anjson_arr_get(arr, idx) anjson__arr_get(arr, idx)
#define anjson_arr_get_first(arr) anjson__arr_get_first(arr)
#define anjson_arr_get_last(arr) anjson__arr_get_last(arr)
#define anjson_val_raw(val, fallback) anjson__val_raw(val, fallback)
#define anjson_val_i64(val, fallback) anjson__val_i64(val, fallback)
#define anjson_val_u64(val, fallback) anjson__val_u64(val, fallback)
#define anjson_val_f64(val, fallback) anjson__val_f64(val, fallback)
#define anjson_val_bool(val, fallback) anjson__val_bool(val, fallback)
#define anjson_obj_iter_init(obj, iter) anjson__obj_iter_init(obj, iter)
#define anjson_obj_iter_has_next(iter) anjson__obj_iter_has_next(iter)
#define anjson_obj_iter_next(iter) anjson__obj_iter_next(iter)
#define anjson_obj_iter_key(iter, out_len) anjson__obj_iter_key(iter, out_len)
#define anjson_obj_iter_next_kv(iter, out) anjson__obj_iter_next_kv(iter, out)
#define anjson_obj_iter_free(iter) anjson__obj_iter_free(iter)
#define anjson_arr_iter_init(arr, iter) anjson__arr_iter_init(arr, iter)
#define anjson_arr_iter_has_next(iter) anjson__arr_iter_has_next(iter)
#define anjson_arr_iter_next(iter) anjson__arr_iter_next(iter)
#define anjson_arr_iter_next_info(iter, out_type) anjson__arr_iter_next_info(iter, out_type)
#define anjson_arr_iter_free(iter) anjson__arr_iter_free(iter)
#define anjson_obj_iter_init_unchecked(obj, iter) anjson__obj_iter_init_unchecked(obj, iter)
#define anjson_arr_iter_init_unchecked(arr, iter) anjson__arr_iter_init_unchecked(arr, iter)

#endif /* ANJSON_NO_FAST_INLINE */

#ifdef __cplusplus
}
#endif

#endif /* ANJSON_H */
