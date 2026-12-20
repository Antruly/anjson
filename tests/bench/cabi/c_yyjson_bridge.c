/* C -> yyjson bridge benchmark workload (same bridge functions AnLang calls
 * through FFI, invoked directly from C to separate bridge/FFI boundary cost
 * from yyjson native inline API).
 * Usage: c_yyjson_bridge <w1|w2|w3> <file> [iters] [warmup] [rounds]
 * Prints one monotonic ns line per timed round, then:
 *   ok_count, query_checksum
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "yyjson_bridge.h"

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static const char *const PATHS[10] = {
    "items/123/id",   "items/7/name",    "items/12/active",
    "items/42/score", "items",           "items/5/meta/ok",
    "items/100/meta/x", "items/5/tags",  "count",
    "items/249/meta/note",
};
static size_t PLENS[10];

static uint64_t run_w2(int64_t doc) {
  uint64_t sum = 0;
  uint8_t buf[64];
  size_t n = 0;

  sum += yyjson_bridge_query_u64(doc, (const uint8_t *)PATHS[0], PLENS[0], 0);
  n = 0;
  if (yyjson_bridge_query_string(doc, (const uint8_t *)PATHS[1], PLENS[1], buf,
                                 sizeof buf, &n) == 0) {
    sum += (uint64_t)n;
  }
  if (yyjson_bridge_query_bool(doc, (const uint8_t *)PATHS[2], PLENS[2],
                               false)) {
    sum += 1;
  }
  if (yyjson_bridge_query_f64(doc, (const uint8_t *)PATHS[3], PLENS[3], 0.0) >
      52.0) {
    sum += 1;
  }
  int64_t len5 = yyjson_bridge_query_len(doc, (const uint8_t *)PATHS[4],
                                         PLENS[4]);
  if (len5 >= 0) sum += (uint64_t)len5;
  sum += yyjson_bridge_query_type(doc, (const uint8_t *)PATHS[5], PLENS[5]);
  sum += yyjson_bridge_query_u64(doc, (const uint8_t *)PATHS[6], PLENS[6], 0);
  int64_t len8 = yyjson_bridge_query_len(doc, (const uint8_t *)PATHS[7],
                                         PLENS[7]);
  if (len8 >= 0) sum += (uint64_t)len8;
  sum += yyjson_bridge_query_u64(doc, (const uint8_t *)PATHS[8], PLENS[8], 0);
  n = 0;
  if (yyjson_bridge_query_string(doc, (const uint8_t *)PATHS[9], PLENS[9], buf,
                                 sizeof buf, &n) == 0) {
    sum += (uint64_t)n;
  }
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

  for (size_t i = 0; i < 10; i++) PLENS[i] = strlen(PATHS[i]);

  FILE *f = fopen(path, "rb");
  if (!f) return 3;
  if (fseek(f, 0, SEEK_END) != 0) return 4;
  long sz = ftell(f);
  if (sz < 0) return 4;
  if (fseek(f, 0, SEEK_SET) != 0) return 4;
  uint8_t *buf = (uint8_t *)malloc((size_t)sz ? (size_t)sz : 1);
  if (!buf) return 5;
  if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) return 6;
  fclose(f);

  for (uint64_t i = 0; i < warm; i++) {
    int64_t doc = yyjson_bridge_read(buf, (size_t)sz);
    if (doc > 0) {
      if (use_w2) (void)run_w2(doc);
      yyjson_bridge_free(doc);
    }
  }

  for (uint64_t r = 0; r < rounds; r++) {
    uint64_t ok = 0, chk = 0;
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < iters; i++) {
      int64_t doc = yyjson_bridge_read(buf, (size_t)sz);
      if (doc > 0) {
        if (use_w2) chk += run_w2(doc);
        ok++;
        yyjson_bridge_free(doc);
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
