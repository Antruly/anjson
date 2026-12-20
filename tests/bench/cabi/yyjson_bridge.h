/* Thin C bridge exposing yyjson's header-inline API as plain functions for
 * AnLang FFI (and for the C->bridge comparison column). The /-separated path
 * syntax and typed lookup semantics mirror include/anjson.h. */
#ifndef YYJSON_BRIDGE_H
#define YYJSON_BRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Returns an opaque document handle (> 0) or 0 on failure. */
int64_t yyjson_bridge_read(const uint8_t *data, size_t len);
/* No-op for doc <= 0. */
void yyjson_bridge_free(int64_t doc);

uint32_t yyjson_bridge_query_type(int64_t doc, const uint8_t *path,
                                  size_t path_len);
int64_t yyjson_bridge_query_len(int64_t doc, const uint8_t *path,
                                size_t path_len);
uint64_t yyjson_bridge_query_u64(int64_t doc, const uint8_t *path,
                                 size_t path_len, uint64_t fallback);
double yyjson_bridge_query_f64(int64_t doc, const uint8_t *path,
                               size_t path_len, double fallback);
bool yyjson_bridge_query_bool(int64_t doc, const uint8_t *path, size_t path_len,
                              bool fallback);
int64_t yyjson_bridge_query_string(int64_t doc, const uint8_t *path,
                                   size_t path_len, uint8_t *out, size_t cap,
                                   size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* YYJSON_BRIDGE_H */
