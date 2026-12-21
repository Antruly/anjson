/* HttpArena /json build_json benchmark driver.
 *
 * Built twice:
 *   - default: anjson C API (anjson_parse + path lookups + anjson_builder_*)
 *   - -DUSE_YYJSON: upstream yyjson 0.13.0 (yyjson_read + yyjson_mut_* +
 *     yyjson_mut_write)
 *
 * At startup each build parses data/dataset.json with its own C API, reads
 * the 50 item records through that API and keeps them in a compact C list.
 * Every timed request rebuilds the exact libuvcpp main.cc build_json() shape:
 *   {"count":N,"items":[{"active":...,"category":...,"id":...,"name":...,
 *    "price":...,"quantity":...,"rating":{"count":...,"score":...},
 *    "tags":[...],"total":price*quantity*m},...]}
 * and serializes it compactly. Nothing is pre-rendered or cached.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef USE_YYJSON
#include "yyjson.h"
#else
#include "anjson.h"
#endif

#define MAX_TAGS 32

typedef struct item_data {
    bool active;
    char *category;
    size_t category_len;
    int64_t id;
    char *name;
    size_t name_len;
    int64_t price;
    int64_t quantity;
    bool has_rating;
    int64_t rating_count;
    int64_t rating_score;
    int tag_count;
    char *tags[MAX_TAGS];
    size_t tag_lens[MAX_TAGS];
} item_data;

typedef struct bench_builder {
    item_data *items;
    size_t available;
#ifdef USE_YYJSON
    uint8_t *out;
    size_t out_len;
#else
    int64_t builder;
#endif
} bench_builder;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t fnv1a(const uint8_t *p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

#ifdef USE_YYJSON
static char *dup_bytes(const char *p, size_t n) {
    char *s = (char *)malloc(n + 1);
    if (!s) return NULL;
    if (n) memcpy(s, p, n);
    s[n] = 0;
    return s;
}
#endif

static void free_items(item_data *items, size_t n) {
    if (!items) return;
    for (size_t i = 0; i < n; i++) {
        free(items[i].category);
        free(items[i].name);
        for (int j = 0; j < items[i].tag_count && j < MAX_TAGS; j++) {
            free(items[i].tags[j]);
        }
    }
    free(items);
}

static uint8_t *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); return NULL; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) { free(buf); return NULL; }
    buf[got] = 0;
    *out_len = got;
    return buf;
}

#ifdef USE_YYJSON

static bench_builder *bench_init(const uint8_t *data, size_t len) {
    yyjson_doc *doc = yyjson_read((const char *)data, len, 0);
    if (!doc) { fprintf(stderr, "yyjson_read failed\n"); return NULL; }
    yyjson_val *root = yyjson_doc_get_root(doc);
    if (!root || !yyjson_is_arr(root)) {
        yyjson_doc_free(doc);
        return NULL;
    }
    size_t avail = yyjson_arr_size(root);
    bench_builder *b = (bench_builder *)calloc(1, sizeof(*b));
    if (!b) { yyjson_doc_free(doc); return NULL; }
    b->items = (item_data *)calloc(avail ? avail : 1, sizeof(item_data));
    if (!b->items) { free(b); yyjson_doc_free(doc); return NULL; }
    b->available = avail;
    for (size_t i = 0; i < avail; i++) {
        yyjson_val *it = yyjson_arr_get(root, i);
        item_data *d = &b->items[i];
        yyjson_val *v = NULL;
        v = yyjson_obj_get(it, "active");
        d->active = v ? yyjson_get_bool(v) : false;
        v = yyjson_obj_get(it, "category");
        if (v && yyjson_is_str(v)) {
            d->category_len = yyjson_get_len(v);
            d->category = dup_bytes(yyjson_get_str(v), d->category_len);
        } else {
            d->category_len = 0;
            d->category = dup_bytes("", 0);
        }
        v = yyjson_obj_get(it, "id");
        d->id = v ? (int64_t)yyjson_get_sint(v) : 0;
        v = yyjson_obj_get(it, "name");
        if (v && yyjson_is_str(v)) {
            d->name_len = yyjson_get_len(v);
            d->name = dup_bytes(yyjson_get_str(v), d->name_len);
        } else {
            d->name_len = 0;
            d->name = dup_bytes("", 0);
        }
        v = yyjson_obj_get(it, "price");
        d->price = v ? (int64_t)yyjson_get_sint(v) : 0;
        v = yyjson_obj_get(it, "quantity");
        d->quantity = v ? (int64_t)yyjson_get_sint(v) : 0;
        v = yyjson_obj_get(it, "rating");
        if (v && yyjson_is_obj(v)) {
            d->has_rating = true;
            yyjson_val *c = yyjson_obj_get(v, "count");
            yyjson_val *s = yyjson_obj_get(v, "score");
            d->rating_count = c ? (int64_t)yyjson_get_sint(c) : 0;
            d->rating_score = s ? (int64_t)yyjson_get_sint(s) : 0;
        }
        v = yyjson_obj_get(it, "tags");
        if (v && yyjson_is_arr(v)) {
            size_t tn = yyjson_arr_size(v);
            if (tn > MAX_TAGS) tn = MAX_TAGS;
            d->tag_count = (int)tn;
            for (size_t j = 0; j < tn; j++) {
                yyjson_val *t = yyjson_arr_get(v, j);
                const char *ts = (t && yyjson_is_str(t)) ? yyjson_get_str(t) : "";
                size_t tl = (t && yyjson_is_str(t)) ? yyjson_get_len(t) : 0;
                d->tag_lens[j] = tl;
                d->tags[j] = dup_bytes(ts, tl);
            }
        }
        if (!d->category || !d->name) { free_items(b->items, avail); free(b); yyjson_doc_free(doc); return NULL; }
    }
    yyjson_doc_free(doc);
    return b;
}

static void bench_shutdown(bench_builder *b) {
    if (!b) return;
    free_items(b->items, b->available);
    free(b->out);
    free(b);
}

static int bench_build(bench_builder *b, long long count, long long m) {
    long long n = count;
    if (n < 0) n = 0;
    if ((size_t)n > b->available) n = (long long)b->available;

    yyjson_mut_doc *d = yyjson_mut_doc_new(NULL);
    if (!d) return -1;
    yyjson_mut_val *root = yyjson_mut_obj(d);
    if (!root) { yyjson_mut_doc_free(d); return -1; }
    yyjson_mut_doc_set_root(d, root);
    if (!yyjson_mut_obj_add_int(d, root, "count", (int64_t)n)) {
        yyjson_mut_doc_free(d); return -1;
    }
    yyjson_mut_val *arr = yyjson_mut_obj_add_arr(d, root, "items");
    if (!arr) { yyjson_mut_doc_free(d); return -1; }
    for (long long i = 0; i < n; i++) {
        const item_data *it = &b->items[(size_t)i];
        yyjson_mut_val *o = yyjson_mut_arr_add_obj(d, arr);
        if (!o) { yyjson_mut_doc_free(d); return -1; }
        if (!yyjson_mut_obj_add_bool(d, o, "active", it->active) ||
            !yyjson_mut_obj_add_strn(d, o, "category", it->category, it->category_len) ||
            !yyjson_mut_obj_add_int(d, o, "id", it->id) ||
            !yyjson_mut_obj_add_strn(d, o, "name", it->name, it->name_len) ||
            !yyjson_mut_obj_add_int(d, o, "price", it->price) ||
            !yyjson_mut_obj_add_int(d, o, "quantity", it->quantity)) {
            yyjson_mut_doc_free(d); return -1;
        }
        if (it->has_rating) {
            yyjson_mut_val *r = yyjson_mut_obj_add_obj(d, o, "rating");
            if (!r ||
                !yyjson_mut_obj_add_int(d, r, "count", it->rating_count) ||
                !yyjson_mut_obj_add_int(d, r, "score", it->rating_score)) {
                yyjson_mut_doc_free(d); return -1;
            }
        }
        yyjson_mut_val *ta = yyjson_mut_obj_add_arr(d, o, "tags");
        if (!ta) { yyjson_mut_doc_free(d); return -1; }
        for (int j = 0; j < it->tag_count; j++) {
            if (!yyjson_mut_arr_add_strn(d, ta, it->tags[j], it->tag_lens[j])) {
                yyjson_mut_doc_free(d); return -1;
            }
        }
        if (!yyjson_mut_obj_add_int(d, o, "total", it->price * it->quantity * m)) {
            yyjson_mut_doc_free(d); return -1;
        }
    }
    char *s = yyjson_mut_write(d, 0, NULL);
    if (!s) { yyjson_mut_doc_free(d); return -1; }
    free(b->out);
    b->out = (uint8_t *)s;
    b->out_len = strlen(s);
    yyjson_mut_doc_free(d);
    return 0;
}

static const uint8_t *bench_output(bench_builder *b, size_t *len) {
    *len = b->out_len;
    return b->out;
}

#else /* anjson C API */

typedef struct path_view {
    char buf[48];
    size_t len;
} path_view;

static void make_path(path_view *p, long long item, const char *suffix) {
    int k = snprintf(p->buf, sizeof(p->buf), "%lld/%s", item, suffix);
    p->len = k > 0 ? (size_t)k : 0;
}

static char *fetch_dup(bench_builder *bplaceholder, int64_t doc,
                       const path_view *p, size_t *out_len) {
    (void)bplaceholder;
    size_t cap = 64;
    uint8_t *tmp = (uint8_t *)malloc(cap);
    if (!tmp) return NULL;
    size_t n = 0;
    int64_t rc = anjson_path_string(doc, (const uint8_t *)p->buf, p->len,
                                    tmp, cap, &n);
    if (rc == ANJSON_ERR_BUFFER_TOO_SMALL) {
        free(tmp);
        cap = n + 1;
        tmp = (uint8_t *)malloc(cap);
        if (!tmp) return NULL;
        rc = anjson_path_string(doc, (const uint8_t *)p->buf, p->len,
                                tmp, cap, &n);
    }
    if (rc != ANJSON_OK) { free(tmp); return NULL; }
    char *s = (char *)malloc(n + 1);
    if (!s) { free(tmp); return NULL; }
    if (n) memcpy(s, tmp, n);
    s[n] = 0;
    free(tmp);
    *out_len = n;
    return s;
}

static bench_builder *bench_init(const uint8_t *data, size_t len) {
    size_t err = 0;
    int64_t doc = anjson_parse(data, len, &err);
    if (doc <= 0) { fprintf(stderr, "anjson_parse failed at %zu\n", err); return NULL; }
    int64_t av = anjson_path_len(doc, (const uint8_t *)"", 0);
    if (av <= 0) { anjson_free(doc); return NULL; }
    size_t avail = (size_t)av;
    bench_builder *b = (bench_builder *)calloc(1, sizeof(*b));
    if (!b) { anjson_free(doc); return NULL; }
    b->items = (item_data *)calloc(avail, sizeof(item_data));
    if (!b->items) { free(b); anjson_free(doc); return NULL; }
    b->available = avail;
    for (size_t i = 0; i < avail; i++) {
        item_data *d = &b->items[i];
        path_view p;
        make_path(&p, (long long)i, "active");
        d->active = anjson_path_bool(doc, (const uint8_t *)p.buf, p.len, false);
        make_path(&p, (long long)i, "category");
        d->category = fetch_dup(b, doc, &p, &d->category_len);
        make_path(&p, (long long)i, "id");
        d->id = anjson_path_i64(doc, (const uint8_t *)p.buf, p.len, 0);
        make_path(&p, (long long)i, "name");
        d->name = fetch_dup(b, doc, &p, &d->name_len);
        make_path(&p, (long long)i, "price");
        d->price = anjson_path_i64(doc, (const uint8_t *)p.buf, p.len, 0);
        make_path(&p, (long long)i, "quantity");
        d->quantity = anjson_path_i64(doc, (const uint8_t *)p.buf, p.len, 0);
        make_path(&p, (long long)i, "rating");
        if (anjson_path_type(doc, (const uint8_t *)p.buf, p.len) == ANJSON_TYPE_OBJECT) {
            d->has_rating = true;
            make_path(&p, (long long)i, "rating/count");
            d->rating_count = anjson_path_i64(doc, (const uint8_t *)p.buf, p.len, 0);
            make_path(&p, (long long)i, "rating/score");
            d->rating_score = anjson_path_i64(doc, (const uint8_t *)p.buf, p.len, 0);
        }
        make_path(&p, (long long)i, "tags");
        int64_t tn = anjson_path_len(doc, (const uint8_t *)p.buf, p.len);
        if (tn < 0) { free_items(b->items, i + 1); free(b); anjson_free(doc); return NULL; }
        if (tn > MAX_TAGS) tn = MAX_TAGS;
        d->tag_count = (int)tn;
        for (int64_t j = 0; j < tn; j++) {
            char tbuf[48];
            int k = snprintf(tbuf, sizeof(tbuf), "%zu/tags/%lld", i, (long long)j);
            path_view tp;
            memcpy(tp.buf, tbuf, (size_t)(k > 0 ? k : 0) + 1);
            tp.len = k > 0 ? (size_t)k : 0;
            d->tags[j] = fetch_dup(b, doc, &tp, &d->tag_lens[j]);
        }
        if (!d->category || !d->name) {
            free_items(b->items, i + 1);
            free(b);
            anjson_free(doc);
            return NULL;
        }
        for (int j = 0; j < d->tag_count; j++) {
            if (!d->tags[j]) {
                free_items(b->items, i + 1);
                free(b);
                anjson_free(doc);
                return NULL;
            }
        }
    }
    anjson_free(doc);
    b->builder = anjson_builder_new();
    if (b->builder <= 0) {
        free_items(b->items, avail);
        free(b);
        return NULL;
    }
    return b;
}

static void bench_shutdown(bench_builder *b) {
    if (!b) return;
    anjson_builder_free(b->builder);
    free_items(b->items, b->available);
    free(b);
}

#define BK(s) (const uint8_t *)(s), sizeof(s) - 1
#define BOK(e) do { if ((e) != ANJSON_OK) return -1; } while (0)

static int bench_build(bench_builder *b, long long count, long long m) {
    long long n = count;
    if (n < 0) n = 0;
    if ((size_t)n > b->available) n = (long long)b->available;
    int64_t h = b->builder;
    BOK(anjson_builder_reset(h));
    BOK(anjson_builder_begin_object(h));
    BOK(anjson_builder_key_i64(h, BK("count"), (int64_t)n));
    BOK(anjson_builder_key_begin_array(h, BK("items")));
    for (long long i = 0; i < n; i++) {
        const item_data *it = &b->items[(size_t)i];
        BOK(anjson_builder_begin_object(h));
        BOK(anjson_builder_key_bool(h, BK("active"), it->active));
        BOK(anjson_builder_key_string(h, BK("category"),
                                      (const uint8_t *)it->category,
                                      it->category_len));
        BOK(anjson_builder_key_i64(h, BK("id"), it->id));
        BOK(anjson_builder_key_string(h, BK("name"),
                                      (const uint8_t *)it->name,
                                      it->name_len));
        BOK(anjson_builder_key_i64(h, BK("price"), it->price));
        BOK(anjson_builder_key_i64(h, BK("quantity"), it->quantity));
        if (it->has_rating) {
            BOK(anjson_builder_key_begin_object(h, BK("rating")));
            BOK(anjson_builder_key_i64(h, BK("count"), it->rating_count));
            BOK(anjson_builder_key_i64(h, BK("score"), it->rating_score));
            BOK(anjson_builder_end_object(h));
        }
        BOK(anjson_builder_key_begin_array(h, BK("tags")));
        for (int j = 0; j < it->tag_count; j++) {
            BOK(anjson_builder_add_string(h, (const uint8_t *)it->tags[j],
                                          it->tag_lens[j]));
        }
        BOK(anjson_builder_end_array(h));
        BOK(anjson_builder_key_i64(h, BK("total"),
                                   it->price * it->quantity * m));
        BOK(anjson_builder_end_object(h));
    }
    BOK(anjson_builder_end_array(h));
    BOK(anjson_builder_end_object(h));
    if (!anjson_builder_complete(h)) return -1;
    return 0;
}

static const uint8_t *bench_output(bench_builder *b, size_t *len) {
    *len = (size_t)anjson_builder_len(b->builder);
    return anjson_builder_data(b->builder);
}

#endif

int main(int argc, char **argv) {
    if (argc == 6 && strcmp(argv[1], "--dump") == 0) {
        size_t dlen = 0;
        uint8_t *data = read_file(argv[2], &dlen);
        if (!data) return 2;
        bench_builder *b = bench_init(data, dlen);
        free(data);
        if (!b) { fprintf(stderr, "init failed\n"); return 3; }
        long long count = strtoll(argv[3], NULL, 10);
        long long m = strtoll(argv[4], NULL, 10);
        if (bench_build(b, count, m) != 0) {
            fprintf(stderr, "build failed\n");
            bench_shutdown(b);
            return 4;
        }
        size_t n = 0;
        const uint8_t *out = bench_output(b, &n);
        FILE *f = fopen(argv[5], "wb");
        if (!f) { bench_shutdown(b); return 5; }
        size_t wr = fwrite(out, 1, n, f);
        fclose(f);
        printf("%zu %016llx\n", n, (unsigned long long)fnv1a(out, n));
        bench_shutdown(b);
        return wr == n ? 0 : 6;
    }
    if (argc < 7) {
        fprintf(stderr, "usage: %s [--dump] <dataset> <count> <m> <iters> <warm> <rounds>\n", argv[0]);
        return 2;
    }
    size_t dlen = 0;
    uint8_t *data = read_file(argv[1], &dlen);
    if (!data) return 2;
    bench_builder *b = bench_init(data, dlen);
    free(data);
    if (!b) { fprintf(stderr, "init failed\n"); return 3; }
    long long count = strtoll(argv[2], NULL, 10);
    long long m = strtoll(argv[3], NULL, 10);
    long long iters = strtoll(argv[4], NULL, 10);
    long long warm = strtoll(argv[5], NULL, 10);
    long long rounds = strtoll(argv[6], NULL, 10);
    if (iters <= 0 || warm < 0 || rounds <= 0) {
        bench_shutdown(b);
        return 2;
    }
    for (long long i = 0; i < warm; i++) {
        if (bench_build(b, count, m) != 0) {
            fprintf(stderr, "warm build failed\n");
            bench_shutdown(b);
            return 4;
        }
    }
    for (long long r = 0; r < rounds; r++) {
        uint64_t t0 = now_ns();
        for (long long i = 0; i < iters; i++) {
            if (bench_build(b, count, m) != 0) {
                fprintf(stderr, "build failed\n");
                bench_shutdown(b);
                return 4;
            }
        }
        uint64_t t1 = now_ns();
        printf("%llu\n", (unsigned long long)(t1 - t0));
    }
    size_t n = 0;
    const uint8_t *out = bench_output(b, &n);
    printf("%zu %016llx\n", n, (unsigned long long)fnv1a(out, n));
    bench_shutdown(b);
    return 0;
}
