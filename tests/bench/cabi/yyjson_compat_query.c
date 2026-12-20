/* Shared C program compiled against either reference yyjson 0.13.0 or the
 * anjson yyjson-compatible subset (compat/yyjson/yyjson.h).
 *
 * Usage: yyjson_compat_query <w1|w2> <file> [iters] [warmup] [rounds]
 *   w1: parse + query the 34KB dense document
 *   w2: parse + traverse/query the ~5MB mixed document
 * Prints one monotonic ns line per timed round, then:
 *   ok_count, query_checksum
 */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "yyjson.h"

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t mix(uint64_t h, uint64_t x) {
  h ^= x + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
  return h;
}

static uint64_t u64_value(const yyjson_val *v) {
  if (v == NULL) return 0xdeadbeefull;
  if (yyjson_is_uint(v)) return mix(1, yyjson_get_uint(v));
  if (yyjson_is_sint(v)) return mix(2, (uint64_t)yyjson_get_sint(v));
  if (yyjson_is_real(v)) {
    double d = yyjson_get_real(v);
    uint64_t bits = 0;
    memcpy(&bits, &d, sizeof(bits));
    return mix(3, bits);
  }
  if (yyjson_is_true(v)) return mix(4, yyjson_get_bool(v) ? 1 : 0);
  if (yyjson_is_false(v)) return mix(5, yyjson_get_bool(v) ? 1 : 0);
  if (yyjson_is_null(v)) return mix(6, yyjson_get_type(v));
  if (yyjson_is_str(v)) {
    uint64_t h = mix(7, (uint64_t)yyjson_get_len(v));
    const char *s = yyjson_get_str(v);
    size_t n = yyjson_get_len(v);
    if (s == NULL) return mix(h, 0xbad5ull);
    uint64_t x = 0;
    if (n > 0) x |= (uint64_t)(unsigned char)s[0];
    if (n > 1) x |= (uint64_t)(unsigned char)s[n - 1] << 8;
    if (n > 2) x |= (uint64_t)(unsigned char)s[n / 2] << 16;
    return mix(h, x);
  }
  if (yyjson_is_arr(v)) return mix(8, (uint64_t)yyjson_arr_size(v));
  if (yyjson_is_obj(v)) return mix(9, (uint64_t)yyjson_obj_size(v));
  return mix(10, yyjson_get_type(v));
}

static yyjson_val *field(const yyjson_val *v, const char *key) {
  if (v == NULL || !yyjson_is_obj(v)) return NULL;
  return yyjson_obj_get(v, key);
}

static uint64_t query_34k(yyjson_doc *doc) {
  yyjson_val *root = yyjson_doc_get_root(doc);
  if (root == NULL || !yyjson_is_obj(root)) return 0;
  uint64_t h = mix(0, (uint64_t)yyjson_obj_size(root));
  h = mix(h, (uint64_t)yyjson_get_type(root));
  h = mix(h, (uint64_t)yyjson_get_subtype(root));

  yyjson_val *items = field(root, "items");
  h = mix(h, (uint64_t)yyjson_arr_size(items));
  h = mix(h, u64_value(yyjson_obj_get(yyjson_arr_get(items, 123), "id")));
  h = mix(h, u64_value(yyjson_obj_get(yyjson_arr_get(items, 7), "name")));
  yyjson_val *active = field(yyjson_arr_get(items, 12), "active");
  h = mix(h, yyjson_is_bool(active) ? (yyjson_get_bool(active) ? 11 : 12) : 13);
  h = mix(h, u64_value(field(yyjson_arr_get(items, 42), "score")));
  h = mix(h, u64_value(field(field(yyjson_arr_get(items, 5), "meta"), "ok")));
  h = mix(h, u64_value(field(field(yyjson_arr_get(items, 100), "meta"), "x")));
  yyjson_val *tags = field(yyjson_arr_get(items, 5), "tags");
  h = mix(h, (uint64_t)yyjson_arr_size(tags));
  h = mix(h, u64_value(yyjson_arr_get_first(tags)));
  h = mix(h, u64_value(yyjson_arr_get_last(tags)));
  h = mix(h, u64_value(yyjson_arr_get(tags, 1)));
  h = mix(h, u64_value(field(root, "count")));
  h = mix(h, u64_value(field(field(yyjson_arr_get(items, 249), "meta"), "note")));
  h = mix(h, u64_value(yyjson_arr_get_first(items)));
  h = mix(h, u64_value(yyjson_arr_get_last(items)));

  yyjson_val *first_name = field(yyjson_arr_get_first(items), "name");
  h = mix(h, yyjson_equals_str(first_name, "item-0000") ? 101 : 102);
  h = mix(h, yyjson_equals_strn(first_name, "item-0000", 9) ? 103 : 104);
  h = mix(h, yyjson_equals_str(first_name, "item-0001") ? 105 : 106);
  h = mix(h, yyjson_equals_strn(first_name, "item-0000x", 10) ? 107 : 108);
  yyjson_val *id123 = yyjson_obj_get(yyjson_arr_get(items, 123), "id");
  h = mix(h, (uint64_t)(yyjson_is_int(id123) ? 1 : 0));
  h = mix(h, (uint64_t)(yyjson_is_uint(id123) ? 1 : 0));
  h = mix(h, (uint64_t)(yyjson_is_sint(id123) ? 1 : 0));
  h = mix(h, (uint64_t)(yyjson_is_num(id123) ? 1 : 0));
  h = mix(h, (uint64_t)yyjson_get_int(id123));
  h = mix(h, (uint64_t)yyjson_get_sint(id123));
  h = mix(h, (uint64_t)yyjson_get_uint(id123));
  h = mix(h, (uint64_t)yyjson_is_real(id123));
  h = mix(h, (uint64_t)yyjson_is_str(id123));
  h = mix(h, (uint64_t)yyjson_is_arr(id123));
  h = mix(h, (uint64_t)yyjson_is_obj(id123));
  h = mix(h, (uint64_t)yyjson_is_null(id123));
  h = mix(h, (uint64_t)yyjson_is_true(id123));
  h = mix(h, (uint64_t)yyjson_is_false(id123));
  h = mix(h, (uint64_t)yyjson_get_subtype(id123));
  h = mix(h, (uint64_t)yyjson_get_subtype(first_name));
  h = mix(h, (uint64_t)yyjson_get_subtype(active));
  h = mix(h, (uint64_t)yyjson_get_len(first_name));
  return h;
}

static uint64_t query_5m(yyjson_doc *doc) {
  yyjson_val *root = yyjson_doc_get_root(doc);
  if (root == NULL || !yyjson_is_obj(root)) return 0;
  uint64_t h = mix(0x1234, (uint64_t)yyjson_obj_size(root));
  h = mix(h, u64_value(field(root, "count")));
  h = mix(h, u64_value(field(root, "ok")));

  yyjson_val *items = field(root, "items");
  size_t n = yyjson_arr_size(items);
  h = mix(h, (uint64_t)n);
  for (size_t i = 0; i < n; i++) {
    yyjson_val *it = yyjson_arr_get(items, i);
    if (it == NULL) continue;
    yyjson_val *id = yyjson_obj_get(it, "id");
    yyjson_val *name = yyjson_obj_get(it, "name");
    yyjson_val *active = yyjson_obj_get(it, "active");
    yyjson_val *score = yyjson_obj_get(it, "score");
    yyjson_val *tags = yyjson_obj_get(it, "tags");
    yyjson_val *meta = yyjson_obj_get(it, "meta");
    h = mix(h, (uint64_t)yyjson_get_uint(id) + i);
    h = mix(h, (uint64_t)yyjson_get_len(name));
    h = mix(h, (uint64_t)(yyjson_get_bool(active) ? 1 : 0));
    h = mix(h, u64_value(score));
    h = mix(h, (uint64_t)yyjson_arr_size(tags));
    h = mix(h, u64_value(yyjson_obj_get(meta, "note")));
    if (i == 0 || i + 1 == n) h = mix(h, u64_value(name));
  }

  yyjson_val *chunks = field(root, "chunks");
  h = mix(h, (uint64_t)yyjson_arr_size(chunks));
  h = mix(h, u64_value(yyjson_arr_get_first(chunks)));
  h = mix(h, u64_value(yyjson_arr_get_last(chunks)));
  h = mix(h, u64_value(yyjson_arr_get(chunks, 1234)));

  yyjson_val *nums = field(root, "nums");
  size_t nn = yyjson_arr_size(nums);
  h = mix(h, (uint64_t)nn);
  h = mix(h, u64_value(yyjson_arr_get(nums, 0)));
  h = mix(h, u64_value(yyjson_arr_get(nums, nn / 2)));
  h = mix(h, u64_value(yyjson_arr_get(nums, nn - 1)));

  yyjson_val *esc = field(root, "escaped");
  size_t elen = yyjson_get_len(esc);
  const char *es = yyjson_get_str(esc);
  h = mix(h, (uint64_t)elen);
  h = mix(h, (uint64_t)yyjson_get_subtype(esc));
  if (es != NULL && elen > 0) {
    uint64_t sample = 0;
    for (size_t i = 0; i < elen; i += (elen / 32) + 1) {
      sample = mix(sample, (unsigned char)es[i]);
    }
    h = mix(h, sample);
    h = mix(h, (unsigned char)es[elen - 1]);
  } else {
    h = mix(h, 0x5a5a);
  }

  yyjson_val *blob = field(root, "blob");
  h = mix(h, (uint64_t)yyjson_get_len(blob));
  h = mix(h, (uint64_t)yyjson_is_str(blob));
  h = mix(h, (uint64_t)yyjson_get_subtype(blob));
  return h;
}

int main(int argc, char **argv) {
  if (argc < 3) return 2;
  const char *workload = argv[1];
  const char *path = argv[2];
  uint64_t iters = argc > 3 ? strtoull(argv[3], NULL, 10) : 1000;
  uint64_t warm = argc > 4 ? strtoull(argv[4], NULL, 10) : 50;
  uint64_t rounds = argc > 5 ? strtoull(argv[5], NULL, 10) : 5;
  int use_w2 = 0;
  if (strcmp(workload, "w2") == 0) use_w2 = 1;
  else if (strcmp(workload, "w1") != 0) return 2;

  FILE *f = fopen(path, "rb");
  if (!f) return 3;
  if (fseek(f, 0, SEEK_END) != 0) return 4;
  long sz = ftell(f);
  if (sz < 0) return 4;
  if (fseek(f, 0, SEEK_SET) != 0) return 4;
  char *buf = (char *)malloc((size_t)sz ? (size_t)sz : 1);
  if (!buf) return 5;
  if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) return 6;
  fclose(f);

  uint64_t (*query)(yyjson_doc *) = use_w2 ? query_5m : query_34k;
  for (uint64_t i = 0; i < warm; i++) {
    yyjson_doc *doc = yyjson_read(buf, (size_t)sz, YYJSON_READ_NOFLAG);
    if (doc != NULL) {
      (void)query(doc);
      yyjson_doc_free(doc);
    }
  }

  for (uint64_t r = 0; r < rounds; r++) {
    uint64_t ok = 0, chk = 0;
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < iters; i++) {
      yyjson_doc *doc = yyjson_read(buf, (size_t)sz, YYJSON_READ_NOFLAG);
      if (doc != NULL) {
        chk += query(doc);
        ok++;
        yyjson_doc_free(doc);
      }
    }
    uint64_t t1 = now_ns();
    printf("%llu\n", (unsigned long long)(t1 - t0));
    if (r + 1 == rounds) {
      printf("%llu\n%llu\n", (unsigned long long)ok,
             (unsigned long long)chk);
    }
  }
  free(buf);
  return 0;
}
