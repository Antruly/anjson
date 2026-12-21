#ifndef ANJSON_H
#define ANJSON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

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
    ANJSON_TYPE_OBJECT = 7
} anjson_type_code;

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
/* Proxy record (16 bytes): [0] side-record pointer, [8] tagged node
 * address/kind. Side record (64 bytes): [0] string data pointer or key fp0,
 * [8] string length or key fp1, [16] escaped key cache, [24] cached
 * child proxy, [32] cached key length / index+1, [40] real f64 bits,
 * [48] real cached flag, [56] carrier base. */
ANJSON__INLINE uint64_t anjson__core(anjson_val v) {
    return ((uint64_t)(uintptr_t)v) & ~(uint64_t)15u;
}
ANJSON__INLINE uint64_t anjson__tagged(anjson_val v) {
    return anjson__ld64((const void *)(uintptr_t)(anjson__core(v) + 8));
}
ANJSON__INLINE uint64_t anjson__node(anjson_val v) {
    return anjson__tagged(v) & 0x0000FFFFFFFFFFF0ull;
}
ANJSON__INLINE uint64_t anjson__count_tagged(uint64_t tagged) {
    uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
    return anjson__ld32((const void *)(uintptr_t)(node + 12));
}
ANJSON__INLINE bool anjson__val_is_empty_container(anjson_val v) {
    if (!v) return false;
    uint64_t pv = anjson__core(v);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    uint32_t kind = (uint32_t)(sw & 7u);
    if (kind < 6u) return false;
    uint64_t tw = anjson__ld64((const void *)(uintptr_t)(pv + 8));
    uint64_t hi = tw >> 48;
    if (hi != 0) return hi == 1;
    uint64_t node = tw & 0x0000FFFFFFFFFFF0ull;
    return anjson__ld32((const void *)(uintptr_t)(node + 12)) == 0;
}
ANJSON__INLINE uint32_t anjson__tag(anjson_val v) {
    uint64_t low = (uint64_t)(uintptr_t)v & 7u;
    if (low != 0) return (uint32_t)low;
    return (uint32_t)(anjson__ld64((const void *)(uintptr_t)anjson__core(v)) & 7u);
}
ANJSON__INLINE uint64_t anjson__side(anjson_val v) {
    uint64_t p = anjson__core(v);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)p);
    uint32_t kd = (uint32_t)(sw & 7u);
    if (kd == 6u || kd == 7u) {
        uint64_t tbl = sw & ~(uint64_t)63u;
        uint64_t pd = anjson__ld64((const void *)(uintptr_t)(tbl + 8200));
        uint64_t sd = anjson__ld64((const void *)(uintptr_t)(tbl + 8224));
        return sd + ((p - pd) << 2);
    }
    return sw & ~(uint64_t)63u;
}
ANJSON__INLINE uint64_t anjson__next_node(uint64_t nbase, uint64_t cur) {
    uint32_t kf = anjson__ld32((const void *)(uintptr_t)cur);
    uint32_t kind = kf & 7u;
    if (kind == 6u || kind == 7u)
        return nbase + ((uint64_t)anjson__ld32((const void *)(uintptr_t)(cur + 8)) << 4);
    return cur + 16;
}
ANJSON__INLINE uint64_t anjson__proxy_from_node(uint64_t pd, uint64_t nbase,
                                                uint64_t node) {
    return pd + (node - nbase);
}
ANJSON__INLINE uint64_t anjson__proxy_from_idx(uint64_t pd, uint64_t idx) {
    return pd + (idx << 4);
}

ANJSON__INLINE uint32_t anjson__val_type(anjson_val v) {
    if (!v) return 0;
    return anjson__tag(v);
}
ANJSON__INLINE bool anjson__val_is_null(anjson_val v) {
    return anjson__val_type(v) == 1;
}
ANJSON__INLINE int64_t anjson__obj_len(anjson_val obj) {
    if (!obj) return -1;
    if (anjson__tag(obj) != 7u) return -1;
    return (int64_t)anjson__count_tagged(anjson__tagged(obj));
}
ANJSON__INLINE int64_t anjson__arr_len(anjson_val arr) {
    if (!arr) return -1;
    if (anjson__tag(arr) != 6u) return -1;
    return (int64_t)anjson__count_tagged(anjson__tagged(arr));
}
ANJSON__INLINE int64_t anjson__str_len(anjson_val val) {
    if (!val) return -1;
    uint64_t pv = anjson__core(val);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    if ((sw & 7u) != 5u) return -1;
    if (sw & 16u)
        return (int64_t)(anjson__ld64((const void *)(uintptr_t)(pv + 8)) >> 48);
    uint64_t side = sw & ~(uint64_t)63u;
    return (int64_t)anjson__ld64((const void *)(uintptr_t)(side + 8));
}
ANJSON__INLINE const uint8_t *anjson__str_data(anjson_val val, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!val) return NULL;
    uint64_t pv = anjson__core(val);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    if ((sw & 7u) != 5u) return NULL;
    if (sw & 16u) {
        uint64_t pk = anjson__ld64((const void *)(uintptr_t)(pv + 8));
        if (out_len) *out_len = (size_t)(pk >> 48);
        return (const uint8_t *)(uintptr_t)(pk & 0x0000FFFFFFFFFFFFull);
    }
    uint64_t side = sw & ~(uint64_t)63u;
    uint64_t p = anjson__ld64((const void *)(uintptr_t)side);
    if (p != 0) {
        if (out_len) *out_len = (size_t)anjson__ld64((const void *)(uintptr_t)(side + 8));
        return (const uint8_t *)(uintptr_t)p;
    }
    return (anjson_str_data)(val, out_len);
}

ANJSON__INLINE uint64_t anjson__val_raw(anjson_val val, uint64_t fallback) {
    if (!val) return fallback;
    uint64_t tagged = anjson__tagged(val);
    uint32_t kind = anjson__tag(val);
    if (kind == 3u) {
        uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
        return anjson__ld64((const void *)(uintptr_t)(node + 8));
    }
    if (kind == 4u) {
        uint64_t side = anjson__side(val);
        if (side != 0 && anjson__ld64((const void *)(uintptr_t)(side + 48)) != 0)
            return anjson__ld64((const void *)(uintptr_t)(side + 40));
        return (anjson_val_raw)(val, fallback);
    }
    if (kind == 2u) {
        uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
        return (uint64_t)anjson__ld32((const void *)(uintptr_t)(node + 8));
    }
    if (kind == 1u) return 0;
    return fallback;
}
ANJSON__INLINE int64_t anjson__val_i64(anjson_val val, int64_t fallback) {
    if (!val) return fallback;
    uint64_t tagged = anjson__tagged(val);
    if (anjson__tag(val) != 3u) return fallback;
    uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
    uint32_t kf = anjson__ld32((const void *)(uintptr_t)node);
    uint64_t bits = anjson__ld64((const void *)(uintptr_t)(node + 8));
    if ((kf & 48u) != 0) return (int64_t)bits;
    if (bits <= (uint64_t)INT64_MAX) return (int64_t)bits;
    return fallback;
}
ANJSON__INLINE uint64_t anjson__val_u64(anjson_val val, uint64_t fallback) {
    if (!val) return fallback;
    uint64_t tagged = anjson__tagged(val);
    if (anjson__tag(val) != 3u) return fallback;
    uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
    uint32_t kf = anjson__ld32((const void *)(uintptr_t)node);
    if ((kf & 48u) != 0) return fallback;
    return anjson__ld64((const void *)(uintptr_t)(node + 8));
}
ANJSON__INLINE bool anjson__val_bool(anjson_val val, bool fallback) {
    if (!val) return fallback;
    uint64_t tagged = anjson__tagged(val);
    if (anjson__tag(val) != 2u) return fallback;
    uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
    return anjson__ld32((const void *)(uintptr_t)(node + 8)) != 0;
}
ANJSON__INLINE double anjson__val_f64(anjson_val val, double fallback) {
    if (!val) return fallback;
    uint32_t kind = anjson__tag(val);
    if (kind == 4u) {
        uint64_t side = anjson__side(val);
        if (side != 0 && anjson__ld64((const void *)(uintptr_t)(side + 48)) != 0) {
            double d;
            memcpy(&d, (const void *)(uintptr_t)(side + 40), sizeof(d));
            return d;
        }
        return (anjson_val_f64)(val, fallback);
    }
    if (kind == 3u) return (anjson_val_f64)(val, fallback);
    return fallback;
}

/* Injective fingerprint for a key of length n <= 16: x covers the first
 * bytes, y the last bytes, using only fixed-size loads within [0, n). */
ANJSON__INLINE void anjson__key_fp2(const uint8_t *k, size_t n,
                                    uint64_t *out_x, uint64_t *out_y) {
    uint64_t x = 0, y = 0;
    if (n >= 8) {
        memcpy(&x, k, 8);
        if (n > 8) memcpy(&y, k + n - 8, 8);
    } else if (n >= 4) {
        uint32_t p, q;
        memcpy(&p, k, 4);
        memcpy(&q, k + n - 4, 4);
        x = (uint64_t)p | ((uint64_t)q << 32);
    } else {
        for (size_t i = 0; i < n; i++) x |= (uint64_t)k[i] << (i * 8);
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
ANJSON__INLINE size_t anjson__child_key_len(uint64_t inaddr, uint32_t kf,
                                            uint32_t koff) {
    if (koff & 0x80000000u) return 0;
    if ((kf & 64u) != 0) return (size_t)(kf >> 8);
    const uint8_t *kp = (const uint8_t *)(uintptr_t)(inaddr + koff);
    size_t kl = 0;
    while (kp[kl] != 0x22u) kl++;
    return kl;
}
ANJSON__INLINE int anjson__key_match(uint64_t inaddr, uint64_t child,
                                     const uint8_t *key, size_t klen, int *ok) {
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
    uint32_t kf = (uint32_t)w0;
    uint32_t koff = (uint32_t)(w0 >> 32);
    if ((koff & 0x80000000u) == 0) {
        *ok = 1;
        size_t kl = anjson__child_key_len(inaddr, kf, koff);
        if (kl != klen) return 0;
        if (kl == 0) return 1;
        if (!key) return 0;
        return anjson__bytes_eq((const uint8_t *)(uintptr_t)(inaddr + koff), key, kl);
    }
    *ok = 0;
    return 0;
}
ANJSON__INLINE int anjson__verify_cached(uint64_t inaddr, uint64_t child,
                                         const uint8_t *key, size_t klen) {
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)child);
    uint32_t kf = (uint32_t)w0;
    uint32_t koff = (uint32_t)(w0 >> 32);
    if (koff & 0x80000000u) return -1;
    if (kf & 64u) {
        if ((size_t)(kf >> 8) != klen) return 0;
    } else {
        const uint8_t *kp = (const uint8_t *)(uintptr_t)(inaddr + koff);
        if (kp[klen] != 0x22u) return 0;
    }
    if (klen == 0) return 1;
    if (!key) return 0;
    return anjson__bytes_eq((const uint8_t *)(uintptr_t)(inaddr + koff), key, klen);
}

ANJSON__INLINE uint64_t anjson__obj_cache_slot(uint64_t parent, size_t klen,
                                               uint64_t f0, uint64_t f1) {
    uint64_t h = (f0 * 0x9e3779b97f4a7c15ULL) ^
                 (f1 * 0xbf58476d1ce4e5b9ULL) ^
                 ((uint64_t)klen * 0x94d049bb133111ebULL) ^
                 ((parent >> 4) * 0xd6e8feb86659fd93ULL);
    return ((h >> 56) ^ (h >> 40) ^ (h >> 24) ^ (h >> 8)) & 255u;
}
ANJSON__INLINE anjson_val anjson__obj_getn(anjson_val obj, const uint8_t *key, size_t klen) {
    if (!obj || (!key && klen != 0) || klen > 0xffffffffu) return NULL;
    uint64_t pv = anjson__core(obj);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    if ((sw & 7u) != 7u) return NULL;
    uint64_t tbl = sw & ~(uint64_t)63u;
    uint64_t f0 = 0, f1 = 0;
    if (klen <= 16) {
        anjson__key_fp2(key, klen, &f0, &f1);
        uint64_t slot = anjson__obj_cache_slot(pv, klen, f0, f1);
        uint64_t eb = tbl + (slot << 5);
        uint64_t pw = anjson__ld64((const void *)(uintptr_t)eb);
        uint64_t cw = anjson__ld64((const void *)(uintptr_t)(eb + 8));
        if (pw == (pv | (klen & 15)) &&
            (cw & 8u) == ((klen & 16) ? 8u : 0u) &&
            anjson__ld64((const void *)(uintptr_t)(eb + 16)) == f0 &&
            (klen <= 8 || anjson__ld64((const void *)(uintptr_t)(eb + 24)) == f1) &&
            (cw & ~(uint64_t)15u) != 0)
            return (anjson_val)(uintptr_t)cw;
    } else {
        uint64_t side = anjson__side(obj);
        uint64_t cached_p = anjson__ld64((const void *)(uintptr_t)(side + 24));
        if (cached_p != 0 && anjson__ld64((const void *)(uintptr_t)(side + 32)) == (uint64_t)klen) {
            uint64_t base = anjson__ld64((const void *)(uintptr_t)(tbl + 8216));
            uint64_t inaddr = anjson__ld64((const void *)(uintptr_t)(base + 24));
            uint64_t cnode = anjson__ld64((const void *)(uintptr_t)(side + 48));
            int vr = anjson__verify_cached(inaddr, cnode, key, klen);
            if (vr > 0) return (anjson_val)(uintptr_t)cached_p;
            if (vr < 0) return (anjson_obj_getn)(obj, key, klen);
        }
    }
    uint64_t base = anjson__ld64((const void *)(uintptr_t)(tbl + 8216));
    uint64_t tagged = anjson__ld64((const void *)(uintptr_t)(pv + 8));
    uint64_t node = tagged & 0x0000FFFFFFFFFFF0ull;
    uint64_t cnt = anjson__count_tagged(tagged);
    if (cnt == 0) return NULL;
    uint64_t data = anjson__ld64((const void *)(uintptr_t)(base + 16));
    uint64_t pd = anjson__ld64((const void *)(uintptr_t)(base + 32));
    if (data == 0 || pd == 0) return (anjson_obj_getn)(obj, key, klen);
    uint64_t nbase = data + 48;
    uint64_t inaddr = anjson__ld64((const void *)(uintptr_t)(base + 24));
    uint64_t child = node + 16;
    for (uint32_t i = 0; i < cnt; i++) {
        int ok = 0;
        if (anjson__key_match(inaddr, child, key, klen, &ok)) {
            uint64_t p = anjson__proxy_from_node(pd, nbase, child);
            uint32_t kind = anjson__ld32((const void *)(uintptr_t)child) & 7u;
            uint64_t ptag = p | kind;
            if (klen <= 16) {
                uint64_t slot = anjson__obj_cache_slot(pv, klen, f0, f1);
                uint64_t eb = tbl + (slot << 5);
                anjson__st64((void *)(uintptr_t)eb, pv | (klen & 15));
                anjson__st64((void *)(uintptr_t)(eb + 8),
                             ptag | ((klen & 16) ? 8u : 0u));
                anjson__st64((void *)(uintptr_t)(eb + 16), f0);
                anjson__st64((void *)(uintptr_t)(eb + 24), f1);
            } else {
                uint64_t side = anjson__side(obj);
                anjson__st64((void *)(uintptr_t)(side + 24), ptag);
                anjson__st64((void *)(uintptr_t)(side + 32), (uint64_t)klen);
                anjson__st64((void *)(uintptr_t)(side + 48), child);
            }
            return (anjson_val)(uintptr_t)ptag;
        }
        if (!ok) return (anjson_obj_getn)(obj, key, klen);
        child = anjson__next_node(nbase, child);
    }
    return NULL;
}
ANJSON__INLINE anjson_val anjson__obj_get(anjson_val obj, const char *key) {
    if (!obj || !key) return NULL;
    return anjson__obj_getn(obj, (const uint8_t *)key, strlen(key));
}
ANJSON__INLINE anjson_val anjson__arr_get(anjson_val arr, size_t idx) {
    if (!arr) return NULL;
    uint64_t pv = anjson__core(arr);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    if ((sw & 7u) != 6u) return NULL;
    if (idx == 0) {
        if (sw & 8u) return NULL;
        return (anjson_val)(uintptr_t)(pv + 16);
    }
    uint64_t tbl = sw & ~(uint64_t)63u;
    uint64_t pd = anjson__ld64((const void *)(uintptr_t)(tbl + 8200));
    uint64_t nbase = anjson__ld64((const void *)(uintptr_t)(tbl + 8192));
    uint64_t node = nbase + (pv - pd);
    uint64_t cnt = anjson__ld32((const void *)(uintptr_t)(node + 12));
    if (idx >= (size_t)cnt) return NULL;
    uint64_t sd = anjson__ld64((const void *)(uintptr_t)(tbl + 8224));
    uint64_t side = sd + ((pv - pd) << 2);
    uint64_t cached_p = anjson__ld64((const void *)(uintptr_t)(side + 24));
    if (cached_p != 0 &&
        anjson__ld64((const void *)(uintptr_t)(side + 32)) == (uint64_t)(idx + 1))
        return (anjson_val)(uintptr_t)cached_p;
    uint64_t base = anjson__ld64((const void *)(uintptr_t)(tbl + 8216));
    uint64_t data = anjson__ld64((const void *)(uintptr_t)(base + 16));
    if (data == 0) return (anjson_arr_get)(arr, idx);
    uint64_t child = node + 16;
    for (size_t i = 0; i < idx; i++) child = anjson__next_node(nbase, child);
    uint64_t p = anjson__proxy_from_node(pd, nbase, child);
    anjson__st64((void *)(uintptr_t)(side + 24), p);
    anjson__st64((void *)(uintptr_t)(side + 32), (uint64_t)(idx + 1));
    return (anjson_val)(uintptr_t)p;
}
ANJSON__INLINE anjson_val anjson__arr_get_first(anjson_val arr) {
    return anjson__arr_get(arr, 0);
}
ANJSON__INLINE anjson_val anjson__arr_get_last(anjson_val arr) {
    int64_t n = anjson__arr_len(arr);
    if (n <= 0) return NULL;
    return anjson__arr_get(arr, (size_t)(n - 1));
}

ANJSON__INLINE bool anjson__obj_iter_init(anjson_val obj, anjson_obj_iter *iter) {
    if (!iter) return false;
    uint64_t pv = obj ? anjson__core(obj) : 0;
    uint64_t sw = obj ? anjson__ld64((const void *)(uintptr_t)pv) : 0;
    if ((sw & 7u) != 7u) {
        iter->_state[2] = 0;
        iter->_state[3] = 0;
        return false;
    }
    if (sw & 8u) {
        iter->_state[1] = 0;
        iter->_state[2] = 0;
        iter->_state[3] = 0;
        return true;
    }
    uint64_t tbl = sw & ~(uint64_t)63u;
    uint64_t pd = anjson__ld64((const void *)(uintptr_t)(tbl + 8200));
    uint64_t nbase = anjson__ld64((const void *)(uintptr_t)(tbl + 8192));
    uint64_t node = nbase + (pv - pd);
    uint64_t cnt = anjson__ld32((const void *)(uintptr_t)(node + 12));
    iter->_state[1] = node + 16;
    iter->_state[2] = cnt;
    iter->_state[3] = 0;
    iter->_state[4] = anjson__ld64((const void *)(uintptr_t)(tbl + 8208));
    iter->_state[5] = nbase;
    iter->_state[6] = pd - nbase;
    return true;
}
ANJSON__INLINE bool anjson__obj_iter_has_next(const anjson_obj_iter *iter) {
    return iter && iter->_state[2] > 0;
}
ANJSON__INLINE anjson_val anjson__obj_iter_next(anjson_obj_iter *iter) {
    if (!iter) return NULL;
    uint64_t rem = iter->_state[2];
    if (rem == 0) return NULL;
    uint64_t cur = iter->_state[1];
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kind = (uint32_t)(w0 & 7u);
    uint64_t nxt;
    if ((kind & 6u) == 6u) {
        nxt = iter->_state[5] + ((uint64_t)anjson__ld32((const void *)(uintptr_t)(cur + 8)) << 4);
        kind |= (uint32_t)(w0 & 8u);
    } else {
        nxt = cur + 16;
    }
    iter->_state[1] = nxt;
    iter->_state[2] = rem - 1;
    iter->_state[3] = cur;
    return (anjson_val)(uintptr_t)((cur + iter->_state[6]) | kind);
}
ANJSON__INLINE const uint8_t *anjson__obj_iter_key(const anjson_obj_iter *iter,
                                                  size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!iter) return NULL;
    uint64_t cur = iter->_state[3];
    if (cur == 0) return NULL;
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kf = (uint32_t)w0;
    uint32_t koff = (uint32_t)(w0 >> 32);
    if (out_len) *out_len = (size_t)(kf >> 8);
    if ((koff & 0x80000000u) == 0)
        return (const uint8_t *)(uintptr_t)(iter->_state[4] + koff);
    anjson_val ep = (anjson_val)(uintptr_t)(cur + iter->_state[6]);
    uint64_t es = anjson__side(ep);
    return (const uint8_t *)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(es + 16));
}
ANJSON__INLINE int64_t anjson__obj_iter_next_kv(anjson_obj_iter *iter, anjson_kv *out) {
    if (!iter || !out) return -1;
    uint64_t rem = iter->_state[2];
    if (rem == 0) return 0;
    uint64_t cur = iter->_state[1];
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kf = (uint32_t)w0;
    uint32_t koff = (uint32_t)(w0 >> 32);
    uint32_t kind = kf & 7u;
    uint32_t tagkind = kind;
    uint64_t nxt;
    if ((kind & 6u) == 6u) {
        nxt = iter->_state[5] + ((uint64_t)anjson__ld32((const void *)(uintptr_t)(cur + 8)) << 4);
        tagkind |= (uint32_t)(w0 & 8u);
    } else {
        nxt = cur + 16;
    }
    iter->_state[1] = nxt;
    iter->_state[2] = rem - 1;
    iter->_state[3] = cur;
    const uint8_t *kp;
    size_t kl = (size_t)(kf >> 8);
    if ((koff & 0x80000000u) == 0) {
        kp = (const uint8_t *)(uintptr_t)(iter->_state[4] + koff);
    } else {
        anjson_val ep = (anjson_val)(uintptr_t)(cur + iter->_state[6]);
        uint64_t es = anjson__side(ep);
        kp = (const uint8_t *)(uintptr_t)anjson__ld64((const void *)(uintptr_t)(es + 16));
    }
    out->key = kp;
    out->key_len = kl;
    out->val = (anjson_val)(uintptr_t)((cur + iter->_state[6]) | tagkind);
    out->val_type = kind;
    out->_reserved = 0;
    return 1;
}
ANJSON__INLINE void anjson__obj_iter_free(anjson_obj_iter *iter) {
    (void)iter;
}

ANJSON__INLINE bool anjson__arr_iter_init(anjson_val arr, anjson_arr_iter *iter) {
    if (!iter) return false;
    uint64_t pv = arr ? anjson__core(arr) : 0;
    uint64_t sw = arr ? anjson__ld64((const void *)(uintptr_t)pv) : 0;
    if ((sw & 7u) != 6u) {
        iter->_state[2] = 0;
        return false;
    }
    if (sw & 8u) {
        iter->_state[1] = 0;
        iter->_state[2] = 0;
        return true;
    }
    uint64_t tbl = sw & ~(uint64_t)63u;
    uint64_t pd = anjson__ld64((const void *)(uintptr_t)(tbl + 8200));
    uint64_t nbase = anjson__ld64((const void *)(uintptr_t)(tbl + 8192));
    uint64_t node = nbase + (pv - pd);
    uint64_t cnt = anjson__ld32((const void *)(uintptr_t)(node + 12));
    iter->_state[1] = node + 16;
    iter->_state[2] = cnt;
    iter->_state[3] = nbase;
    iter->_state[4] = pd - nbase;
    return true;
}
ANJSON__INLINE bool anjson__arr_iter_has_next(const anjson_arr_iter *iter) {
    return iter && iter->_state[2] > 0;
}
ANJSON__INLINE anjson_val anjson__arr_iter_next(anjson_arr_iter *iter) {
    if (!iter) return NULL;
    uint64_t rem = iter->_state[2];
    if (rem == 0) return NULL;
    uint64_t cur = iter->_state[1];
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kind = (uint32_t)(w0 & 7u);
    uint64_t nxt;
    if ((kind & 6u) == 6u) {
        nxt = iter->_state[3] + ((uint64_t)anjson__ld32((const void *)(uintptr_t)(cur + 8)) << 4);
        kind |= (uint32_t)(w0 & 8u);
    } else {
        nxt = cur + 16;
    }
    iter->_state[1] = nxt;
    iter->_state[2] = rem - 1;
    return (anjson_val)(uintptr_t)((cur + iter->_state[4]) | kind);
}
ANJSON__INLINE anjson_val anjson__arr_iter_next_info(anjson_arr_iter *iter,
                                                    uint32_t *out_type) {
    if (!iter) {
        if (out_type) *out_type = 0;
        return NULL;
    }
    uint64_t rem = iter->_state[2];
    if (rem == 0) {
        if (out_type) *out_type = 0;
        return NULL;
    }
    uint64_t cur = iter->_state[1];
    uint64_t w0 = anjson__ld64((const void *)(uintptr_t)cur);
    uint32_t kind = (uint32_t)(w0 & 7u);
    if (out_type) *out_type = kind;
    uint32_t tagkind = kind;
    uint64_t nxt;
    if ((kind & 6u) == 6u) {
        nxt = iter->_state[3] + ((uint64_t)anjson__ld32((const void *)(uintptr_t)(cur + 8)) << 4);
        tagkind |= (uint32_t)(w0 & 8u);
    } else {
        nxt = cur + 16;
    }
    iter->_state[1] = nxt;
    iter->_state[2] = rem - 1;
    return (anjson_val)(uintptr_t)((cur + iter->_state[4]) | tagkind);
}
ANJSON__INLINE void anjson__arr_iter_free(anjson_arr_iter *iter) {
    (void)iter;
}

ANJSON__INLINE bool anjson__obj_iter_init_unchecked(anjson_val obj, anjson_obj_iter *iter) {
    if (((uint64_t)(uintptr_t)obj & 8u) != 0) {
        iter->_state[1] = 0;
        iter->_state[2] = 0;
        iter->_state[3] = 0;
        return true;
    }
    uint64_t pv = anjson__core(obj);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    if (sw & 8u) {
        iter->_state[1] = 0;
        iter->_state[2] = 0;
        iter->_state[3] = 0;
        return true;
    }
    uint64_t tbl = sw & ~(uint64_t)63u;
    uint64_t pd = anjson__ld64((const void *)(uintptr_t)(tbl + 8200));
    uint64_t nbase = anjson__ld64((const void *)(uintptr_t)(tbl + 8192));
    uint64_t node = nbase + (pv - pd);
    uint64_t cnt = anjson__ld32((const void *)(uintptr_t)(node + 12));
    iter->_state[1] = node + 16;
    iter->_state[2] = cnt;
    iter->_state[3] = 0;
    iter->_state[4] = anjson__ld64((const void *)(uintptr_t)(tbl + 8208));
    iter->_state[5] = nbase;
    iter->_state[6] = pd - nbase;
    return true;
}
ANJSON__INLINE bool anjson__arr_iter_init_unchecked(anjson_val arr, anjson_arr_iter *iter) {
    uint64_t pv = anjson__core(arr);
    uint64_t sw = anjson__ld64((const void *)(uintptr_t)pv);
    if (sw & 8u) {
        iter->_state[1] = 0;
        iter->_state[2] = 0;
        return true;
    }
    uint64_t tbl = sw & ~(uint64_t)63u;
    uint64_t pd = anjson__ld64((const void *)(uintptr_t)(tbl + 8200));
    uint64_t nbase = anjson__ld64((const void *)(uintptr_t)(tbl + 8192));
    uint64_t node = nbase + (pv - pd);
    uint64_t cnt = anjson__ld32((const void *)(uintptr_t)(node + 12));
    iter->_state[1] = node + 16;
    iter->_state[2] = cnt;
    iter->_state[3] = nbase;
    iter->_state[4] = pd - nbase;
    return true;
}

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
