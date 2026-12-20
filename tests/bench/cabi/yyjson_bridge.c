/* Thin C bridge exposing yyjson's header-inline API as plain symbols. */
#include "yyjson_bridge.h"

#include <string.h>

#include "yyjson.h"

static yyjson_doc *as_doc(int64_t handle) {
  return (yyjson_doc *)(intptr_t)handle;
}

static int64_t as_handle(yyjson_doc *doc) {
  return (int64_t)(intptr_t)doc;
}

static yyjson_val *resolve(const yyjson_doc *doc, const uint8_t *path,
                           size_t path_len) {
  if (doc == NULL) return NULL;
  if (path == NULL) {
    if (path_len != 0) return NULL;
    return yyjson_doc_get_root(doc);
  }
  yyjson_val *cur = yyjson_doc_get_root(doc);
  size_t i = 0;
  while (i < path_len) {
    while (i < path_len && path[i] == '/') i++;
    if (i >= path_len) break;
    size_t start = i;
    while (i < path_len && path[i] != '/') i++;
    size_t seg_len = i - start;
    if (cur == NULL) return NULL;
    if (yyjson_is_obj(cur)) {
      cur = yyjson_obj_getn(cur, (const char *)path + start, seg_len);
    } else if (yyjson_is_arr(cur)) {
      if (seg_len == 0) return NULL;
      size_t idx = 0;
      for (size_t k = 0; k < seg_len; k++) {
        uint8_t c = path[start + k];
        if (c < '0' || c > '9') return NULL;
        if (idx > (SIZE_MAX - (size_t)(c - '0')) / 10u) return NULL;
        idx = idx * 10u + (size_t)(c - '0');
      }
      cur = yyjson_arr_get(cur, idx);
    } else {
      return NULL;
    }
  }
  return cur;
}

static uint32_t type_code(const yyjson_val *v) {
  if (v == NULL) return 0;
  if (yyjson_is_null(v)) return 1;
  if (yyjson_is_bool(v)) return 2;
  if (yyjson_is_uint(v) || yyjson_is_sint(v)) return 3;
  if (yyjson_is_real(v)) return 4;
  if (yyjson_is_str(v)) return 5;
  if (yyjson_is_arr(v)) return 6;
  if (yyjson_is_obj(v)) return 7;
  return 0;
}

int64_t yyjson_bridge_read(const uint8_t *data, size_t len) {
  if (data == NULL && len > 0) return 0;
  yyjson_doc *doc = yyjson_read((const char *)data, len, 0);
  return as_handle(doc);
}

void yyjson_bridge_free(int64_t doc) {
  if (doc <= 0) return;
  yyjson_doc_free(as_doc(doc));
}

uint32_t yyjson_bridge_query_type(int64_t doc, const uint8_t *path,
                                  size_t path_len) {
  if (doc <= 0) return 0;
  if (path == NULL && path_len > 0) return 0;
  return type_code(resolve(as_doc(doc), path, path_len));
}

int64_t yyjson_bridge_query_len(int64_t doc, const uint8_t *path,
                                size_t path_len) {
  if (doc <= 0) return -1;
  if (path == NULL && path_len > 0) return -1;
  yyjson_val *v = resolve(as_doc(doc), path, path_len);
  if (v != NULL && yyjson_is_arr(v)) return (int64_t)yyjson_arr_size(v);
  if (v != NULL && yyjson_is_obj(v)) return (int64_t)yyjson_obj_size(v);
  return -1;
}

uint64_t yyjson_bridge_query_u64(int64_t doc, const uint8_t *path,
                                 size_t path_len, uint64_t fallback) {
  if (doc <= 0) return fallback;
  if (path == NULL && path_len > 0) return fallback;
  yyjson_val *v = resolve(as_doc(doc), path, path_len);
  if (v == NULL) return fallback;
  if (yyjson_is_uint(v)) return yyjson_get_uint(v);
  if (yyjson_is_sint(v)) {
    int64_t s = yyjson_get_sint(v);
    if (s >= 0) return (uint64_t)s;
  }
  return fallback;
}

double yyjson_bridge_query_f64(int64_t doc, const uint8_t *path,
                               size_t path_len, double fallback) {
  if (doc <= 0) return fallback;
  if (path == NULL && path_len > 0) return fallback;
  yyjson_val *v = resolve(as_doc(doc), path, path_len);
  if (v == NULL) return fallback;
  if (yyjson_is_real(v)) return yyjson_get_real(v);
  if (yyjson_is_uint(v)) return (double)yyjson_get_uint(v);
  if (yyjson_is_sint(v)) return (double)yyjson_get_sint(v);
  return fallback;
}

bool yyjson_bridge_query_bool(int64_t doc, const uint8_t *path,
                              size_t path_len, bool fallback) {
  if (doc <= 0) return fallback;
  if (path == NULL && path_len > 0) return fallback;
  yyjson_val *v = resolve(as_doc(doc), path, path_len);
  if (v == NULL || !yyjson_is_bool(v)) return fallback;
  return yyjson_get_bool(v);
}

int64_t yyjson_bridge_query_string(int64_t doc, const uint8_t *path,
                                   size_t path_len, uint8_t *out, size_t cap,
                                   size_t *out_len) {
  if (out_len == NULL) return -1;
  *out_len = 0;
  if (out == NULL && cap > 0) return -1;
  if (doc <= 0) return -1;
  if (path == NULL && path_len > 0) return -1;
  yyjson_val *v = resolve(as_doc(doc), path, path_len);
  if (v == NULL || !yyjson_is_str(v)) return -3;
  size_t len = yyjson_get_len(v);
  if (out == NULL && cap == 0) {
    if (len == 0) return 0;
    *out_len = len;
    return -5;
  }
  if (cap < len) {
    *out_len = len;
    return -5;
  }
  memcpy(out, yyjson_get_str(v), len);
  if (cap >= len + 1) out[len] = 0;
  *out_len = len;
  return 0;
}
