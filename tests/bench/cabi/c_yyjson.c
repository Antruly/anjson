/* C -> yyjson native benchmark workload (direct inline API, handwritten
 * traversal for the 10 W2 paths).
 * Usage: c_yyjson <w1|w2|w3> <file> [iters] [warmup] [rounds]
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

static uint64_t as_u64(const yyjson_val *v) {
  if (v == NULL) return 0;
  if (yyjson_is_uint(v)) return yyjson_get_uint(v);
  if (yyjson_is_sint(v)) {
    int64_t s = yyjson_get_sint(v);
    if (s >= 0) return (uint64_t)s;
  }
  return 0;
}

static uint64_t as_str_len(const yyjson_val *v) {
  if (v == NULL || !yyjson_is_str(v)) return 0;
  return (uint64_t)yyjson_get_len(v);
}

static yyjson_val *obj_field(const yyjson_val *v, const char *key) {
  if (v == NULL || !yyjson_is_obj(v)) return NULL;
  return yyjson_obj_get(v, key);
}

static uint64_t run_w2(const yyjson_doc *doc) {
  yyjson_val *root = yyjson_doc_get_root(doc);
  yyjson_val *items = obj_field(root, "items");
  if (items == NULL || !yyjson_is_arr(items)) return 0;
  uint64_t sum = 0;

  sum += as_u64(obj_field(yyjson_arr_get(items, 123), "id"));
  sum += as_str_len(obj_field(yyjson_arr_get(items, 7), "name"));
  yyjson_val *active = obj_field(yyjson_arr_get(items, 12), "active");
  if (active != NULL && yyjson_is_bool(active) && yyjson_get_bool(active)) {
    sum += 1;
  }
  yyjson_val *score = obj_field(yyjson_arr_get(items, 42), "score");
  if (score != NULL && yyjson_is_real(score) && yyjson_get_real(score) > 52.0) {
    sum += 1;
  }
  sum += (uint64_t)yyjson_arr_size(items);
  sum += type_code(obj_field(obj_field(yyjson_arr_get(items, 5), "meta"), "ok"));
  sum += as_u64(obj_field(obj_field(yyjson_arr_get(items, 100), "meta"), "x"));
  yyjson_val *tags = obj_field(yyjson_arr_get(items, 5), "tags");
  if (tags != NULL && yyjson_is_arr(tags)) sum += (uint64_t)yyjson_arr_size(tags);
  sum += as_u64(obj_field(root, "count"));
  sum += as_str_len(
      obj_field(obj_field(yyjson_arr_get(items, 249), "meta"), "note"));
  return sum;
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
  else if (strcmp(workload, "w1") != 0 && strcmp(workload, "w3") != 0) return 2;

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

  for (uint64_t i = 0; i < warm; i++) {
    yyjson_doc *doc = yyjson_read(buf, (size_t)sz, 0);
    if (doc != NULL) {
      if (use_w2) (void)run_w2(doc);
      yyjson_doc_free(doc);
    }
  }

  for (uint64_t r = 0; r < rounds; r++) {
    uint64_t ok = 0, chk = 0;
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < iters; i++) {
      yyjson_doc *doc = yyjson_read(buf, (size_t)sz, 0);
      if (doc != NULL) {
        if (use_w2) chk += run_w2(doc);
        ok++;
        yyjson_doc_free(doc);
      }
    }
    uint64_t t1 = now_ns();
    printf("%llu\n", (unsigned long long)(t1 - t0));
    if (r + 1 == rounds) {
      printf("%llu\n%llu\n", (unsigned long long)ok,
             (unsigned long long)(use_w2 ? chk : ok));
    }
  }
  free(buf);
  return 0;
}
