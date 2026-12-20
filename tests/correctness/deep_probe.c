/* Deep-nesting probe for anjson C API (default) or yyjson (-DUSE_YYJSON).
 * Usage: deep_probe <array|object> <depth>
 * Prints key=value fields on one line.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>

#ifdef USE_YYJSON
#include "yyjson.h"
#else
#include "anjson.h"
#endif

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static long peak_rss_kb(void) {
  struct rusage ru;
  if (getrusage(RUSAGE_SELF, &ru) != 0) return -1;
  return ru.ru_maxrss;
}

int main(int argc, char **argv) {
  if (argc < 3) return 2;
  const char *kind = argv[1];
  size_t depth = (size_t)strtoull(argv[2], NULL, 10);
  size_t len = 0;
  char *buf = NULL;
  if (strcmp(kind, "array") == 0) {
    len = depth * 2 + 1;
    buf = (char *)malloc(len);
    if (!buf) return 3;
    memset(buf, '[', depth);
    buf[depth] = '1';
    memset(buf + depth + 1, ']', depth);
  } else if (strcmp(kind, "object") == 0) {
    len = depth * 6 + 1;
    buf = (char *)malloc(len);
    if (!buf) return 3;
    for (size_t i = 0; i < depth; i++) {
      memcpy(buf + i * 5, "{\"a\":", 5);
    }
    buf[depth * 5] = '1';
    memset(buf + depth * 5 + 1, '}', depth);
  } else {
    return 2;
  }

#ifdef USE_YYJSON
  /* Default yyjson_read copies input; keep padding as required by the API. */
  char *in = (char *)malloc(len + YYJSON_PADDING_SIZE);
  if (!in) { free(buf); return 3; }
  memcpy(in, buf, len);
  memset(in + len, 0, YYJSON_PADDING_SIZE);
  yyjson_read_err err;
  err.code = 0; err.msg = ""; err.pos = 0;
  uint64_t t0 = now_ns();
  yyjson_doc *doc = yyjson_read_opts(in, len, 0, NULL, &err);
  uint64_t t1 = now_ns();
  int ok = doc != NULL;
  int type = 0;
  long root_len = -1;
  if (ok) {
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (yyjson_is_arr(root)) { type = 6; root_len = (long)yyjson_arr_size(root); }
    else if (yyjson_is_obj(root)) { type = 7; root_len = (long)yyjson_obj_size(root); }
    else if (yyjson_is_null(root)) type = 1;
    else if (yyjson_is_bool(root)) type = 2;
    else if (yyjson_is_sint(root) || yyjson_is_uint(root)) type = 3;
    else if (yyjson_is_real(root)) type = 4;
    else if (yyjson_is_str(root)) type = 5;
  }
  uint64_t t2 = now_ns();
  if (doc) yyjson_doc_free(doc);
  uint64_t t3 = now_ns();
  char msg[128];
  {
    const char *m = ok ? "ok" : (err.msg ? err.msg : "?");
    size_t mi = 0;
    while (m[mi] && mi + 1 < sizeof msg) {
      char c = m[mi];
      msg[mi] = (c == ' ' || c == '\t' || c == '\n' || c == '\r') ? '_' : c;
      mi++;
    }
    msg[mi] = 0;
  }
  printf("backend=yyjson kind=%s depth=%zu bytes=%zu validate_ok=1 "
         "validate_ns=0 parse_ok=%d parse_ns=%llu free_ns=%llu "
         "root_type=%d root_len=%ld error_pos=%zu error_code=%u "
         "error_msg=%s peak_rss_kb=%ld\n",
         kind, depth, len, ok, (unsigned long long)(t1 - t0),
         (unsigned long long)(t3 - t2), type, root_len,
         ok ? (size_t)0 : err.pos, ok ? 0u : (unsigned)err.code,
         msg, peak_rss_kb());
  free(in);
  free(buf);
  return 0;
#else
  size_t voff = 0;
  uint64_t t0 = now_ns();
  int64_t vo = anjson_validate((const uint8_t *)buf, len, &voff);
  uint64_t t1 = now_ns();
  size_t poff = 0;
  uint64_t t2 = now_ns();
  int64_t doc = anjson_parse((const uint8_t *)buf, len, &poff);
  uint64_t t3 = now_ns();
  int ok = doc > 0;
  uint32_t type = 0;
  int64_t root_len = -1;
  if (ok) {
    type = anjson_type(doc);
    root_len = anjson_path_len(doc, (const uint8_t *)"", 0);
  }
  uint64_t t4 = now_ns();
  if (ok) anjson_free(doc);
  uint64_t t5 = now_ns();
  printf("backend=anjson kind=%s depth=%zu bytes=%zu validate_ok=%d "
         "validate_ns=%llu parse_ok=%d parse_ns=%llu free_ns=%llu "
         "root_type=%u root_len=%lld validate_offset=%zu error_offset=%zu "
         "peak_rss_kb=%ld\n",
         kind, depth, len, vo == 0, (unsigned long long)(t1 - t0),
         ok, (unsigned long long)(t3 - t2), (unsigned long long)(t5 - t4),
         type, (long long)root_len, voff, poff, peak_rss_kb());
  free(buf);
  return 0;
#endif
}
