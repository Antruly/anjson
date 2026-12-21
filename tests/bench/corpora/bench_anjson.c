/* anjson C ABI benchmark driver for standard corpora.
 * Usage: bench_anjson <corpus_id> <parse|access|stringify|mem> <file>
 *                     [iters] [warmup] [rounds]
 * Timed rounds print 9 space-separated integers:
 *   parse_ns free_ns access_ns copy_ns ok root_chk query_chk out_len out_hash
 * The parse/query/free sums cover all iterations of one round.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "anjson.h"
#include "corpus_spec.h"

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint8_t *read_file(const char *path, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long sz = ftell(f);
  if (sz < 0) { fclose(f); return NULL; }
  if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
  size_t len = (size_t)sz;
  uint8_t *buf = (uint8_t *)malloc(len ? len : 1);
  if (!buf) { fclose(f); return NULL; }
  if (len > 0 && fread(buf, 1, len, f) != len) {
    free(buf);
    fclose(f);
    return NULL;
  }
  fclose(f);
  *out_len = len;
  return buf;
}

static void print_round(uint64_t parse_ns, uint64_t free_ns,
                        uint64_t access_ns, uint64_t copy_ns, uint64_t ok,
                        uint64_t root_chk, uint64_t query_chk,
                        uint64_t out_len, uint64_t out_hash) {
  printf("%llu %llu %llu %llu %llu %llu %llu %llu %llu\n",
         (unsigned long long)parse_ns, (unsigned long long)free_ns,
         (unsigned long long)access_ns, (unsigned long long)copy_ns,
         (unsigned long long)ok, (unsigned long long)root_chk,
         (unsigned long long)query_chk, (unsigned long long)out_len,
         (unsigned long long)out_hash);
  fflush(stdout);
}

static uint64_t run_queries(int64_t doc, const CorpusSpec *spec,
                            uint8_t *sbuf, size_t scap) {
  uint64_t h = FNV_OFFSET;
  for (size_t i = 0; i < spec->nqueries; i++) {
    const Query *q = &spec->queries[i];
    size_t plen = strlen(q->path);
    const uint8_t *path = (const uint8_t *)q->path;
    switch (q->kind) {
      case Q_TYPE: {
        uint32_t v = anjson_path_type(doc, path, plen);
        h = fnv_mix_u64(h, (uint64_t)v);
        break;
      }
      case Q_LEN: {
        int64_t v = anjson_path_len(doc, path, plen);
        h = fnv_mix_u64(h, (uint64_t)v);
        break;
      }
      case Q_U64: {
        uint64_t v = anjson_path_u64(doc, path, plen, Q_U64_FALLBACK);
        h = fnv_mix_u64(h, v);
        break;
      }
      case Q_I64: {
        int64_t v = anjson_path_i64(doc, path, plen, Q_I64_FALLBACK);
        h = fnv_mix_u64(h, (uint64_t)v);
        break;
      }
      case Q_F64: {
        double v = anjson_path_f64(doc, path, plen, Q_F64_FALLBACK);
        h = fnv_mix_u64(h, f64_contrib(v));
        break;
      }
      case Q_BOOL: {
        bool v = anjson_path_bool(doc, path, plen, q->bool_fallback != 0);
        h = fnv_mix_u64(h, v ? 1u : 0u);
        break;
      }
      case Q_STRING: {
        size_t n = 0;
        int64_t rc = anjson_path_string(doc, path, plen, sbuf, scap, &n);
        const uint8_t *p;
        size_t len;
        if (rc == 0) {
          p = sbuf;
          len = n;
        } else {
          p = (const uint8_t *)QUERY_STRING_FALLBACK;
          len = strlen(QUERY_STRING_FALLBACK);
        }
        h = fnv_mix_u64(h, (uint64_t)len);
        h = fnv_mix_bytes(h, p, len);
        break;
      }
    }
  }
  return h;
}

static int run_mem(const char *corpus, const char *file) {
  long rss_start = read_vmrss_kb();
  size_t len = 0;
  uint8_t *buf = read_file(file, &len);
  if (!buf) return 3;
  long rss_input = read_vmrss_kb();
  size_t err = 0;
  int64_t doc = anjson_parse(buf, len, &err);
  long rss_hold = read_vmrss_kb();
  uint32_t typ = 0;
  int64_t root_len = -1;
  if (doc > 0) {
    typ = anjson_type(doc);
    root_len = anjson_path_len(doc, (const uint8_t *)"", 0);
  }
  if (doc > 0) anjson_free(doc);
  long rss_after = read_vmrss_kb();
  free(buf);
  long rss_after_buf = read_vmrss_kb();
  printf("backend=anjson variant=baseline corpus=%s bytes=%zu "
         "rss_start_kb=%ld rss_input_kb=%ld rss_hold_kb=%ld "
         "rss_after_kb=%ld rss_after_buf_free_kb=%ld "
         "root_type=%u root_len=%lld parse_ok=%d error_offset=%zu\n",
         corpus, len, rss_start, rss_input, rss_hold, rss_after,
         rss_after_buf, typ, (long long)root_len, doc > 0 ? 1 : 0, err);
  return doc > 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc < 4) return 2;
  const char *corpus = argv[1];
  const char *mode = argv[2];
  const char *file = argv[3];
  uint64_t iters = argc > 4 ? strtoull(argv[4], NULL, 10) : 10;
  uint64_t warm = argc > 5 ? strtoull(argv[5], NULL, 10) : 2;
  uint64_t rounds = argc > 6 ? strtoull(argv[6], NULL, 10) : 5;
  const CorpusSpec *spec = find_corpus_spec(corpus);

  if (strcmp(mode, "mem") == 0) return run_mem(corpus, file);
  if (!spec && (strcmp(mode, "parse") == 0 || strcmp(mode, "access") == 0)) {
    fprintf(stderr, "unknown corpus id: %s\n", corpus);
    return 2;
  }
  if (iters == 0 || rounds == 0) return 2;

  size_t len = 0;
  uint8_t *buf = read_file(file, &len);
  if (!buf) return 3;

  if (strcmp(mode, "parse") == 0 || strcmp(mode, "access") == 0) {
    int access = strcmp(mode, "access") == 0;
    uint8_t sbuf[8192];
    for (uint64_t i = 0; i < warm; i++) {
      size_t err = 0;
      int64_t doc = anjson_parse(buf, len, &err);
      if (doc > 0) {
        if (access) (void)run_queries(doc, spec, sbuf, sizeof sbuf);
        anjson_free(doc);
      }
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t parse_ns = 0, free_ns = 0, access_ns = 0;
      uint64_t ok = 0, root_chk = 0, query_chk = 0;
      for (uint64_t i = 0; i < iters; i++) {
        size_t err = 0;
        uint64_t t0 = now_ns();
        int64_t doc = anjson_parse(buf, len, &err);
        uint64_t t1 = now_ns();
        parse_ns += t1 - t0;
        if (doc > 0) {
          uint32_t rt = anjson_type(doc);
          int64_t rl = anjson_path_len(doc, (const uint8_t *)"", 0);
          root_chk = root_checksum(rt, rl);
          uint64_t qsum = 0;
          if (access) {
            uint64_t q0 = now_ns();
            qsum = run_queries(doc, spec, sbuf, sizeof sbuf);
            uint64_t q1 = now_ns();
            access_ns += q1 - q0;
          }
          query_chk = qsum;
          uint64_t f0 = now_ns();
          anjson_free(doc);
          uint64_t f1 = now_ns();
          free_ns += f1 - f0;
          ok++;
        }
      }
      print_round(parse_ns, free_ns, access_ns, 0, ok, root_chk,
                  query_chk, 0, 0);
    }
    free(buf);
    return 0;
  }

  if (strcmp(mode, "writer") == 0) {
    uint32_t wflags = argc > 7 ? (uint32_t)strtoul(argv[7], NULL, 0) : 0;
    size_t err = 0;
    int64_t doc0 = anjson_parse(buf, len, &err);
    if (doc0 <= 0) {
      fprintf(stderr, "writer setup parse failed at %zu\n", err);
      free(buf);
      return 4;
    }
    size_t exp_len = 0;
    int64_t qrc = anjson_doc_write(doc0, wflags, NULL, 0, &exp_len);
    if (qrc != ANJSON_ERR_BUFFER_TOO_SMALL || exp_len == 0) {
      fprintf(stderr, "writer setup size query failed rc=%lld\n", (long long)qrc);
      anjson_free(doc0); free(buf); return 4;
    }
    size_t wcap = len * 8 + 4096;
    if (wcap < exp_len + 1) wcap = exp_len + 1;
    uint8_t *out = (uint8_t *)malloc(wcap);
    if (!out) { anjson_free(doc0); free(buf); return 5; }
    size_t wlen = 0;
    int64_t wrc = anjson_doc_write(doc0, wflags, out, wcap, &wlen);
    if (wrc != 0 || wlen != exp_len) {
      fprintf(stderr, "writer setup write failed rc=%lld len=%zu\n",
              (long long)wrc, wlen);
      free(out); anjson_free(doc0); free(buf); return 4;
    }
    uint64_t exp_hash = fnv_bytes(out, exp_len);
    anjson_free(doc0);
    for (uint64_t i = 0; i < warm; i++) {
      size_t e2 = 0;
      int64_t d = anjson_parse(buf, len, &e2);
      size_t n2 = 0;
      if (d > 0) (void)anjson_doc_write(d, wflags, out, wcap, &n2);
      if (d > 0) anjson_free(d);
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t parse_ns = 0, write_ns = 0, free_ns = 0, ok = 0;
      for (uint64_t i = 0; i < iters; i++) {
        size_t e2 = 0;
        uint64_t t0 = now_ns();
        int64_t d = anjson_parse(buf, len, &e2);
        uint64_t t1 = now_ns();
        size_t n2 = 0;
        int64_t rc = anjson_doc_write(d, wflags, out, wcap, &n2);
        uint64_t t2 = now_ns();
        if (d > 0) anjson_free(d);
        uint64_t t3 = now_ns();
        parse_ns += t1 - t0;
        write_ns += t2 - t1;
        free_ns += t3 - t2;
        if (rc == 0 && n2 == exp_len) ok++;
      }
      if (fnv_bytes(out, exp_len) != exp_hash) {
        fprintf(stderr, "writer output changed\n");
        free(out); free(buf); return 4;
      }
      print_round(parse_ns, free_ns, write_ns, 0, ok, 0, 0, exp_len, exp_hash);
    }
    free(out);
    free(buf);
    return 0;
  }

  if (strcmp(mode, "stringify") == 0) {
    size_t err = 0;
    int64_t doc = anjson_parse(buf, len, &err);
    if (doc <= 0) {
      fprintf(stderr, "stringify setup parse failed at %zu\n", err);
      free(buf);
      return 4;
    }
    /* The C API has no DOM-to-JSON fresh-write function; anjson_minify
     * operates on the original input bytes (validates + strips whitespace
     * and copies the input internally). */
    size_t cap = len + 1;
    uint8_t *out = (uint8_t *)malloc(cap ? cap : 1);
    if (!out) { anjson_free(doc); free(buf); return 5; }
    size_t exp_len = 0;
    int64_t rc = anjson_minify(buf, len, out, cap, &exp_len);
    if (rc != 0) {
      fprintf(stderr, "stringify setup minify failed rc=%lld\n", (long long)rc);
      free(out); anjson_free(doc); free(buf);
      return 4;
    }
    uint64_t exp_hash = fnv_bytes(out, exp_len);
    for (uint64_t i = 0; i < warm; i++) {
      size_t olen = 0;
      (void)anjson_minify(buf, len, out, cap, &olen);
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t write_ns = 0, ok = 0;
      for (uint64_t i = 0; i < iters; i++) {
        size_t olen = 0;
        uint64_t t0 = now_ns();
        int64_t mrc = anjson_minify(buf, len, out, cap, &olen);
        uint64_t t1 = now_ns();
        write_ns += t1 - t0;
        if (mrc == 0 && olen == exp_len) ok++;
      }
      print_round(write_ns, 0, 0, 0, ok, 0, 0, exp_len, exp_hash);
    }
    free(out);
    anjson_free(doc);
    free(buf);
    return 0;
  }

  free(buf);
  return 2;
}
