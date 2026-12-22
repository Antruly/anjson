/* anjson C ABI evidence driver with manifest-driven query paths.
 *
 * Usage:
 *   bench_evidence_anjson parse|access|stringify <file> <queries.tsv>
 *                        [iters] [warmup] [rounds]
 *                        [default|insitu|pool] [pool_bytes]
 *   bench_evidence_anjson doc_write_compact|doc_write_pretty|mut_parse_modify|mut_build <file>
 *                        <queries.tsv> [iters] [warmup] [rounds]
 *   bench_evidence_anjson poolmin <file>
 *   bench_evidence_anjson mem <file> [default|baseline|native|insitu|pool]
 *                        [pool_bytes]
 *
 * Timed rounds print 9 space-separated integers:
 *   parse_ns free_ns access_ns copy_ns ok root_chk query_chk out_len out_hash
 * For stringify the parse_ns column carries the timed anjson_minify() write
 * time, matching the existing bench_corpora convention; free_ns is 0 because
 * the output buffer is caller-owned and reused.
 * For insitu the per-iteration mutable input copy is timed in copy_ns and
 * excluded from parse_ns, matching the yyjson-insitu driver.  For pool the
 * pool handle is initialized inside the timed parse step (like
 * yyjson_alc_pool_init in the yyjson driver) and parse/free use that arena.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "anjson.h"
#include "evidence_spec.h"

#define EVIDENCE_INSITU_PAD 4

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

static uint64_t run_queries(int64_t doc, const EvidenceQueryList *qs,
                            uint8_t *sbuf, size_t scap) {
  uint64_t h = EVIDENCE_FNV_OFFSET;
  for (size_t i = 0; i < qs->count; i++) {
    const EvidenceQuery *q = &qs->items[i];
    size_t plen = strlen(q->path);
    const uint8_t *path = (const uint8_t *)q->path;
    switch (q->kind) {
      case EQ_TYPE: {
        uint32_t v = anjson_path_type(doc, path, plen);
        h = evidence_fnv_mix_u64(h, (uint64_t)v);
        break;
      }
      case EQ_LEN: {
        int64_t v = anjson_path_len(doc, path, plen);
        h = evidence_fnv_mix_u64(h, (uint64_t)v);
        break;
      }
      case EQ_U64: {
        uint64_t v = anjson_path_u64(doc, path, plen,
                                     EVIDENCE_Q_U64_FALLBACK);
        h = evidence_fnv_mix_u64(h, v);
        break;
      }
      case EQ_I64: {
        int64_t v = anjson_path_i64(doc, path, plen,
                                    EVIDENCE_Q_I64_FALLBACK);
        h = evidence_fnv_mix_u64(h, (uint64_t)v);
        break;
      }
      case EQ_F64: {
        double v = anjson_path_f64(doc, path, plen,
                                   EVIDENCE_Q_F64_FALLBACK);
        h = evidence_fnv_mix_u64(h, evidence_f64_contrib(v));
        break;
      }
      case EQ_BOOL: {
        bool v = anjson_path_bool(doc, path, plen, q->bool_fallback != 0);
        h = evidence_fnv_mix_u64(h, v ? 1u : 0u);
        break;
      }
      case EQ_STRING: {
        size_t n = 0;
        int64_t rc = anjson_path_string(doc, path, plen, sbuf, scap, &n);
        const uint8_t *p;
        size_t len;
        if (rc == 0) {
          p = sbuf;
          len = n;
        } else {
          p = (const uint8_t *)EVIDENCE_QUERY_STRING_FALLBACK;
          len = strlen(EVIDENCE_QUERY_STRING_FALLBACK);
        }
        h = evidence_fnv_mix_u64(h, (uint64_t)len);
        h = evidence_fnv_mix_bytes(h, p, len);
        break;
      }
    }
  }
  return h;
}

static int variant_kind(const char *v) {
  if (strcmp(v, "insitu") == 0) return 1;
  if (strcmp(v, "pool") == 0) return 2;
  return 0;
}

static int pool_try(const uint8_t *buf, size_t len, uint8_t *pbuf,
                    size_t psize) {
  anjson_pool pool = anjson_pool_init(pbuf, psize);
  if (pool <= 0) return 0;
  anjson_parse_error err;
  err.code = 0;
  err.offset = 0;
  int64_t doc = anjson_pool_parse(pool, buf, len, 0, &err);
  int ok = doc > 0;
  if (ok) anjson_free(doc);
  anjson_pool_free(pool);
  return ok;
}

static int mode_poolmin(const char *file) {
  size_t len = 0;
  uint8_t *buf = read_file(file, &len);
  if (!buf) return 3;
  size_t probe = len * 2 + 65536;
  if (probe < 512) probe = 512;
  size_t cap = 0;
  uint8_t *pbuf = NULL;
  for (;;) {
    if (probe > cap) {
      uint8_t *nb = (uint8_t *)realloc(pbuf, probe);
      if (!nb) { free(pbuf); free(buf); return 4; }
      pbuf = nb;
      cap = probe;
    }
    if (pool_try(buf, len, pbuf, probe)) break;
    if (probe > (512ull << 20)) {
      free(pbuf);
      free(buf);
      return 5;
    }
    probe *= 2;
  }
  size_t lo = 512, hi = probe;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (pool_try(buf, len, pbuf, mid)) hi = mid;
    else lo = mid + 1;
  }
  printf("min_pool_bytes %zu\n", lo);
  free(pbuf);
  free(buf);
  return 0;
}

static int run_mem(const char *corpus, const char *file, const char *variant,
                   size_t pool_bytes) {
  int kind = variant_kind(variant);
  if (kind == 2 && pool_bytes == 0) {
    fprintf(stderr, "mem pool requires pool_bytes\n");
    return 2;
  }
  long rss_start = evidence_read_vmrss_kb();
  size_t len = 0;
  uint8_t *buf = read_file(file, &len);
  if (!buf) return 3;
  long rss_input = evidence_read_vmrss_kb();
  uint8_t *mbuf = NULL;
  uint8_t *pbuf = NULL;
  long rss_copy = -1, rss_pool = -1;
  if (kind == 1) {
    mbuf = (uint8_t *)malloc(len + EVIDENCE_INSITU_PAD + 1);
    if (!mbuf) { free(buf); return 4; }
    memcpy(mbuf, buf, len);
    memset(mbuf + len, 0, EVIDENCE_INSITU_PAD + 1);
    rss_copy = evidence_read_vmrss_kb();
  } else if (kind == 2) {
    pbuf = (uint8_t *)malloc(pool_bytes);
    if (!pbuf) { free(buf); return 4; }
    rss_pool = evidence_read_vmrss_kb();
  }
  anjson_parse_error aerr;
  aerr.code = 0;
  aerr.offset = 0;
  size_t parse_err = 0;
  anjson_pool pool = 0;
  int64_t doc = 0;
  if (kind == 1) {
    doc = anjson_parse_insitu(mbuf, len, 0, &aerr);
    parse_err = aerr.offset;
  } else if (kind == 2) {
    pool = anjson_pool_init(pbuf, pool_bytes);
    if (pool > 0) doc = anjson_pool_parse(pool, buf, len, 0, &aerr);
    else aerr.code = ANJSON_ERR_INVALID_ARGUMENT;
    parse_err = aerr.offset;
  } else {
    size_t err = 0;
    doc = anjson_parse(buf, len, &err);
    parse_err = err;
  }
  long rss_hold = evidence_read_vmrss_kb();
  uint32_t typ = 0;
  int64_t root_len = -1;
  if (doc > 0) {
    typ = anjson_type(doc);
    root_len = anjson_path_len(doc, (const uint8_t *)"", 0);
  }
  if (doc > 0) anjson_free(doc);
  if (pool > 0) anjson_pool_free(pool);
  long rss_after = evidence_read_vmrss_kb();
  free(mbuf);
  free(pbuf);
  free(buf);
  long rss_after_buf = evidence_read_vmrss_kb();
  printf("backend=anjson variant=%s corpus=%s bytes=%zu "
         "rss_start_kb=%ld rss_input_kb=%ld ",
         kind == 0 ? "baseline" : variant, corpus, len, rss_start,
         rss_input);
  if (kind == 1) printf("rss_copy_kb=%ld ", rss_copy);
  if (kind == 2) printf("rss_pool_alloc_kb=%ld pool_bytes=%zu ", rss_pool,
                        pool_bytes);
  printf("rss_hold_kb=%ld rss_after_kb=%ld rss_after_buf_free_kb=%ld "
         "root_type=%u root_len=%lld parse_ok=%d error_offset=%zu\n",
         rss_hold, rss_after, rss_after_buf, typ, (long long)root_len,
         doc > 0 ? 1 : 0, parse_err);
  return doc > 0 ? 0 : 1;
}


/* ---- mutable DOM probe workloads ---- */

static int mut_probe_doc(int64_t doc) {
  if (doc <= 0) return -1;
  int64_t root = anjson_mut_get_root(doc);
  if (root <= 0) return -1;
  uint32_t t = anjson_mut_get_type(root);
  static const uint8_t kprobe[] = "anjson_probe";
  static const uint8_t kn[] = "n";
  static const uint8_t ks[] = "s";
  static const uint8_t ka[] = "a";
  static const uint8_t vs[] = "probe";
  if (t == 7) {
    int64_t o = anjson_mut_obj_add_obj(doc, root, kprobe, sizeof(kprobe) - 1);
    if (o <= 0) return -2;
    if (anjson_mut_obj_add_i64(doc, o, kn, 1, 12345) != 0) return -2;
    if (anjson_mut_obj_add_string(doc, o, ks, 1, vs, 5) != 0) return -2;
    int64_t a = anjson_mut_obj_add_arr(doc, o, ka, 1);
    if (a <= 0) return -2;
    if (anjson_mut_arr_add_i64(doc, a, 1) != 0) return -2;
    if (anjson_mut_arr_add_i64(doc, a, 2) != 0) return -2;
    if (anjson_mut_arr_add_i64(doc, a, 3) != 0) return -2;
    int64_t old = anjson_mut_arr_set(a, 1, anjson_mut_new_i64(doc, 99));
    (void)old;
    if (anjson_mut_arr_insert(a, 0, anjson_mut_new_i64(doc, 7)) != 0) return -2;
    int64_t rem = anjson_mut_arr_remove(a, 2);
    (void)rem;
  } else if (t == 6) {
    if (anjson_mut_arr_add_i64(doc, root, 12345) != 0) return -2;
    if (anjson_mut_arr_add_string(doc, root, vs, 5) != 0) return -2;
  }
  return 0;
}

static char mut_build_keys[50][8];
static char mut_build_vals[50][64];
static char mut_build_lines[50][64];

static void mut_build_init_tables(void) {
  for (int i = 0; i < 50; i++) {
    snprintf(mut_build_keys[i], sizeof mut_build_keys[i], "k%02d", i);
    snprintf(mut_build_vals[i], sizeof mut_build_vals[i], "value_%d", i);
    snprintf(mut_build_lines[i], sizeof mut_build_lines[i], "line\nbreak_%d", i);
  }
}

static int64_t mut_build_doc(void) {
  int64_t doc = anjson_mut_new();
  if (doc <= 0) return 0;
  int64_t root = anjson_mut_new_obj(doc);
  if (root <= 0 || anjson_mut_set_root(doc, root) != 0) {
    anjson_mut_free(doc);
    return 0;
  }
  for (int i = 0; i < 50; i++) {
    const char *key = mut_build_keys[i];
    int kl = (int)strlen(key);
    const uint8_t *kp = (const uint8_t *)key;
    int rc = 0;
    switch (i % 10) {
      case 0: rc = (int)anjson_mut_obj_add_i64(doc, root, kp, (size_t)kl,
                                           (int64_t)i * 100 - 500); break;
      case 1: {
        const char *val = mut_build_vals[i];
        int vl = (int)strlen(val);
        rc = (int)anjson_mut_obj_add_string(doc, root, kp, (size_t)kl,
                                        (const uint8_t *)val, (size_t)vl);
        break;
      }
      case 2: rc = (int)anjson_mut_obj_add_bool(doc, root, kp, (size_t)kl,
                                            (i & 1) != 0); break;
      case 3: rc = (int)anjson_mut_obj_add_u64(doc, root, kp, (size_t)kl,
                                           10000000000000000000ull + (uint64_t)i); break;
      case 4: rc = (int)anjson_mut_obj_add_f64(doc, root, kp, (size_t)kl,
                                           (double)i + 0.5); break;
      case 5: {
        int64_t a = anjson_mut_obj_add_arr(doc, root, kp, (size_t)kl);
        if (a > 0 && anjson_mut_arr_add_i64(doc, a, i) == 0 &&
            anjson_mut_arr_add_i64(doc, a, i + 1) == 0 &&
            anjson_mut_arr_add_i64(doc, a, i + 2) == 0) rc = 0; else rc = -1;
        break;
      }
      case 6: {
        int64_t o = anjson_mut_obj_add_obj(doc, root, kp, (size_t)kl);
        static const uint8_t kx[] = "x", ky[] = "y", sy[] = "s";
        if (o > 0 && anjson_mut_obj_add_i64(doc, o, kx, 1, i) == 0 &&
            anjson_mut_obj_add_string(doc, o, ky, 1, sy, 1) == 0) rc = 0; else rc = -1;
        break;
      }
      case 7: rc = (int)anjson_mut_obj_add_null(doc, root, kp, (size_t)kl); break;
      case 8: {
        const char *val = mut_build_lines[i];
        int vl = (int)strlen(val);
        rc = (int)anjson_mut_obj_add_string(doc, root, kp, (size_t)kl,
                                        (const uint8_t *)val, (size_t)vl);
        break;
      }
      default: rc = (int)anjson_mut_obj_add_i64(doc, root, kp, (size_t)kl,
                                            -(int64_t)i); break;
    }
    if (rc != 0) { anjson_mut_free(doc); return 0; }
  }
  static const uint8_t k05[] = "k05", k15[] = "k15", k26[] = "k26";
  static const uint8_t kx2[] = "z", ktail[] = "tail", vtail[] = "done";
  int64_t rm = anjson_mut_obj_remove(root, k05, 3);
  (void)rm;
  int64_t arr5 = anjson_mut_obj_add_arr(doc, root, k05, 3);
  if (arr5 <= 0 ||
      anjson_mut_arr_add_i64(doc, arr5, 111) != 0 ||
      anjson_mut_arr_add_i64(doc, arr5, 222) != 0) {
    anjson_mut_free(doc); return 0;
  }
  int64_t arr15 = anjson_mut_obj_get(root, k15, 3);
  if (arr15 <= 0) { anjson_mut_free(doc); return 0; }
  int64_t old = anjson_mut_arr_set(arr15, 1, anjson_mut_new_i64(doc, 777));
  (void)old;
  if (anjson_mut_arr_append(arr15, anjson_mut_new_i64(doc, 888)) != 0 ||
      anjson_mut_arr_insert(arr15, 0, anjson_mut_new_i64(doc, 111)) != 0) {
    anjson_mut_free(doc); return 0;
  }
  int64_t obj26 = anjson_mut_obj_get(root, k26, 3);
  if (obj26 <= 0 || anjson_mut_obj_add_i64(doc, obj26, kx2, 1, 99) != 0 ||
      anjson_mut_obj_add_string(doc, root, ktail, 4, vtail, 4) != 0) {
    anjson_mut_free(doc); return 0;
  }
  return doc;
}

static int run_mut_build(uint64_t iters, uint64_t warm, uint64_t rounds) {
  mut_build_init_tables();
  int64_t d0 = mut_build_doc();
  if (d0 <= 0) return 4;
  size_t exp_len = 0;
  int64_t qrc = anjson_mut_write(d0, 0, NULL, 0, &exp_len);
  if (qrc != ANJSON_ERR_BUFFER_TOO_SMALL || exp_len == 0) {
    anjson_mut_free(d0); return 4;
  }
  size_t cap = exp_len + 65536;
  uint8_t *out = (uint8_t *)malloc(cap);
  if (!out) { anjson_mut_free(d0); return 5; }
  size_t n0 = 0;
  if (anjson_mut_write(d0, 0, out, cap, &n0) != 0 || n0 != exp_len) {
    free(out); anjson_mut_free(d0); return 4;
  }
  uint64_t exp_hash = evidence_fnv_bytes(out, exp_len);
  anjson_mut_free(d0);
  for (uint64_t i = 0; i < warm; i++) {
    int64_t d = mut_build_doc();
    size_t n = 0;
    if (d > 0) (void)anjson_mut_write(d, 0, out, cap, &n);
    if (d > 0) anjson_mut_free(d);
  }
  for (uint64_t r = 0; r < rounds; r++) {
    uint64_t build_ns = 0, write_ns = 0, free_ns = 0, ok = 0;
    for (uint64_t i = 0; i < iters; i++) {
      uint64_t t0 = now_ns();
      int64_t d = mut_build_doc();
      uint64_t t1 = now_ns();
      size_t n = 0;
      int64_t rc = d > 0 ? anjson_mut_write(d, 0, out, cap, &n) : -1;
      uint64_t t2 = now_ns();
      if (d > 0) anjson_mut_free(d);
      uint64_t t3 = now_ns();
      build_ns += t1 - t0; write_ns += t2 - t1; free_ns += t3 - t2;
      if (rc == 0 && n == exp_len) ok++;
    }
    if (evidence_fnv_bytes(out, exp_len) != exp_hash) {
      fprintf(stderr, "mut_build output changed\n");
      free(out); return 4;
    }
    print_round(build_ns, free_ns, write_ns, 0, ok, 0, 0, exp_len, exp_hash);
  }
  free(out);
  return 0;
}

int main(int argc, char **argv) {
  if (argc < 3) return 2;
  const char *mode = argv[1];
  const char *file = argv[2];
  if (strcmp(mode, "poolmin") == 0) return mode_poolmin(file);
  if (strcmp(mode, "mem") == 0) {
    const char *variant = argc > 3 ? argv[3] : "default";
    size_t pool_bytes = argc > 4 ? (size_t)strtoull(argv[4], NULL, 10) : 0;
    return run_mem(file, file, variant, pool_bytes);
  }
  if (argc < 4) return 2;
  const char *qfile = argv[3];
  uint64_t iters = argc > 4 ? strtoull(argv[4], NULL, 10) : 10;
  uint64_t warm = argc > 5 ? strtoull(argv[5], NULL, 10) : 2;
  uint64_t rounds = argc > 6 ? strtoull(argv[6], NULL, 10) : 5;
  const char *variant = argc > 7 ? argv[7] : "default";
  size_t pool_bytes = argc > 8 ? (size_t)strtoull(argv[8], NULL, 10) : 0;
  if (iters == 0 || rounds == 0) return 2;
  int kind = variant_kind(variant);
  if (kind == 2 && pool_bytes == 0) {
    fprintf(stderr, "pool variant requires pool_bytes\n");
    return 2;
  }
  if (strcmp(mode, "mut_build") == 0) {
    (void)file; (void)qfile;
    return run_mut_build(iters, warm, rounds);
  }

  size_t len = 0;
  uint8_t *buf = read_file(file, &len);
  if (!buf) return 3;

  if (strcmp(mode, "doc_write_compact") == 0 ||
      strcmp(mode, "doc_write_pretty") == 0) {
    uint32_t wflags = strcmp(mode, "doc_write_pretty") == 0
                          ? ANJSON_WRITE_PRETTY_TWO_SPACES : 0;
    size_t err = 0;
    int64_t d0 = anjson_parse(buf, len, &err);
    if (d0 <= 0) { fprintf(stderr, "doc_write setup parse failed at %zu\n", err);
                   free(buf); return 4; }
    size_t exp_len = 0;
    int64_t qrc = anjson_doc_write(d0, wflags, NULL, 0, &exp_len);
    if (qrc != ANJSON_ERR_BUFFER_TOO_SMALL || exp_len == 0) {
      fprintf(stderr, "doc_write size query failed rc=%lld\n", (long long)qrc);
      anjson_free(d0); free(buf); return 4;
    }
    size_t cap = len * 8 + 4096;
    if (cap < exp_len + 1) cap = exp_len + 1;
    uint8_t *out = (uint8_t *)malloc(cap);
    if (!out) { anjson_free(d0); free(buf); return 5; }
    size_t n0 = 0;
    if (anjson_doc_write(d0, wflags, out, cap, &n0) != 0 || n0 != exp_len) {
      fprintf(stderr, "doc_write setup write failed\n");
      free(out); anjson_free(d0); free(buf); return 4;
    }
    uint64_t exp_hash = evidence_fnv_bytes(out, exp_len);
    anjson_free(d0);
    for (uint64_t i = 0; i < warm; i++) {
      size_t e2 = 0;
      int64_t d = anjson_parse(buf, len, &e2);
      size_t n2 = 0;
      if (d > 0) (void)anjson_doc_write(d, wflags, out, cap, &n2);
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
        int64_t rc = d > 0 ? anjson_doc_write(d, wflags, out, cap, &n2) : -1;
        uint64_t t2 = now_ns();
        if (d > 0) anjson_free(d);
        uint64_t t3 = now_ns();
        parse_ns += t1 - t0; write_ns += t2 - t1; free_ns += t3 - t2;
        if (rc == 0 && n2 == exp_len) ok++;
      }
      if (evidence_fnv_bytes(out, exp_len) != exp_hash) {
        fprintf(stderr, "doc_write output changed\n");
        free(out); free(buf); return 4;
      }
      print_round(parse_ns, free_ns, write_ns, 0, ok, 0, 0, exp_len, exp_hash);
    }
    free(out); free(buf);
    return 0;
  }

  if (strcmp(mode, "mut_parse_modify") == 0) {
    size_t err = 0;
    int64_t d0 = anjson_mut_parse(buf, len, &err);
    if (d0 <= 0 || mut_probe_doc(d0) != 0) {
      fprintf(stderr, "mut_parse setup failed at %zu\n", err);
      if (d0 > 0) anjson_mut_free(d0);
      free(buf); return 4;
    }
    size_t exp_len = 0;
    int64_t qrc = anjson_mut_write(d0, 0, NULL, 0, &exp_len);
    if (qrc != ANJSON_ERR_BUFFER_TOO_SMALL || exp_len == 0) {
      anjson_mut_free(d0); free(buf); return 4;
    }
    size_t mcap = len * 8 + 4096;
    if (mcap < exp_len + 65536) mcap = exp_len + 65536;
    uint8_t *out = (uint8_t *)malloc(mcap);
    if (!out) { anjson_mut_free(d0); free(buf); return 5; }
    size_t n0 = 0;
    if (anjson_mut_write(d0, 0, out, mcap, &n0) != 0 || n0 != exp_len) {
      free(out); anjson_mut_free(d0); free(buf); return 4;
    }
    uint64_t exp_hash = evidence_fnv_bytes(out, exp_len);
    anjson_mut_free(d0);
    for (uint64_t i = 0; i < warm; i++) {
      size_t e2 = 0;
      int64_t d = anjson_mut_parse(buf, len, &e2);
      if (d > 0) (void)mut_probe_doc(d);
      size_t n2 = 0;
      if (d > 0) (void)anjson_mut_write(d, 0, out, mcap, &n2);
      if (d > 0) anjson_mut_free(d);
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t build_ns = 0, write_ns = 0, free_ns = 0, ok = 0;
      for (uint64_t i = 0; i < iters; i++) {
        size_t e2 = 0;
        uint64_t t0 = now_ns();
        int64_t d = anjson_mut_parse(buf, len, &e2);
        int pr = d > 0 ? mut_probe_doc(d) : -1;
        uint64_t t1 = now_ns();
        size_t n2 = 0;
        int64_t rc = (d > 0 && pr == 0)
                         ? anjson_mut_write(d, 0, out, mcap, &n2) : -1;
        uint64_t t2 = now_ns();
        if (d > 0) anjson_mut_free(d);
        uint64_t t3 = now_ns();
        build_ns += t1 - t0; write_ns += t2 - t1; free_ns += t3 - t2;
        if (rc == 0 && n2 == exp_len) ok++;
      }
      if (evidence_fnv_bytes(out, exp_len) != exp_hash) {
        fprintf(stderr, "mut_parse output changed\n");
        free(out); free(buf); return 4;
      }
      print_round(build_ns, free_ns, write_ns, 0, ok, 0, 0, exp_len, exp_hash);
    }
    free(out); free(buf);
    return 0;
  }

  if (strcmp(mode, "parse") == 0 || strcmp(mode, "access") == 0) {
    int access = strcmp(mode, "access") == 0;
    EvidenceQueryList qs;
    if (evidence_load_queries(qfile, &qs) != 0) {
      free(buf);
      return 2;
    }
    uint8_t mbuf_storage[1];
    uint8_t *mbuf = mbuf_storage;
    uint8_t *pbuf = NULL;
    if (kind == 1) {
      mbuf = (uint8_t *)malloc(len + EVIDENCE_INSITU_PAD + 1);
      if (!mbuf) { evidence_free_queries(&qs); free(buf); return 4; }
      memset(mbuf, 0, len + EVIDENCE_INSITU_PAD + 1);
    } else if (kind == 2) {
      pbuf = (uint8_t *)malloc(pool_bytes);
      if (!pbuf) { evidence_free_queries(&qs); free(buf); return 4; }
    }
    uint8_t sbuf[8192];

    for (uint64_t i = 0; i < warm; i++) {
      anjson_parse_error aerr;
      aerr.code = 0;
      aerr.offset = 0;
      int64_t doc = 0;
      if (kind == 1) {
        memcpy(mbuf, buf, len);
        memset(mbuf + len, 0, EVIDENCE_INSITU_PAD);
        doc = anjson_parse_insitu(mbuf, len, 0, &aerr);
      } else if (kind == 2) {
        anjson_pool pool = anjson_pool_init(pbuf, pool_bytes);
        if (pool > 0) doc = anjson_pool_parse(pool, buf, len, 0, &aerr);
      } else {
        size_t err = 0;
        doc = anjson_parse(buf, len, &err);
      }
      if (doc > 0) {
        if (access) (void)run_queries(doc, &qs, sbuf, sizeof sbuf);
        anjson_free(doc);
      }
    }

    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t parse_ns = 0, free_ns = 0, access_ns = 0, copy_ns = 0;
      uint64_t ok = 0, root_chk = 0, query_chk = 0;
      for (uint64_t i = 0; i < iters; i++) {
        anjson_parse_error aerr;
        aerr.code = 0;
        aerr.offset = 0;
        int64_t doc = 0;
        if (kind == 1) {
          uint64_t c0 = now_ns();
          memcpy(mbuf, buf, len);
          memset(mbuf + len, 0, EVIDENCE_INSITU_PAD);
          uint64_t c1 = now_ns();
          copy_ns += c1 - c0;
          doc = anjson_parse_insitu(mbuf, len, 0, &aerr);
          uint64_t p1 = now_ns();
          parse_ns += p1 - c1;
        } else if (kind == 2) {
          uint64_t p0 = now_ns();
          anjson_pool pool = anjson_pool_init(pbuf, pool_bytes);
          if (pool > 0) doc = anjson_pool_parse(pool, buf, len, 0, &aerr);
          uint64_t p1 = now_ns();
          parse_ns += p1 - p0;
        } else {
          size_t err = 0;
          uint64_t t0 = now_ns();
          doc = anjson_parse(buf, len, &err);
          uint64_t t1 = now_ns();
          parse_ns += t1 - t0;
        }
        if (doc > 0) {
          uint32_t rt = anjson_type(doc);
          int64_t rl = anjson_path_len(doc, (const uint8_t *)"", 0);
          root_chk = evidence_root_checksum(rt, rl);
          uint64_t qsum = 0;
          if (access) {
            uint64_t q0 = now_ns();
            qsum = run_queries(doc, &qs, sbuf, sizeof sbuf);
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
      print_round(parse_ns, free_ns, access_ns, copy_ns, ok, root_chk,
                  query_chk, 0, 0);
    }
    evidence_free_queries(&qs);
    if (kind == 1) free(mbuf);
    if (kind == 2) free(pbuf);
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
     * validates and strips whitespace from the original input bytes. */
    size_t cap = len + 1;
    uint8_t *out = (uint8_t *)malloc(cap ? cap : 1);
    if (!out) { anjson_free(doc); free(buf); return 5; }
    size_t exp_len = 0;
    int64_t rc = anjson_minify(buf, len, out, cap, &exp_len);
    if (rc != 0) {
      fprintf(stderr, "stringify setup minify failed rc=%lld\n",
              (long long)rc);
      free(out); anjson_free(doc); free(buf);
      return 4;
    }
    uint64_t exp_hash = evidence_fnv_bytes(out, exp_len);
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
