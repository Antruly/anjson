/* yyjson 0.13.0 evidence driver with manifest-driven query paths.
 *
 * Usage:
 *   bench_evidence_yyjson parse|access|stringify|stringify_pretty <file>
 *                         <queries.tsv> [iters] [warmup] [rounds]
 *                         [default|insitu|pool] [pool_bytes]
 *   bench_evidence_yyjson poolmin <file>
 *   bench_evidence_yyjson mem <file> <default|insitu|pool> [pool_bytes]
 *
 * Timed rounds print 9 integers:
 *   parse_ns free_ns access_ns copy_ns ok root_chk query_chk out_len out_hash
 * For stringify modes the parse_ns column carries write time (yyjson_write /
 * yyjson_write with YYJSON_WRITE_PRETTY_TWO_SPACES) and free_ns carries
 * free() of the returned buffer.  For insitu the per-iteration input copy is
 * reported in copy_ns and excluded from parse_ns, matching bench_corpora.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "yyjson.h"
#include "evidence_spec.h"

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static char *read_file_padded(const char *path, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long sz = ftell(f);
  if (sz < 0) { fclose(f); return NULL; }
  if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
  size_t len = (size_t)sz;
  char *buf = (char *)malloc(len + YYJSON_PADDING_SIZE + 1);
  if (!buf) { fclose(f); return NULL; }
  if (len > 0 && fread(buf, 1, len, f) != len) {
    free(buf);
    fclose(f);
    return NULL;
  }
  fclose(f);
  memset(buf + len, 0, YYJSON_PADDING_SIZE + 1);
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

static yyjson_val *resolve_path(yyjson_val *root, const char *path) {
  if (!root || !path) return NULL;
  size_t plen = strlen(path);
  size_t i = 0;
  yyjson_val *cur = root;
  while (i < plen) {
    while (i < plen && path[i] == '/') i++;
    if (i >= plen) break;
    size_t start = i;
    while (i < plen && path[i] != '/') i++;
    size_t seg_len = i - start;
    if (!cur) return NULL;
    if (yyjson_is_obj(cur)) {
      cur = yyjson_obj_getn(cur, path + start, seg_len);
    } else if (yyjson_is_arr(cur)) {
      if (seg_len == 0) return NULL;
      size_t idx = 0;
      for (size_t k = 0; k < seg_len; k++) {
        uint8_t c = (uint8_t)path[start + k];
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

static int64_t root_len_of(const yyjson_val *root) {
  if (!root) return -1;
  if (yyjson_is_obj(root)) return (int64_t)yyjson_obj_size(root);
  if (yyjson_is_arr(root)) return (int64_t)yyjson_arr_size(root);
  return -1;
}

static uint64_t run_queries(yyjson_val *root, const EvidenceQueryList *qs) {
  uint64_t h = EVIDENCE_FNV_OFFSET;
  for (size_t i = 0; i < qs->count; i++) {
    const EvidenceQuery *q = &qs->items[i];
    yyjson_val *v = resolve_path(root, q->path);
    switch (q->kind) {
      case EQ_TYPE: {
        uint32_t t = type_code(v);
        h = evidence_fnv_mix_u64(h, (uint64_t)t);
        break;
      }
      case EQ_LEN: {
        int64_t len = -1;
        if (v != NULL) {
          if (yyjson_is_arr(v)) len = (int64_t)yyjson_arr_size(v);
          else if (yyjson_is_obj(v)) len = (int64_t)yyjson_obj_size(v);
        }
        h = evidence_fnv_mix_u64(h, (uint64_t)len);
        break;
      }
      case EQ_U64: {
        uint64_t val = EVIDENCE_Q_U64_FALLBACK;
        if (v != NULL) {
          if (yyjson_is_uint(v)) val = yyjson_get_uint(v);
          else if (yyjson_is_sint(v)) {
            int64_t s = yyjson_get_sint(v);
            if (s >= 0) val = (uint64_t)s;
          }
        }
        h = evidence_fnv_mix_u64(h, val);
        break;
      }
      case EQ_I64: {
        int64_t val = EVIDENCE_Q_I64_FALLBACK;
        if (v != NULL) {
          if (yyjson_is_sint(v)) val = yyjson_get_sint(v);
          else if (yyjson_is_uint(v)) {
            uint64_t u = yyjson_get_uint(v);
            if (u <= (uint64_t)INT64_MAX) val = (int64_t)u;
          }
        }
        h = evidence_fnv_mix_u64(h, (uint64_t)val);
        break;
      }
      case EQ_F64: {
        double d = EVIDENCE_Q_F64_FALLBACK;
        if (v != NULL) {
          if (yyjson_is_real(v)) d = yyjson_get_real(v);
          else if (yyjson_is_uint(v)) d = (double)yyjson_get_uint(v);
          else if (yyjson_is_sint(v)) d = (double)yyjson_get_sint(v);
        }
        h = evidence_fnv_mix_u64(h, evidence_f64_contrib(d));
        break;
      }
      case EQ_BOOL: {
        int b = q->bool_fallback ? 1 : 0;
        if (v != NULL && yyjson_is_bool(v)) b = yyjson_get_bool(v) ? 1 : 0;
        h = evidence_fnv_mix_u64(h, (uint64_t)b);
        break;
      }
      case EQ_STRING: {
        const uint8_t *p = (const uint8_t *)EVIDENCE_QUERY_STRING_FALLBACK;
        size_t len = strlen(EVIDENCE_QUERY_STRING_FALLBACK);
        if (v != NULL && yyjson_is_str(v)) {
          p = (const uint8_t *)yyjson_get_str(v);
          len = yyjson_get_len(v);
        }
        h = evidence_fnv_mix_u64(h, (uint64_t)len);
        h = evidence_fnv_mix_bytes(h, p, len);
        break;
      }
    }
  }
  return h;
}

static int pool_try(const char *buf, size_t len, void *pbuf, size_t psize) {
  yyjson_alc alc;
  if (!yyjson_alc_pool_init(&alc, pbuf, psize)) return 0;
  yyjson_read_err err;
  err.code = 0; err.msg = ""; err.pos = 0;
  yyjson_doc *doc = yyjson_read_opts((char *)buf, len, 0, &alc, &err);
  if (!doc) return 0;
  yyjson_doc_free(doc);
  return 1;
}

static int mode_poolmin(const char *file) {
  size_t len = 0;
  char *buf = read_file_padded(file, &len);
  if (!buf) return 3;
  size_t cap = 0;
  char *pbuf = NULL;
  size_t probe = len * 2 + 65536;
  if (probe < 128) probe = 128;
  for (;;) {
    if (probe > cap) {
      char *nb = (char *)realloc(pbuf, probe);
      if (!nb) { free(pbuf); free(buf); return 4; }
      pbuf = nb;
      cap = probe;
    }
    if (pool_try(buf, len, pbuf, probe)) break;
    if (probe > (512ull << 20)) {
      free(pbuf); free(buf); return 5;
    }
    probe *= 2;
  }
  size_t lo = 128, hi = probe;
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

static int parse_variant(const char *variant, char *buf, size_t len,
                         char *mbuf, yyjson_alc *alc, void *pbuf,
                         size_t pool_bytes, yyjson_doc **out,
                         yyjson_read_err *err) {
  if (strcmp(variant, "insitu") == 0) {
    memcpy(mbuf, buf, len);
    memset(mbuf + len, 0, YYJSON_PADDING_SIZE);
    *out = yyjson_read_opts(mbuf, len, YYJSON_READ_INSITU, NULL, err);
  } else if (strcmp(variant, "pool") == 0) {
    if (alc != NULL && pbuf != NULL) {
      if (!yyjson_alc_pool_init(alc, pbuf, pool_bytes)) {
        *out = NULL;
        return 0;
      }
      *out = yyjson_read_opts(buf, len, 0, alc, err);
    } else {
      *out = NULL;
      return 0;
    }
  } else {
    *out = yyjson_read_opts(buf, len, 0, NULL, err);
  }
  return 1;
}

static int run_mem(const char *corpus, const char *file, const char *variant,
                   size_t pool_bytes) {
  long rss_start = evidence_read_vmrss_kb();
  size_t len = 0;
  char *buf = read_file_padded(file, &len);
  if (!buf) return 3;
  long rss_input = evidence_read_vmrss_kb();
  char *mbuf = NULL;
  char *pbuf = NULL;
  long rss_copy = -1, rss_pool = -1;
  if (strcmp(variant, "insitu") == 0) {
    mbuf = (char *)malloc(len + YYJSON_PADDING_SIZE + 1);
    if (!mbuf) { free(buf); return 4; }
    memcpy(mbuf, buf, len);
    memset(mbuf + len, 0, YYJSON_PADDING_SIZE + 1);
    rss_copy = evidence_read_vmrss_kb();
  } else if (strcmp(variant, "pool") == 0) {
    if (pool_bytes == 0) {
      fprintf(stderr, "mem pool requires pool_bytes\n");
      free(buf);
      return 2;
    }
    pbuf = (char *)malloc(pool_bytes);
    if (!pbuf) { free(buf); return 4; }
    rss_pool = evidence_read_vmrss_kb();
  }
  yyjson_read_err err;
  err.code = 0; err.msg = ""; err.pos = 0;
  yyjson_doc *doc = NULL;
  yyjson_alc alc;
  if (!parse_variant(variant, buf, len, mbuf, &alc, pbuf, pool_bytes,
                     &doc, &err)) {
    fprintf(stderr, "variant setup failed\n");
    free(mbuf); free(pbuf); free(buf);
    return 4;
  }
  long rss_hold = evidence_read_vmrss_kb();
  uint32_t typ = 0;
  int64_t root_len = -1;
  if (doc) {
    yyjson_val *root = yyjson_doc_get_root(doc);
    typ = type_code(root);
    root_len = root_len_of(root);
  }
  if (doc) yyjson_doc_free(doc);
  long rss_after = evidence_read_vmrss_kb();
  free(mbuf);
  free(pbuf);
  free(buf);
  long rss_after_buf = evidence_read_vmrss_kb();
  printf("backend=yyjson variant=%s corpus=%s bytes=%zu "
         "rss_start_kb=%ld rss_input_kb=%ld ",
         variant, corpus, len, rss_start, rss_input);
  if (strcmp(variant, "insitu") == 0) printf("rss_copy_kb=%ld ", rss_copy);
  if (strcmp(variant, "pool") == 0) {
    printf("rss_pool_alloc_kb=%ld pool_bytes=%zu ", rss_pool, pool_bytes);
  }
  printf("rss_hold_kb=%ld rss_after_kb=%ld rss_after_buf_free_kb=%ld "
         "root_type=%u root_len=%lld parse_ok=%d error_offset=%zu\n",
         rss_hold, rss_after, rss_after_buf, typ, (long long)root_len,
         doc != NULL ? 1 : 0, doc != NULL ? (size_t)0 : err.pos);
  return doc != NULL ? 0 : 1;
}


/* ---- mutable DOM probe workloads ---- */

static int y_obj_add_copied(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                            const char *key, yyjson_mut_val *val) {
  if (!val) return 0;
  yyjson_mut_val *k = yyjson_mut_strcpy(doc, key);
  return k && yyjson_mut_obj_add(obj, k, val);
}

static int y_mut_probe(yyjson_mut_doc *md) {
  if (!md) return -1;
  yyjson_mut_val *root = yyjson_mut_doc_get_root(md);
  if (!root) return -1;
  if (yyjson_mut_is_obj(root)) {
    yyjson_mut_val *o = yyjson_mut_obj(md);
    if (!o || !y_obj_add_copied(md, root, "anjson_probe", o)) return -2;
    if (!y_obj_add_copied(md, o, "n", yyjson_mut_sint(md, 12345))) return -2;
    if (!y_obj_add_copied(md, o, "s", yyjson_mut_strcpy(md, "probe"))) return -2;
    yyjson_mut_val *a = yyjson_mut_arr(md);
    if (!a || !y_obj_add_copied(md, o, "a", a)) return -2;
    if (!yyjson_mut_arr_add_sint(md, a, 1) ||
        !yyjson_mut_arr_add_sint(md, a, 2) ||
        !yyjson_mut_arr_add_sint(md, a, 3)) return -2;
    (void)yyjson_mut_arr_replace(a, 1, yyjson_mut_sint(md, 99));
    if (!yyjson_mut_arr_insert(a, yyjson_mut_sint(md, 7), 0)) return -2;
    (void)yyjson_mut_arr_remove(a, 2);
  } else if (yyjson_mut_is_arr(root)) {
    if (!yyjson_mut_arr_add_sint(md, root, 12345)) return -2;
    if (!yyjson_mut_arr_add_strcpy(md, root, "probe")) return -2;
  }
  return 0;
}

static char y_build_keys[50][8];
static char y_build_vals[50][64];
static char y_build_lines[50][64];

static void y_build_init_tables(void) {
  for (int i = 0; i < 50; i++) {
    snprintf(y_build_keys[i], sizeof y_build_keys[i], "k%02d", i);
    snprintf(y_build_vals[i], sizeof y_build_vals[i], "value_%d", i);
    snprintf(y_build_lines[i], sizeof y_build_lines[i], "line\nbreak_%d", i);
  }
}

static yyjson_mut_doc *y_mut_build_doc(void) {
  yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
  if (!doc) return NULL;
  yyjson_mut_val *root = yyjson_mut_obj(doc);
  if (!root) { yyjson_mut_doc_free(doc); return NULL; }
  yyjson_mut_doc_set_root(doc, root);
  for (int i = 0; i < 50; i++) {
    const char *key = y_build_keys[i];
    yyjson_mut_val *v = NULL;
    switch (i % 10) {
      case 0: v = yyjson_mut_sint(doc, (int64_t)i * 100 - 500); break;
      case 1: {
        const char *val = y_build_vals[i];
        int vl = (int)strlen(val);
        v = yyjson_mut_strncpy(doc, val, (size_t)vl);
        break;
      }
      case 2: v = yyjson_mut_bool(doc, (i & 1) != 0); break;
      case 3: v = yyjson_mut_uint(doc, 10000000000000000000ull + (uint64_t)i); break;
      case 4: v = yyjson_mut_real(doc, (double)i + 0.5); break;
      case 5: {
        yyjson_mut_val *a = yyjson_mut_arr(doc);
        if (a && yyjson_mut_arr_add_sint(doc, a, i) &&
            yyjson_mut_arr_add_sint(doc, a, i + 1) &&
            yyjson_mut_arr_add_sint(doc, a, i + 2)) v = a;
        break;
      }
      case 6: {
        yyjson_mut_val *o = yyjson_mut_obj(doc);
        if (o && y_obj_add_copied(doc, o, "x", yyjson_mut_sint(doc, i)) &&
            y_obj_add_copied(doc, o, "y", yyjson_mut_strcpy(doc, "s"))) v = o;
        break;
      }
      case 7: v = yyjson_mut_null(doc); break;
      case 8: {
        const char *val = y_build_lines[i];
        int vl = (int)strlen(val);
        v = yyjson_mut_strncpy(doc, val, (size_t)vl);
        break;
      }
      default: v = yyjson_mut_sint(doc, -(int64_t)i); break;
    }
    if (!v || !y_obj_add_copied(doc, root, key, v)) {
      yyjson_mut_doc_free(doc); return NULL;
    }
  }
  (void)yyjson_mut_obj_remove_key(root, "k05");
  {
    yyjson_mut_val *a5 = yyjson_mut_arr(doc);
    if (!a5 || !y_obj_add_copied(doc, root, "k05", a5) ||
        !yyjson_mut_arr_add_sint(doc, a5, 111) ||
        !yyjson_mut_arr_add_sint(doc, a5, 222)) {
      yyjson_mut_doc_free(doc); return NULL;
    }
  }
  {
    yyjson_mut_val *a15 = yyjson_mut_obj_get(root, "k15");
    if (!a15) { yyjson_mut_doc_free(doc); return NULL; }
    (void)yyjson_mut_arr_replace(a15, 1, yyjson_mut_sint(doc, 777));
    if (!yyjson_mut_arr_append(a15, yyjson_mut_sint(doc, 888)) ||
        !yyjson_mut_arr_insert(a15, yyjson_mut_sint(doc, 111), 0)) {
      yyjson_mut_doc_free(doc); return NULL;
    }
  }
  {
    yyjson_mut_val *o26 = yyjson_mut_obj_get(root, "k26");
    if (!o26 || !y_obj_add_copied(doc, o26, "z", yyjson_mut_sint(doc, 99)) ||
        !y_obj_add_copied(doc, root, "tail", yyjson_mut_strcpy(doc, "done"))) {
      yyjson_mut_doc_free(doc); return NULL;
    }
  }
  return doc;
}

static int run_mut_build(uint64_t iters, uint64_t warm, uint64_t rounds) {
  y_build_init_tables();
  yyjson_mut_doc *d0 = y_mut_build_doc();
  if (!d0) return 4;
  size_t exp_len = 0;
  char *o0 = yyjson_mut_write(d0, 0, &exp_len);
  if (!o0 || exp_len == 0) {
    free(o0); yyjson_mut_doc_free(d0); return 4;
  }
  uint64_t exp_hash = evidence_fnv_bytes((const uint8_t *)o0, exp_len);
  free(o0);
  yyjson_mut_doc_free(d0);
  for (uint64_t i = 0; i < warm; i++) {
    yyjson_mut_doc *d = y_mut_build_doc();
    size_t n = 0;
    char *w = d ? yyjson_mut_write(d, 0, &n) : NULL;
    free(w);
    if (d) yyjson_mut_doc_free(d);
  }
  for (uint64_t r = 0; r < rounds; r++) {
    uint64_t build_ns = 0, write_ns = 0, outfree_ns = 0, free_ns = 0, ok = 0;
    for (uint64_t i = 0; i < iters; i++) {
      uint64_t t0 = now_ns();
      yyjson_mut_doc *d = y_mut_build_doc();
      uint64_t t1 = now_ns();
      size_t n = 0;
      char *w = d ? yyjson_mut_write(d, 0, &n) : NULL;
      uint64_t t2 = now_ns();
      if (w && n == exp_len) ok++;
      free(w);
      uint64_t t3 = now_ns();
      if (d) yyjson_mut_doc_free(d);
      uint64_t t4 = now_ns();
      build_ns += t1 - t0; write_ns += t2 - t1;
      outfree_ns += t3 - t2; free_ns += t4 - t3;
    }
    {
      yyjson_mut_doc *dc = y_mut_build_doc();
      size_t n = 0;
      char *w = dc ? yyjson_mut_write(dc, 0, &n) : NULL;
      uint64_t h = w ? evidence_fnv_bytes((const uint8_t *)w, n) : 0;
      int bad = (n != exp_len || h != exp_hash);
      free(w);
      if (dc) yyjson_mut_doc_free(dc);
      if (bad) {
        fprintf(stderr, "mut_build output changed\n");
        return 4;
      }
    }
    print_round(build_ns, free_ns, write_ns, outfree_ns, ok, 0, 0,
                exp_len, exp_hash);
  }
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
  if (strcmp(mode, "mut_build") == 0) {
    (void)file; (void)qfile; (void)variant; (void)pool_bytes;
    return run_mut_build(iters, warm, rounds);
  }
  if (strcmp(variant, "default") != 0 && strcmp(variant, "insitu") != 0 &&
      strcmp(variant, "pool") != 0) {
    fprintf(stderr, "unknown variant: %s\n", variant);
    return 2;
  }
  if (strcmp(variant, "pool") == 0 && pool_bytes == 0) {
    fprintf(stderr, "pool variant requires pool_bytes\n");
    return 2;
  }
  int is_doc_write = strcmp(mode, "doc_write_compact") == 0 ||
                     strcmp(mode, "doc_write_pretty") == 0;
  int is_mut_parse = strcmp(mode, "mut_parse_modify") == 0;
  int is_pretty = strcmp(mode, "stringify_pretty") == 0;
  int is_stringify = strcmp(mode, "stringify") == 0 || is_pretty;
  int is_access = strcmp(mode, "access") == 0;
  int is_parse = strcmp(mode, "parse") == 0;
  if (!is_parse && !is_access && !is_stringify && !is_doc_write && !is_mut_parse)
    return 2;
  if ((is_doc_write || is_mut_parse) && strcmp(variant, "default") != 0) {
    fprintf(stderr, "writer/mutable modes require default variant\n");
    return 2;
  }

  EvidenceQueryList qs;
  qs.items = NULL; qs.count = 0;
  if (is_access || is_parse) {
    if (evidence_load_queries(qfile, &qs) != 0) return 2;
  }

  size_t len = 0;
  char *buf = read_file_padded(file, &len);
  if (!buf) { evidence_free_queries(&qs); return 3; }

  if (is_doc_write) {
    yyjson_write_flag wflg = strcmp(mode, "doc_write_pretty") == 0
                                 ? YYJSON_WRITE_PRETTY_TWO_SPACES : 0;
    yyjson_read_err err;
    err.code = 0; err.msg = ""; err.pos = 0;
    yyjson_doc *d0 = yyjson_read_opts(buf, len, 0, NULL, &err);
    if (!d0) { fprintf(stderr, "doc_write setup parse failed\\n"); free(buf); return 4; }
    size_t exp_len = 0;
    char *o0 = yyjson_write(d0, wflg, &exp_len);
    if (!o0 || exp_len == 0) {
      fprintf(stderr, "doc_write setup write failed\\n");
      free(o0); yyjson_doc_free(d0); free(buf); return 4;
    }
    uint64_t exp_hash = evidence_fnv_bytes((const uint8_t *)o0, exp_len);
    free(o0);
    yyjson_doc_free(d0);
    for (uint64_t i = 0; i < warm; i++) {
      err.code = 0; err.msg = ""; err.pos = 0;
      yyjson_doc *d = yyjson_read_opts(buf, len, 0, NULL, &err);
      size_t n = 0;
      char *w = d ? yyjson_write(d, wflg, &n) : NULL;
      free(w);
      if (d) yyjson_doc_free(d);
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t parse_ns = 0, write_ns = 0, outfree_ns = 0, free_ns = 0, ok = 0;
      for (uint64_t i = 0; i < iters; i++) {
        err.code = 0; err.msg = ""; err.pos = 0;
        uint64_t t0 = now_ns();
        yyjson_doc *d = yyjson_read_opts(buf, len, 0, NULL, &err);
        uint64_t t1 = now_ns();
        size_t n = 0;
        char *w = d ? yyjson_write(d, wflg, &n) : NULL;
        uint64_t t2 = now_ns();
        if (w && n == exp_len) ok++;
        free(w);
        uint64_t t3 = now_ns();
        if (d) yyjson_doc_free(d);
        uint64_t t4 = now_ns();
        parse_ns += t1 - t0; write_ns += t2 - t1;
        outfree_ns += t3 - t2; free_ns += t4 - t3;
      }
      {
        yyjson_doc *d = yyjson_read_opts(buf, len, 0, NULL, &err);
        size_t n = 0;
        char *w = d ? yyjson_write(d, wflg, &n) : NULL;
        uint64_t h = w ? evidence_fnv_bytes((const uint8_t *)w, n) : 0;
        int bad = (n != exp_len || h != exp_hash);
        free(w);
        if (d) yyjson_doc_free(d);
        if (bad) {
          fprintf(stderr, "doc_write output changed\\n");
          free(buf); return 4;
        }
      }
      print_round(parse_ns, free_ns, write_ns, outfree_ns, ok, 0, 0,
                  exp_len, exp_hash);
    }
    free(buf);
    return 0;
  }

  if (is_mut_parse) {
    yyjson_read_err err;
    err.code = 0; err.msg = ""; err.pos = 0;
    yyjson_doc *d0 = yyjson_read_opts(buf, len, 0, NULL, &err);
    yyjson_mut_doc *m0 = d0 ? yyjson_doc_mut_copy(d0, NULL) : NULL;
    if (d0) yyjson_doc_free(d0);
    if (!m0 || y_mut_probe(m0) != 0) {
      fprintf(stderr, "mut_parse setup failed\\n");
      if (m0) yyjson_mut_doc_free(m0);
      free(buf); return 4;
    }
    size_t exp_len = 0;
    char *o0 = yyjson_mut_write(m0, 0, &exp_len);
    if (!o0 || exp_len == 0) {
      free(o0); yyjson_mut_doc_free(m0); free(buf); return 4;
    }
    uint64_t exp_hash = evidence_fnv_bytes((const uint8_t *)o0, exp_len);
    free(o0);
    yyjson_mut_doc_free(m0);
    for (uint64_t i = 0; i < warm; i++) {
      err.code = 0; err.msg = ""; err.pos = 0;
      yyjson_doc *d = yyjson_read_opts(buf, len, 0, NULL, &err);
      yyjson_mut_doc *m = d ? yyjson_doc_mut_copy(d, NULL) : NULL;
      if (d) yyjson_doc_free(d);
      if (m) (void)y_mut_probe(m);
      size_t n = 0;
      char *w = m ? yyjson_mut_write(m, 0, &n) : NULL;
      free(w);
      if (m) yyjson_mut_doc_free(m);
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t build_ns = 0, write_ns = 0, outfree_ns = 0, free_ns = 0, ok = 0;
      for (uint64_t i = 0; i < iters; i++) {
        err.code = 0; err.msg = ""; err.pos = 0;
        uint64_t t0 = now_ns();
        yyjson_doc *d = yyjson_read_opts(buf, len, 0, NULL, &err);
        yyjson_mut_doc *m = d ? yyjson_doc_mut_copy(d, NULL) : NULL;
        if (d) yyjson_doc_free(d);
        int pr = m ? y_mut_probe(m) : -1;
        uint64_t t1 = now_ns();
        size_t n = 0;
        char *w = (m && pr == 0) ? yyjson_mut_write(m, 0, &n) : NULL;
        uint64_t t2 = now_ns();
        if (w && n == exp_len) ok++;
        free(w);
        uint64_t t3 = now_ns();
        if (m) yyjson_mut_doc_free(m);
        uint64_t t4 = now_ns();
        build_ns += t1 - t0; write_ns += t2 - t1;
        outfree_ns += t3 - t2; free_ns += t4 - t3;
      }
      {
        yyjson_doc *d = yyjson_read_opts(buf, len, 0, NULL, &err);
        yyjson_mut_doc *m = d ? yyjson_doc_mut_copy(d, NULL) : NULL;
        if (d) yyjson_doc_free(d);
        int pr = m ? y_mut_probe(m) : -1;
        size_t n = 0;
        char *w = (m && pr == 0) ? yyjson_mut_write(m, 0, &n) : NULL;
        uint64_t h = w ? evidence_fnv_bytes((const uint8_t *)w, n) : 0;
        int bad = (n != exp_len || h != exp_hash);
        free(w);
        if (m) yyjson_mut_doc_free(m);
        if (bad) {
          fprintf(stderr, "mut_parse output changed\\n");
          free(buf); return 4;
        }
      }
      print_round(build_ns, free_ns, write_ns, outfree_ns, ok, 0, 0,
                  exp_len, exp_hash);
    }
    free(buf);
    return 0;
  }

  char *mbuf = NULL;
  char *pbuf = NULL;
  yyjson_alc alc;
  if (strcmp(variant, "insitu") == 0) {
    mbuf = (char *)malloc(len + YYJSON_PADDING_SIZE + 1);
    if (!mbuf) { evidence_free_queries(&qs); free(buf); return 4; }
    memset(mbuf, 0, len + YYJSON_PADDING_SIZE + 1);
  } else if (strcmp(variant, "pool") == 0) {
    pbuf = (char *)malloc(pool_bytes);
    if (!pbuf) { evidence_free_queries(&qs); free(buf); return 4; }
  }

  if (is_parse || is_access) {
    int insitu = strcmp(variant, "insitu") == 0;
    int pool = strcmp(variant, "pool") == 0;
    yyjson_read_err err;
    for (uint64_t i = 0; i < warm; i++) {
      yyjson_doc *doc = NULL;
      err.code = 0; err.msg = ""; err.pos = 0;
      if (!parse_variant(variant, buf, len, mbuf, &alc, pbuf, pool_bytes,
                         &doc, &err)) {
        evidence_free_queries(&qs); free(mbuf); free(pbuf); free(buf);
        return 4;
      }
      if (doc) {
        if (is_access) (void)run_queries(yyjson_doc_get_root(doc), &qs);
        yyjson_doc_free(doc);
      }
    }
    for (uint64_t r = 0; r < rounds; r++) {
      uint64_t parse_ns = 0, free_ns = 0, access_ns = 0, copy_ns = 0;
      uint64_t ok = 0, root_chk = 0, query_chk = 0;
      for (uint64_t i = 0; i < iters; i++) {
        yyjson_doc *doc = NULL;
        err.code = 0; err.msg = ""; err.pos = 0;
        if (insitu) {
          uint64_t c0 = now_ns();
          memcpy(mbuf, buf, len);
          memset(mbuf + len, 0, YYJSON_PADDING_SIZE);
          uint64_t c1 = now_ns();
          copy_ns += c1 - c0;
          doc = yyjson_read_opts(mbuf, len, YYJSON_READ_INSITU, NULL, &err);
          uint64_t p1 = now_ns();
          parse_ns += p1 - c1;
        } else {
          uint64_t p0 = now_ns();
          if (pool) {
            if (yyjson_alc_pool_init(&alc, pbuf, pool_bytes)) {
              doc = yyjson_read_opts(buf, len, 0, &alc, &err);
            }
          } else {
            doc = yyjson_read_opts(buf, len, 0, NULL, &err);
          }
          uint64_t p1 = now_ns();
          parse_ns += p1 - p0;
        }
        if (doc) {
          yyjson_val *root = yyjson_doc_get_root(doc);
          root_chk = evidence_root_checksum(type_code(root), root_len_of(root));
          uint64_t qsum = 0;
          if (is_access) {
            uint64_t q0 = now_ns();
            qsum = run_queries(root, &qs);
            uint64_t q1 = now_ns();
            access_ns += q1 - q0;
          }
          query_chk = qsum;
          uint64_t f0 = now_ns();
          yyjson_doc_free(doc);
          uint64_t f1 = now_ns();
          free_ns += f1 - f0;
          ok++;
        }
      }
      print_round(parse_ns, free_ns, access_ns, copy_ns, ok, root_chk,
                  query_chk, 0, 0);
    }
    evidence_free_queries(&qs);
    free(mbuf);
    free(pbuf);
    free(buf);
    return 0;
  }

  /* stringify / stringify_pretty */
  yyjson_read_err err;
  err.code = 0; err.msg = ""; err.pos = 0;
  yyjson_doc *doc = NULL;
  if (!parse_variant(variant, buf, len, mbuf, &alc, pbuf, pool_bytes,
                     &doc, &err) || !doc) {
    fprintf(stderr, "stringify setup parse failed\n");
    free(mbuf); free(pbuf); free(buf);
    return 4;
  }
  yyjson_write_flag wflg = is_pretty ? YYJSON_WRITE_PRETTY_TWO_SPACES : 0;
  size_t exp_len = 0;
  char *out0 = yyjson_write(doc, wflg, &exp_len);
  if (!out0) {
    fprintf(stderr, "stringify setup write failed\n");
    yyjson_doc_free(doc); free(mbuf); free(pbuf); free(buf);
    return 4;
  }
  uint64_t exp_hash = evidence_fnv_bytes((const uint8_t *)out0, exp_len);
  free(out0);
  for (uint64_t i = 0; i < warm; i++) {
    size_t wlen = 0;
    char *w = yyjson_write(doc, wflg, &wlen);
    free(w);
  }
  for (uint64_t r = 0; r < rounds; r++) {
    uint64_t write_ns = 0, free_ns = 0, ok = 0;
    for (uint64_t i = 0; i < iters; i++) {
      size_t wlen = 0;
      uint64_t t0 = now_ns();
      char *w = yyjson_write(doc, wflg, &wlen);
      uint64_t t1 = now_ns();
      write_ns += t1 - t0;
      if (w && wlen == exp_len) ok++;
      uint64_t f0 = now_ns();
      free(w);
      uint64_t f1 = now_ns();
      free_ns += f1 - f0;
    }
    print_round(write_ns, free_ns, 0, 0, ok, 0, 0, exp_len, exp_hash);
  }
  yyjson_doc_free(doc);
  free(mbuf);
  free(pbuf);
  free(buf);
  return 0;
}
