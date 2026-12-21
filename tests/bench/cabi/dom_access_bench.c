/* Shared DOM access/iteration/pointer benchmark harness.
 * Compiled twice: -DUSE_ANJSON against libanjson.so, and against yyjson.
 *
 * Usage: dom_access_bench <json> <paths.hex> <ops.txt> <ptr_iters>
 *                        <iter_iters> <acc_iters> <warm> <rounds>
 * Prints one line per timed round and mode:
 *   <mode> <elapsed_ns> <checksum>      (mode: ptr obj arr acc)
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FNV_OFFSET 14695981039346656037ull
#define FNV_PRIME 1099511628211ull

static inline __attribute__((always_inline)) uint64_t mix64(uint64_t h, uint64_t v) {
    h ^= v;
    h *= FNV_PRIME;
    return h;
}

static inline __attribute__((always_inline)) uint64_t fnv_sample(const uint8_t *p, size_t n) {
    uint64_t h = FNV_OFFSET;
    h = mix64(h, (uint64_t)n);
    if (n <= 48) {
        for (size_t i = 0; i < n; i++) h = mix64(h, p[i]);
    } else {
        for (size_t i = 0; i < 16; i++) h = mix64(h, p[i]);
        for (size_t i = n / 2 - 8; i < n / 2 + 8; i++) h = mix64(h, p[i]);
        for (size_t i = n - 16; i < n; i++) h = mix64(h, p[i]);
    }
    return h;
}

static inline __attribute__((always_inline)) uint64_t key_sig(const uint8_t *p, size_t n) {
    uint64_t h = (uint64_t)n;
    if (n) h += ((uint64_t)p[0] << 8) + ((uint64_t)p[n - 1] << 16) + ((uint64_t)p[n >> 1] << 24);
    return h;
}

#if defined(USE_ANJSON)
#include "anjson.h"
typedef int64_t bdoc;
typedef anjson_val bval;

static bdoc b_parse(const uint8_t *p, size_t n) {
    return anjson_parse(p, n, NULL);
}
static void b_free(bdoc d) { anjson_free(d); }
static bval b_root(bdoc d) { return anjson_doc_root(d); }
static int b_type(bval v) { return (int)anjson_val_type(v); }
static uint64_t b_raw(bval v) { return anjson_val_raw(v, 0); }
static const uint8_t *b_str(bval v, size_t *n) {
    return anjson_str_data(v, n);
}
static int64_t b_str_len(bval v) { return anjson_str_len(v); }
static int64_t b_arr_len(bval v) { return anjson_arr_len(v); }
static int64_t b_obj_len(bval v) { return anjson_obj_len(v); }
static bval b_obj_getn(bval o, const uint8_t *k, size_t n) {
    return anjson_obj_getn(o, k, n);
}
static bval b_arr_get(bval a, size_t i) { return anjson_arr_get(a, i); }
static bval b_ptr_get(bdoc d, const uint8_t *p, size_t n) {
    return anjson_ptr_get(d, p, n);
}
static int64_t b_get_i64(bval v) { return anjson_val_i64(v, 0x5a5a5a5aLL); }
static uint64_t b_get_u64(bval v) { return anjson_val_u64(v, 0x5a5a5a5aULL); }
static double b_get_f64(bval v) { return anjson_val_f64(v, 0.0); }
static int b_get_bool(bval v) { return anjson_val_bool(v, false) ? 1 : 0; }

typedef struct { anjson_obj_iter inner; } b_obj_iter;
static int b_obj_iter_init(bval o, b_obj_iter *it) {
    return anjson_obj_iter_init_unchecked(o, &it->inner) ? 1 : 0;
}
static int b_obj_iter_has_next(b_obj_iter *it) {
    return anjson_obj_iter_has_next(&it->inner) ? 1 : 0;
}
static int b_obj_iter_next(b_obj_iter *it, const uint8_t **k, size_t *kl,
                           bval *v, int *vt) {
    anjson_kv kv;
    if (anjson_obj_iter_next_kv(&it->inner, &kv) != 1) return 0;
    *k = kv.key;
    *kl = kv.key_len;
    *v = kv.val;
    *vt = (int)kv.val_type;
    return 1;
}
typedef anjson_arr_iter b_arr_iter;
static int b_arr_iter_init(bval a, b_arr_iter *it) {
    return anjson_arr_iter_init_unchecked(a, it) ? 1 : 0;
}
static int b_arr_iter_has_next(b_arr_iter *it) {
    return anjson_arr_iter_has_next(it) ? 1 : 0;
}
static bval b_arr_iter_next(b_arr_iter *it) { return anjson_arr_iter_next(it); }
static bval b_arr_iter_next_typed(b_arr_iter *it, int *vt) {
    uint32_t t = 0;
    anjson_val v = anjson_arr_iter_next_info(it, &t);
    *vt = (int)t;
    return v;
}

#else /* yyjson */
#include "yyjson.h"
typedef yyjson_doc *bdoc;
typedef const yyjson_val *bval;

static bdoc b_parse(const uint8_t *p, size_t n) {
    return yyjson_read((const char *)p, n, 0);
}
static void b_free(bdoc d) { yyjson_doc_free(d); }
static bval b_root(bdoc d) { return yyjson_doc_get_root(d); }
static int b_type(bval v) {
    if (!v) return 0;
    uint8_t tag = yyjson_get_tag(v);
    uint8_t t = (uint8_t)(tag & 7u);
    uint8_t sub = (uint8_t)(tag >> 3);
    if (t == 2u) return 1;              /* null */
    if (t == 3u) return 2;              /* bool */
    if (t == 4u) return sub == 2u ? 4 : 3; /* real : int */
    return (int)t;                      /* 0,5,6,7 match */
}
static uint64_t b_raw(bval v) {
    if (!v) return 0;
    if (yyjson_is_uint(v)) return yyjson_get_uint(v);
    if (yyjson_is_sint(v)) return (uint64_t)yyjson_get_sint(v);
    if (yyjson_is_real(v)) {
        double d = yyjson_get_real(v);
        uint64_t u = 0;
        memcpy(&u, &d, 8);
        return u;
    }
    if (yyjson_is_bool(v)) return yyjson_get_bool(v) ? 1 : 0;
    return 0;
}
static const uint8_t *b_str(bval v, size_t *n) {
    *n = (size_t)yyjson_get_len(v);
    return (const uint8_t *)yyjson_get_str(v);
}
static int64_t b_str_len(bval v) { return (int64_t)yyjson_get_len(v); }
static int64_t b_arr_len(bval v) { return (int64_t)yyjson_arr_size(v); }
static int64_t b_obj_len(bval v) { return (int64_t)yyjson_obj_size(v); }
static bval b_obj_getn(bval o, const uint8_t *k, size_t n) {
    return yyjson_obj_getn(o, (const char *)k, n);
}
static bval b_arr_get(bval a, size_t i) { return yyjson_arr_get(a, i); }
static bval b_ptr_get(bdoc d, const uint8_t *p, size_t n) {
    return yyjson_ptr_getn(yyjson_doc_get_root(d), (const char *)p, n);
}
static int64_t b_get_i64(bval v) {
    if (yyjson_is_sint(v)) return yyjson_get_sint(v);
    if (yyjson_is_uint(v)) {
        uint64_t u = yyjson_get_uint(v);
        if (u <= (uint64_t)INT64_MAX) return (int64_t)u;
    }
    return 0x5a5a5a5aLL;
}
static uint64_t b_get_u64(bval v) {
    if (yyjson_is_uint(v)) return yyjson_get_uint(v);
    return 0x5a5a5a5aULL;
}
static double b_get_f64(bval v) {
    if (yyjson_is_real(v)) return yyjson_get_real(v);
    if (yyjson_is_uint(v)) return (double)yyjson_get_uint(v);
    if (yyjson_is_sint(v)) return (double)yyjson_get_sint(v);
    return 0.0;
}
static int b_get_bool(bval v) { return yyjson_get_bool(v) ? 1 : 0; }

typedef yyjson_obj_iter b_obj_iter;
static int b_obj_iter_init(bval o, b_obj_iter *it) {
    return yyjson_obj_iter_init(o, it) ? 1 : 0;
}
static int b_obj_iter_has_next(b_obj_iter *it) {
    return yyjson_obj_iter_has_next(it) ? 1 : 0;
}
static int b_obj_iter_next(b_obj_iter *it, const uint8_t **k, size_t *kl,
                           bval *v, int *vt) {
    yyjson_val *key = yyjson_obj_iter_next(it);
    if (!key) return 0;
    *k = (const uint8_t *)yyjson_get_str(key);
    *kl = (size_t)yyjson_get_len(key);
    *v = yyjson_obj_iter_get_val(key);
    *vt = b_type(*v);
    return 1;
}
typedef yyjson_arr_iter b_arr_iter;
static int b_arr_iter_init(bval a, b_arr_iter *it) {
    return yyjson_arr_iter_init(a, it) ? 1 : 0;
}
static int b_arr_iter_has_next(b_arr_iter *it) {
    return yyjson_arr_iter_has_next(it) ? 1 : 0;
}
static bval b_arr_iter_next(b_arr_iter *it) {
    return yyjson_arr_iter_next(it);
}
static bval b_arr_iter_next_typed(b_arr_iter *it, int *vt) {
    bval v = yyjson_arr_iter_next(it);
    *vt = v ? b_type(v) : 0;
    return v;
}
#endif

static inline void clobber(void) {
#if defined(__GNUC__) || defined(__clang__)
    __asm__ __volatile__("" ::: "memory");
#endif
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

typedef struct {
    uint8_t *p;
    size_t n;
} Path;

static int hexv(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int load_paths(const char *file, Path **out) {
    FILE *f = fopen(file, "rb");
    if (!f) return -1;
    int cap = 64, n = 0;
    Path *arr = (Path *)calloc((size_t)cap, sizeof(Path));
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) l--;
        if (n == cap) {
            cap *= 2;
            arr = (Path *)realloc(arr, (size_t)cap * sizeof(Path));
        }
        uint8_t *p = (uint8_t *)malloc(l / 2 + 1);
        size_t plen = 0;
        for (size_t i = 0; i + 1 < l; i += 2) {
            int a = hexv((unsigned char)line[i]);
            int b = hexv((unsigned char)line[i + 1]);
            if (a < 0 || b < 0) { free(p); p = NULL; break; }
            p[plen++] = (uint8_t)((a << 4) | b);
        }
        if (!p) continue;
        arr[n].p = p;
        arr[n].n = plen;
        n++;
    }
    fclose(f);
    *out = arr;
    return n;
}

typedef struct {
    int is_arr;
    size_t idx;
    uint8_t *key;
    size_t klen;
} Step;

typedef struct {
    char kind;
    int nsteps;
    Step steps[16];
} Op;

static int load_ops(const char *file, Op **out) {
    FILE *f = fopen(file, "rb");
    if (!f) return -1;
    int cap = 16, n = 0;
    Op *arr = (Op *)calloc((size_t)cap, sizeof(Op));
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        char *save = NULL;
        char *kind = strtok_r(line, " \t\r\n", &save);
        if (!kind) continue;
        if (n == cap) {
            cap *= 2;
            arr = (Op *)realloc(arr, (size_t)cap * sizeof(Op));
        }
        Op *o = &arr[n];
        memset(o, 0, sizeof(*o));
        o->kind = kind[0];
        char *tok;
        while ((tok = strtok_r(NULL, " \t\r\n", &save)) && o->nsteps < 16) {
            Step *st = &o->steps[o->nsteps];
            if (tok[0] == 'o') {
                size_t hl = strlen(tok + 1);
                uint8_t *k = (uint8_t *)malloc(hl / 2 + 1);
                size_t kl = 0;
                for (size_t i = 0; i + 1 < hl; i += 2) {
                    int a = hexv((unsigned char)tok[1 + i]);
                    int b = hexv((unsigned char)tok[2 + i]);
                    if (a < 0 || b < 0) { free(k); k = NULL; break; }
                    k[kl++] = (uint8_t)((a << 4) | b);
                }
                if (!k) break;
                st->is_arr = 0;
                st->key = k;
                st->klen = kl;
            } else if (tok[0] == 'a') {
                st->is_arr = 1;
                st->idx = (size_t)strtoull(tok + 1, NULL, 10);
            } else {
                break;
            }
            o->nsteps++;
        }
        n++;
    }
    fclose(f);
    *out = arr;
    return n;
}

static uint64_t val_digest(bval v) {
    if (!v) return mix64(FNV_OFFSET, 0x1111);
    int t = b_type(v);
    uint64_t h = mix64(FNV_OFFSET, (uint64_t)t);
    if (t == 5) {
        size_t n = 0;
        const uint8_t *s = b_str(v, &n);
        h = mix64(h, (uint64_t)n);
        h = mix64(h, s ? fnv_sample(s, n) : 0);
    } else if (t == 6) {
        h = mix64(h, (uint64_t)b_arr_len(v));
    } else if (t == 7) {
        h = mix64(h, (uint64_t)b_obj_len(v));
    } else if (t >= 1 && t <= 4) {
        h = mix64(h, b_raw(v));
    }
    return h;
}

static uint64_t ptr_unit(bdoc doc, const Path *paths, int np) {
    uint64_t sum = 0;
    for (int i = 0; i < np; i++) {
        bval v = b_ptr_get(doc, paths[i].p, paths[i].n);
        sum += val_digest(v);
    }
    return sum;
}

typedef struct {
    uint64_t objn;
    uint64_t arrn;
    uint64_t nodes;
    uint64_t digest;
    int mode; /* 0 = object entries, 1 = array elements */
} Walk;

static void walk_visit(bval v, Walk *w) {
    int t = b_type(v);
    w->nodes++;
    if (t == 7) {
        b_obj_iter it;
        if (b_obj_iter_init(v, &it)) {
            const uint8_t *k;
            size_t kl;
            bval val;
            int vt = 0;
            uint64_t loc_n = 0, loc_d = 0;
            int mode = w->mode;
            while (b_obj_iter_has_next(&it)) {
                (void)b_obj_iter_next(&it, &k, &kl, &val, &vt);
                if (mode == 0) {
                    loc_n++;
                    loc_d += (uint64_t)kl + (uint64_t)vt;
                }
                if (vt == 7 || vt == 6) walk_visit(val, w);
            }
            w->objn += loc_n;
            w->digest += loc_d;
        }
    } else if (t == 6) {
        b_arr_iter it;
        if (b_arr_iter_init(v, &it)) {
            bval e;
            int et = 0;
            uint64_t loc_n = 0, loc_d = 0;
            int mode = w->mode;
            while (b_arr_iter_has_next(&it)) {
                e = b_arr_iter_next_typed(&it, &et);
                if (mode == 1) {
                    loc_n++;
                    loc_d += (uint64_t)et;
                }
                if (et == 7 || et == 6) walk_visit(e, w);
            }
            w->arrn += loc_n;
            w->digest += loc_d;
        }
    }
}

static uint64_t iter_unit(bdoc doc, int mode) {
    Walk w;
    memset(&w, 0, sizeof(w));
    w.mode = mode;
    walk_visit(b_root(doc), &w);
    uint64_t h = mix64(FNV_OFFSET, w.objn);
    h = mix64(h, w.arrn);
    h = mix64(h, w.nodes);
    h = mix64(h, w.digest);
    return h;
}

static uint64_t access_unit(bdoc doc, const Op *ops, int nops) {
    uint64_t sum = 0;
    bval root = b_root(doc);
    sum += (uint64_t)b_type(root);
    for (int oi = 0; oi < nops; oi++) {
        const Op *op = &ops[oi];
        bval cur = root;
        for (int si = 0; si < op->nsteps && cur; si++) {
            const Step *st = &op->steps[si];
            if (st->is_arr) cur = b_arr_get(cur, st->idx);
            else cur = b_obj_getn(cur, st->key, st->klen);
        }
        if (!cur) {
            sum += 0xdeadbeefull;
            continue;
        }
        switch (op->kind) {
            case 'i': sum += (uint64_t)b_get_i64(cur); break;
            case 'u': sum += b_get_u64(cur); break;
            case 'd': {
                double d = b_get_f64(cur);
                uint64_t bits = 0;
                memcpy(&bits, &d, 8);
                sum += bits;
                break;
            }
            case 'b': sum += (uint64_t)b_get_bool(cur); break;
            case 's': {
                size_t n = 0;
                const uint8_t *s = b_str(cur, &n);
                sum += key_sig(s ? s : (const uint8_t *)"", n);
                break;
            }
            case 't': sum += (uint64_t)b_type(cur); break;
            default: sum += 0x1234; break;
        }
    }
    return sum;
}

static uint8_t *read_file(const char *file, size_t *out_len) {
    FILE *f = fopen(file, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 8);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    *out_len = got;
    return buf;
}

static void run_mode(const char *name, int kind, bdoc doc, const Path *paths,
                     int np, const Op *ops, int nops, uint64_t iters,
                     uint64_t warm, int rounds) {
    for (uint64_t i = 0; i < warm; i++) {
        clobber();
        uint64_t s = 0;
        if (kind == 0) s = ptr_unit(doc, paths, np);
        else if (kind == 1) s = iter_unit(doc, 0);
        else if (kind == 2) s = iter_unit(doc, 1);
        else s = access_unit(doc, ops, nops);
        if (s == 0xFFFFFFFFFFFFFFFFull) printf("");
    }
    for (int r = 0; r < rounds; r++) {
        uint64_t sum = 0;
        uint64_t t0 = now_ns();
        for (uint64_t i = 0; i < iters; i++) {
            clobber();
            if (kind == 0) sum += ptr_unit(doc, paths, np);
            else if (kind == 1) sum += iter_unit(doc, 0);
            else if (kind == 2) sum += iter_unit(doc, 1);
            else sum += access_unit(doc, ops, nops);
        }
        uint64_t t1 = now_ns();
        printf("%s %llu %llu\n", name, (unsigned long long)(t1 - t0),
               (unsigned long long)sum);
    }
    fflush(stdout);
}

int main(int argc, char **argv) {
    if (argc != 9) {
        fprintf(stderr, "usage: %s json paths ops ptr_iters iter_iters acc_iters warm rounds\n", argv[0]);
        return 2;
    }
    size_t json_len = 0;
    uint8_t *json = read_file(argv[1], &json_len);
    if (!json) { fprintf(stderr, "read json failed\n"); return 2; }
    bdoc doc = b_parse(json, json_len);
    free(json);
    if (!doc) { fprintf(stderr, "parse failed\n"); return 1; }
    Path *paths = NULL;
    int np = load_paths(argv[2], &paths);
    Op *ops = NULL;
    int nops = load_ops(argv[3], &ops);
    if (np <= 0 || nops <= 0) { fprintf(stderr, "load paths/ops failed\n"); return 2; }
    uint64_t ptr_iters = strtoull(argv[4], NULL, 10);
    uint64_t iter_iters = strtoull(argv[5], NULL, 10);
    uint64_t acc_iters = strtoull(argv[6], NULL, 10);
    uint64_t warm = strtoull(argv[7], NULL, 10);
    int rounds = (int)strtoll(argv[8], NULL, 10);
    run_mode("ptr", 0, doc, paths, np, ops, nops, ptr_iters, warm, rounds);
    run_mode("obj", 1, doc, paths, np, ops, nops, iter_iters, warm, rounds);
    run_mode("arr", 2, doc, paths, np, ops, nops, iter_iters, warm, rounds);
    run_mode("acc", 3, doc, paths, np, ops, nops, acc_iters, warm, rounds);
    b_free(doc);
    return 0;
}
