#ifndef ANJSON_H
#define ANJSON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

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
    ANJSON_ERR_NONFINITE = -7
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

#ifdef __cplusplus
}
#endif

#endif /* ANJSON_H */
