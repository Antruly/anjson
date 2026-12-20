/* Shared corpus metadata and deterministic query/checksum specification for
 * the anjson and yyjson corpus benchmark drivers.
 */
#ifndef ANJSON_CORPUS_SPEC_H
#define ANJSON_CORPUS_SPEC_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define FNV_OFFSET 14695981039346656037ull
#define FNV_PRIME 1099511628211ull
#define Q_U64_FALLBACK UINT64_MAX
#define Q_I64_FALLBACK ((int64_t)-777777777LL)
#define Q_F64_FALLBACK (-999999.0)
#define QUERY_STRING_FALLBACK "!MISSING!"

static inline uint64_t fnv_mix_u64(uint64_t h, uint64_t v) {
  h ^= v;
  h *= FNV_PRIME;
  return h;
}

static inline uint64_t fnv_mix_bytes(uint64_t h, const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    h ^= (uint64_t)p[i];
    h *= FNV_PRIME;
  }
  return h;
}

static inline uint64_t fnv_bytes(const uint8_t *p, size_t n) {
  return fnv_mix_bytes(FNV_OFFSET, p, n);
}

/* Quantized real contribution: truncate(v * 1e6) as u64 bits.  Keeping the
 * range small makes the value identical across parsers and trivially
 * reproducible from AnLang if needed. */
static inline uint64_t f64_contrib(double v) {
  int64_t q = (int64_t)(v * 1000000.0);
  return (uint64_t)q;
}

static inline uint64_t root_checksum(uint32_t type, int64_t root_len) {
  uint64_t h = FNV_OFFSET;
  h = fnv_mix_u64(h, (uint64_t)type);
  h = fnv_mix_u64(h, root_len < 0 ? UINT64_MAX : (uint64_t)root_len);
  return h;
}

typedef enum {
  Q_TYPE = 0,
  Q_LEN,
  Q_U64,
  Q_I64,
  Q_F64,
  Q_BOOL,
  Q_STRING
} QKind;

typedef struct {
  const char *path;
  QKind kind;
  int bool_fallback;
} Query;

static const Query Q_34K[] = {
    {"items", Q_LEN, 0},
    {"items/123/id", Q_U64, 0},
    {"items/7/name", Q_STRING, 0},
    {"items/12/active", Q_BOOL, 1},
    {"items/42/score", Q_F64, 0},
    {"items/5/meta/ok", Q_BOOL, 0},
    {"items/100/meta/x", Q_U64, 0},
    {"items/5/tags", Q_LEN, 0},
    {"count", Q_U64, 0},
    {"items/249/meta/note", Q_STRING, 0},
    {"ok", Q_BOOL, 0},
    {"items/0/name", Q_STRING, 0},
};

static const Query Q_5M[] = {
    {"items", Q_LEN, 0},
    {"items/123/id", Q_U64, 0},
    {"items/7/name", Q_STRING, 0},
    {"items/12/active", Q_BOOL, 1},
    {"items/42/score", Q_F64, 0},
    {"items/5/meta/ok", Q_BOOL, 0},
    {"items/100/meta/x", Q_U64, 0},
    {"items/5/tags", Q_LEN, 0},
    {"count", Q_U64, 0},
    {"items/249/meta/note", Q_STRING, 0},
    {"chunks", Q_LEN, 0},
    {"chunks/0", Q_STRING, 0},
};

static const Query Q_TWITTER[] = {
    {"statuses", Q_LEN, 0},
    {"statuses/0/id", Q_U64, 0},
    {"statuses/0/id_str", Q_STRING, 0},
    {"statuses/0/user/screen_name", Q_STRING, 0},
    {"statuses/0/user/followers_count", Q_U64, 0},
    {"statuses/0/truncated", Q_BOOL, 1},
    {"statuses/3/user/geo_enabled", Q_BOOL, 0},
    {"statuses/50/retweet_count", Q_U64, 0},
    {"statuses/1/text", Q_STRING, 0},
    {"search_metadata/count", Q_U64, 0},
    {"search_metadata/completed_in", Q_F64, 0},
    {"search_metadata/query", Q_STRING, 0},
};

static const Query Q_CITM[] = {
    {"events", Q_LEN, 0},
    {"events/138586341/name", Q_STRING, 0},
    {"events/138586341/id", Q_U64, 0},
    {"events/138586341/description", Q_TYPE, 0},
    {"events/138586341/subTopicIds", Q_LEN, 0},
    {"performances", Q_LEN, 0},
    {"performances/0/eventId", Q_I64, 0},
    {"performances/0/start", Q_I64, 0},
    {"performances/0/venueCode", Q_STRING, 0},
    {"performances/0/prices/0/amount", Q_U64, 0},
    {"areaNames/205705993", Q_STRING, 0},
    {"venueNames/PLEYEL_PLEYEL", Q_STRING, 0},
};

static const Query Q_CANADA[] = {
    {"type", Q_STRING, 0},
    {"features", Q_LEN, 0},
    {"features/0/type", Q_STRING, 0},
    {"features/0/properties/name", Q_STRING, 0},
    {"features/0/geometry/type", Q_STRING, 0},
    {"features/0/geometry/coordinates", Q_LEN, 0},
    {"features/0/geometry/coordinates/0", Q_LEN, 0},
    {"features/0/geometry/coordinates/0/0/0", Q_F64, 0},
    {"features/0/geometry/coordinates/0/0/1", Q_F64, 0},
    {"features/0/geometry/coordinates/0/1/0", Q_F64, 0},
    {"features/0/geometry/coordinates/100/0/0", Q_F64, 0},
    {"features/0/geometry/coordinates/479/0/1", Q_F64, 0},
};

typedef struct {
  const char *id;
  const Query *queries;
  size_t nqueries;
} CorpusSpec;

static const CorpusSpec CORPUS_SPECS[] = {
    {"34k", Q_34K, sizeof(Q_34K) / sizeof(Q_34K[0])},
    {"5m", Q_5M, sizeof(Q_5M) / sizeof(Q_5M[0])},
    {"twitter", Q_TWITTER, sizeof(Q_TWITTER) / sizeof(Q_TWITTER[0])},
    {"citm", Q_CITM, sizeof(Q_CITM) / sizeof(Q_CITM[0])},
    {"canada", Q_CANADA, sizeof(Q_CANADA) / sizeof(Q_CANADA[0])},
};

static inline const CorpusSpec *find_corpus_spec(const char *id) {
  for (size_t i = 0; i < sizeof(CORPUS_SPECS) / sizeof(CORPUS_SPECS[0]); i++) {
    if (strcmp(CORPUS_SPECS[i].id, id) == 0) return &CORPUS_SPECS[i];
  }
  return NULL;
}

static inline long read_vmrss_kb(void) {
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

#endif /* ANJSON_CORPUS_SPEC_H */
