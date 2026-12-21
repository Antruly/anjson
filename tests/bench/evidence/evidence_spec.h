/* Shared checksum/query specification for the evidence benchmark drivers.
 *
 * The FNV-1a 64 mixer, root checksum and f64 quantization are copied from
 * tests/bench/corpora/corpus_spec.h so results use the same checksum
 * definition as the existing standard-corpus harness.  Query paths are read
 * from a manifest-generated TSV file instead of static C tables so the same
 * drivers can run every corpus listed in tests/bench/evidence/manifest.json.
 */
#ifndef ANJSON_EVIDENCE_SPEC_H
#define ANJSON_EVIDENCE_SPEC_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EVIDENCE_FNV_OFFSET 14695981039346656037ull
#define EVIDENCE_FNV_PRIME 1099511628211ull
#define EVIDENCE_Q_U64_FALLBACK UINT64_MAX
#define EVIDENCE_Q_I64_FALLBACK ((int64_t)-777777777LL)
#define EVIDENCE_Q_F64_FALLBACK (-999999.0)
#define EVIDENCE_QUERY_STRING_FALLBACK "!MISSING!"

static inline uint64_t evidence_fnv_mix_u64(uint64_t h, uint64_t v) {
  h ^= v;
  h *= EVIDENCE_FNV_PRIME;
  return h;
}

static inline uint64_t evidence_fnv_mix_bytes(uint64_t h, const uint8_t *p,
                                              size_t n) {
  for (size_t i = 0; i < n; i++) {
    h ^= (uint64_t)p[i];
    h *= EVIDENCE_FNV_PRIME;
  }
  return h;
}

static inline uint64_t evidence_fnv_bytes(const uint8_t *p, size_t n) {
  return evidence_fnv_mix_bytes(EVIDENCE_FNV_OFFSET, p, n);
}

/* Quantized real contribution: truncate(v * 1e6) as u64 bits. */
static inline uint64_t evidence_f64_contrib(double v) {
  int64_t q = (int64_t)(v * 1000000.0);
  return (uint64_t)q;
}

static inline uint64_t evidence_root_checksum(uint32_t type, int64_t root_len) {
  uint64_t h = EVIDENCE_FNV_OFFSET;
  h = evidence_fnv_mix_u64(h, (uint64_t)type);
  h = evidence_fnv_mix_u64(h, root_len < 0 ? UINT64_MAX : (uint64_t)root_len);
  return h;
}

/* Same numeric mapping as tests/bench/corpora/corpus_spec.h. */
typedef enum {
  EQ_TYPE = 0,
  EQ_LEN = 1,
  EQ_U64 = 2,
  EQ_I64 = 3,
  EQ_F64 = 4,
  EQ_BOOL = 5,
  EQ_STRING = 6
} EvidenceQueryKind;

typedef struct {
  char *path;
  int kind;
  int bool_fallback;
} EvidenceQuery;

typedef struct {
  EvidenceQuery *items;
  size_t count;
} EvidenceQueryList;

static inline void evidence_free_queries(EvidenceQueryList *list) {
  if (!list) return;
  for (size_t i = 0; i < list->count; i++) free(list->items[i].path);
  free(list->items);
  list->items = NULL;
  list->count = 0;
}

/* TSV line format: kind<TAB>bool_fallback<TAB>path (path may be empty). */
static inline int evidence_load_queries(const char *fname,
                                        EvidenceQueryList *out) {
  out->items = NULL;
  out->count = 0;
  if (!fname) return -1;
  FILE *f = fopen(fname, "rb");
  if (!f) {
    fprintf(stderr, "cannot open query file: %s\n", fname);
    return -1;
  }
  char line[8192];
  size_t cap = 0;
  while (fgets(line, sizeof line, f)) {
    size_t len = strlen(line);
    if (len == sizeof(line) - 1 && line[len - 1] != '\n') {
      fprintf(stderr, "query line too long in %s\n", fname);
      fclose(f);
      evidence_free_queries(out);
      return -1;
    }
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
      line[--len] = '\0';
    }
    if (len == 0) continue;
    char *t1 = strchr(line, '\t');
    if (!t1) {
      fprintf(stderr, "malformed query line (missing tab 1): %s\n", line);
      fclose(f);
      evidence_free_queries(out);
      return -1;
    }
    *t1 = '\0';
    char *t2 = strchr(t1 + 1, '\t');
    if (!t2) {
      fprintf(stderr, "malformed query line (missing tab 2): %s\n", line);
      fclose(f);
      evidence_free_queries(out);
      return -1;
    }
    *t2 = '\0';
    int kind = atoi(line);
    int fb = atoi(t1 + 1);
    if (kind < EQ_TYPE || kind > EQ_STRING) {
      fprintf(stderr, "bad query kind %d in %s\n", kind, fname);
      fclose(f);
      evidence_free_queries(out);
      return -1;
    }
    const char *path = t2 + 1;
    size_t plen = strlen(path);
    if (out->count == cap) {
      size_t ncap = cap ? cap * 2 : 16;
      EvidenceQuery *ni = (EvidenceQuery *)realloc(
          out->items, ncap * sizeof(EvidenceQuery));
      if (!ni) {
        fclose(f);
        evidence_free_queries(out);
        return -1;
      }
      out->items = ni;
      cap = ncap;
    }
    char *copy = (char *)malloc(plen + 1);
    if (!copy) {
      fclose(f);
      evidence_free_queries(out);
      return -1;
    }
    memcpy(copy, path, plen + 1);
    out->items[out->count].path = copy;
    out->items[out->count].kind = kind;
    out->items[out->count].bool_fallback = fb;
    out->count++;
  }
  fclose(f);
  return 0;
}

static inline long evidence_read_vmrss_kb(void) {
  FILE *f = fopen("/proc/self/status", "r");
  if (!f) return -1;
  char line[256];
  long kb = -1;
  while (fgets(line, sizeof line, f)) {
    if (strncmp(line, "VmRSS:", 6) == 0) {
      if (sscanf(line + 6, "%ld", &kb) != 1) kb = -1;
      break;
    }
  }
  fclose(f);
  return kb;
}

#endif /* ANJSON_EVIDENCE_SPEC_H */
