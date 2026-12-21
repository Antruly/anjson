/* C11 differential test: anjson_mut_* vs yyjson_mut_* on identical loads.
 * Compares serialized bytes for constructed, modified, parsed-and-modified,
 * deep-copied and flag-bearing mutable documents. */
#include "anjson.h"
#include "yyjson.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;
#define CHECK(c, w) do { checks++; if (!(c)) { \
    fprintf(stderr, "mutable_diff_c_smoke FAIL: %s (line %d)\n", (w), __LINE__); \
    return 1; } } while (0)

static int y_obj_add_copied(yyjson_mut_doc *doc, yyjson_mut_val *obj,
                            const char *key, yyjson_mut_val *val) {
    if (!val) return 0;
    yyjson_mut_val *k = yyjson_mut_strcpy(doc, key);
    return k && yyjson_mut_obj_add(obj, k, val);
}

static int mut_probe(int64_t doc) {
    int64_t root = anjson_mut_get_root(doc);
    if (root <= 0) return -1;
    if (anjson_mut_get_type(root) == 7) {
        int64_t o = anjson_mut_obj_add_obj(doc, root, (const uint8_t *)"probe", 5);
        if (o <= 0) return -1;
        if (anjson_mut_obj_add_i64(doc, o, (const uint8_t *)"n", 1, 12345) != 0) return -1;
        if (anjson_mut_obj_add_string(doc, o, (const uint8_t *)"s", 1,
                                      (const uint8_t *)"x\ny", 3) != 0) return -1;
        int64_t a = anjson_mut_obj_add_arr(doc, o, (const uint8_t *)"a", 1);
        if (a <= 0) return -1;
        if (anjson_mut_arr_add_i64(doc, a, 1) != 0 ||
            anjson_mut_arr_add_i64(doc, a, 2) != 0 ||
            anjson_mut_arr_add_i64(doc, a, 3) != 0) return -1;
        (void)anjson_mut_arr_set(a, 1, anjson_mut_new_i64(doc, 99));
        if (anjson_mut_arr_insert(a, 0, anjson_mut_new_i64(doc, 7)) != 0) return -1;
        (void)anjson_mut_arr_remove(a, 2);
    } else if (anjson_mut_get_type(root) == 6) {
        if (anjson_mut_arr_add_i64(doc, root, 12345) != 0) return -1;
        if (anjson_mut_arr_add_string(doc, root, (const uint8_t *)"probe", 5) != 0) return -1;
    }
    return 0;
}

static int y_mut_probe(yyjson_mut_doc *md) {
    yyjson_mut_val *root = yyjson_mut_doc_get_root(md);
    if (!root) return -1;
    if (yyjson_mut_is_obj(root)) {
        yyjson_mut_val *o = yyjson_mut_obj(md);
        if (!o || !y_obj_add_copied(md, root, "probe", o)) return -1;
        if (!y_obj_add_copied(md, o, "n", yyjson_mut_sint(md, 12345))) return -1;
        if (!y_obj_add_copied(md, o, "s", yyjson_mut_strcpy(md, "x\ny"))) return -1;
        yyjson_mut_val *a = yyjson_mut_arr(md);
        if (!a || !y_obj_add_copied(md, o, "a", a)) return -1;
        if (!yyjson_mut_arr_add_sint(md, a, 1) ||
            !yyjson_mut_arr_add_sint(md, a, 2) ||
            !yyjson_mut_arr_add_sint(md, a, 3)) return -1;
        (void)yyjson_mut_arr_replace(a, 1, yyjson_mut_sint(md, 99));
        if (!yyjson_mut_arr_insert(a, yyjson_mut_sint(md, 7), 0)) return -1;
        (void)yyjson_mut_arr_remove(a, 2);
    } else if (yyjson_mut_is_arr(root)) {
        if (!yyjson_mut_arr_add_sint(md, root, 12345)) return -1;
        if (!yyjson_mut_arr_add_strcpy(md, root, "probe")) return -1;
    }
    return 0;
}

static int64_t a_build(void) {
    int64_t doc = anjson_mut_new();
    if (doc <= 0) return 0;
    int64_t root = anjson_mut_new_obj(doc);
    if (root <= 0 || anjson_mut_set_root(doc, root) != 0) return 0;
    char key[16], val[48];
    for (int i = 0; i < 50; i++) {
        int kl = snprintf(key, sizeof key, "k%02d", i);
        const uint8_t *kp = (const uint8_t *)key;
        int rc = 0;
        switch (i % 10) {
            case 0: rc = (int)anjson_mut_obj_add_i64(doc, root, kp, (size_t)kl, (int64_t)i * 100 - 500); break;
            case 1: { int vl = snprintf(val, sizeof val, "v%d", i);
                      rc = (int)anjson_mut_obj_add_string(doc, root, kp, (size_t)kl,
                              (const uint8_t *)val, (size_t)vl); break; }
            case 2: rc = (int)anjson_mut_obj_add_bool(doc, root, kp, (size_t)kl, (i & 1) != 0); break;
            case 3: rc = (int)anjson_mut_obj_add_u64(doc, root, kp, (size_t)kl,
                              10000000000000000000ull + (uint64_t)i); break;
            case 4: rc = (int)anjson_mut_obj_add_f64(doc, root, kp, (size_t)kl, (double)i + 0.5); break;
            case 5: { int64_t a = anjson_mut_obj_add_arr(doc, root, kp, (size_t)kl);
                      if (a > 0 && anjson_mut_arr_add_i64(doc, a, i) == 0 &&
                          anjson_mut_arr_add_i64(doc, a, i + 1) == 0) rc = 0; else rc = -1; break; }
            case 6: { int64_t o = anjson_mut_obj_add_obj(doc, root, kp, (size_t)kl);
                      if (o > 0 && anjson_mut_obj_add_i64(doc, o, (const uint8_t *)"x", 1, i) == 0) rc = 0; else rc = -1; break; }
            case 7: rc = (int)anjson_mut_obj_add_null(doc, root, kp, (size_t)kl); break;
            case 8: rc = (int)anjson_mut_obj_add_string(doc, root, kp, (size_t)kl,
                              (const uint8_t *)"line\nbreak", 10); break;
            default: rc = (int)anjson_mut_obj_add_i64(doc, root, kp, (size_t)kl, -(int64_t)i); break;
        }
        if (rc != 0) return 0;
    }
    (void)anjson_mut_obj_remove(root, (const uint8_t *)"k05", 3);
    int64_t a5 = anjson_mut_obj_add_arr(doc, root, (const uint8_t *)"k05", 3);
    if (a5 <= 0 || anjson_mut_arr_add_i64(doc, a5, 111) != 0) return 0;
    int64_t a15 = anjson_mut_obj_get(root, (const uint8_t *)"k15", 3);
    if (a15 <= 0) return 0;
    (void)anjson_mut_arr_set(a15, 1, anjson_mut_new_i64(doc, 777));
    if (anjson_mut_arr_append(a15, anjson_mut_new_i64(doc, 888)) != 0) return 0;
    int64_t o26 = anjson_mut_obj_get(root, (const uint8_t *)"k26", 3);
    if (o26 <= 0 || anjson_mut_obj_add_i64(doc, o26, (const uint8_t *)"z", 1, 99) != 0) return 0;
    return doc;
}

static yyjson_mut_doc *y_build(void) {
    yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
    if (!doc) return NULL;
    yyjson_mut_val *root = yyjson_mut_obj(doc);
    if (!root) { yyjson_mut_doc_free(doc); return NULL; }
    yyjson_mut_doc_set_root(doc, root);
    char key[16], val[48];
    for (int i = 0; i < 50; i++) {
        snprintf(key, sizeof key, "k%02d", i);
        yyjson_mut_val *v = NULL;
        switch (i % 10) {
            case 0: v = yyjson_mut_sint(doc, (int64_t)i * 100 - 500); break;
            case 1: { int vl = snprintf(val, sizeof val, "v%d", i);
                      v = yyjson_mut_strncpy(doc, val, (size_t)vl); break; }
            case 2: v = yyjson_mut_bool(doc, (i & 1) != 0); break;
            case 3: v = yyjson_mut_uint(doc, 10000000000000000000ull + (uint64_t)i); break;
            case 4: v = yyjson_mut_real(doc, (double)i + 0.5); break;
            case 5: {
                yyjson_mut_val *a = yyjson_mut_arr(doc);
                if (a && yyjson_mut_arr_add_sint(doc, a, i) &&
                    yyjson_mut_arr_add_sint(doc, a, i + 1)) {
                    v = a;
                }
                break;
            }
            case 6: {
                yyjson_mut_val *o = yyjson_mut_obj(doc);
                if (o && y_obj_add_copied(doc, o, "x", yyjson_mut_sint(doc, i))) {
                    v = o;
                }
                break;
            }
            case 7: v = yyjson_mut_null(doc); break;
            case 8: v = yyjson_mut_strcpy(doc, "line\nbreak"); break;
            default: v = yyjson_mut_sint(doc, -(int64_t)i); break;
        }
        if (!v || !y_obj_add_copied(doc, root, key, v)) { yyjson_mut_doc_free(doc); return NULL; }
    }
    (void)yyjson_mut_obj_remove_key(root, "k05");
    yyjson_mut_val *a5 = yyjson_mut_arr(doc);
    if (!a5 || !y_obj_add_copied(doc, root, "k05", a5) ||
        !yyjson_mut_arr_add_sint(doc, a5, 111)) { yyjson_mut_doc_free(doc); return NULL; }
    yyjson_mut_val *a15 = yyjson_mut_obj_get(root, "k15");
    if (!a15) { yyjson_mut_doc_free(doc); return NULL; }
    (void)yyjson_mut_arr_replace(a15, 1, yyjson_mut_sint(doc, 777));
    if (!yyjson_mut_arr_append(a15, yyjson_mut_sint(doc, 888))) {
        yyjson_mut_doc_free(doc); return NULL;
    }
    yyjson_mut_val *o26 = yyjson_mut_obj_get(root, "k26");
    if (!o26 || !y_obj_add_copied(doc, o26, "z", yyjson_mut_sint(doc, 99))) {
        yyjson_mut_doc_free(doc); return NULL;
    }
    return doc;
}

static char *a_write(int64_t doc, uint32_t flags, size_t *len) {
    size_t n = 0;
    if (anjson_mut_write(doc, flags, NULL, 0, &n) != ANJSON_ERR_BUFFER_TOO_SMALL) {
        if (n == 0) { *len = 0; return (char *)calloc(1, 1); }
        return NULL;
    }
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    if (anjson_mut_write(doc, flags, (uint8_t *)out, n + 1, &n) != ANJSON_OK) {
        free(out); return NULL;
    }
    out[n] = 0;
    *len = n;
    return out;
}

static int same_outputs(int64_t adoc, yyjson_mut_doc *ydoc, uint32_t flags) {
    size_t an = 0, yn = 0;
    char *ao = a_write(adoc, flags, &an);
    char *yo = yyjson_mut_write(ydoc, (yyjson_write_flag)flags, &yn);
    int ok = ao && yo && an == yn && memcmp(ao, yo, an) == 0;
    if (!ok) {
        fprintf(stderr, "diff flags=%u anjson(%s,%zu) yy(%s,%zu)\n",
                flags, ao ? ao : "NULL", an, yo ? yo : "NULL", yn);
    }
    free(ao); free(yo);
    return ok;
}

int main(void) {
    int64_t ad = a_build();
    yyjson_mut_doc *yd = y_build();
    CHECK(ad > 0 && yd != NULL, "build docs");
    uint32_t flagsets[] = {0, ANJSON_WRITE_PRETTY, ANJSON_WRITE_PRETTY_TWO_SPACES,
                           ANJSON_WRITE_ESCAPE_UNICODE, ANJSON_WRITE_ESCAPE_SLASHES,
                           ANJSON_WRITE_LOWERCASE_HEX, ANJSON_WRITE_NEWLINE_AT_END,
                           ANJSON_WRITE_PRETTY_TABS, 1 | 2 | 4 | 64 | 128 | 256 | 512};
    for (size_t i = 0; i < sizeof(flagsets) / sizeof(flagsets[0]); i++) {
        CHECK(same_outputs(ad, yd, flagsets[i]), "synthetic build output parity");
    }

    /* parsed corpus snippet -> mutable -> probe -> write */
    const char *corpus = "{\"a\":1,\"b\":[true,null,1.5,\"caf\xc3\xa9\\n\"],"
                         "\"c\":{\"d\":-0.0,\"e\":18446744073709551615}}";
    size_t elen = strlen(corpus);
    int64_t ap = anjson_mut_parse((const uint8_t *)corpus, elen, NULL);
    CHECK(ap > 0 && mut_probe(ap) == 0, "anjson mut parse/probe");
    yyjson_read_err err = {0};
    yyjson_doc *ydoc = yyjson_read_opts((char *)corpus, elen, 0, NULL, &err);
    yyjson_mut_doc *ymd = ydoc ? yyjson_doc_mut_copy(ydoc, NULL) : NULL;
    if (ydoc) yyjson_doc_free(ydoc);
    CHECK(ymd != NULL && y_mut_probe(ymd) == 0, "yyjson mut parse/probe");
    for (size_t i = 0; i < sizeof(flagsets) / sizeof(flagsets[0]); i++) {
        CHECK(same_outputs(ap, ymd, flagsets[i]), "parsed mutable output parity");
    }

    /* deep copy independence */
    int64_t acopy = anjson_mut_new();
    int64_t arootcopy = anjson_mut_deep_copy(acopy, anjson_mut_get_root(ap));
    CHECK(arootcopy > 0 && anjson_mut_set_root(acopy, arootcopy) == 0, "anjson deep copy");
    yyjson_mut_doc *ycopy = yyjson_mut_doc_new(NULL);
    yyjson_mut_doc_set_root(ycopy, yyjson_mut_val_mut_copy(ycopy, yyjson_mut_doc_get_root(ymd)));
    CHECK(same_outputs(acopy, ycopy, 0), "deep-copied output parity");
    anjson_mut_free(acopy); yyjson_mut_doc_free(ycopy);

    /* float edge cases through mutable writer */
    double vals[] = {0.1, 1e-300, 1e300, -0.0, 9007199254740992.0,
                     9007199254740994.0, 5e-324, 1.7976931348623157e308,
                     18446744073709551616.0, 1.0 / 3.0};
    int64_t af = anjson_mut_new();
    yyjson_mut_doc *yf = yyjson_mut_doc_new(NULL);
    int64_t aarr = anjson_mut_new_arr(af);
    yyjson_mut_val *yarr = yyjson_mut_arr(yf);
    CHECK(aarr > 0 && yarr != NULL, "float arrays");
    anjson_mut_set_root(af, aarr);
    yyjson_mut_doc_set_root(yf, yarr);
    for (size_t i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        CHECK(anjson_mut_arr_add_f64(af, aarr, vals[i]) == 0, "anjson f64 add");
        CHECK(yyjson_mut_arr_add_real(yf, yarr, vals[i]), "yyjson f64 add");
    }
    CHECK(same_outputs(af, yf, 0), "mutable float output parity");
    CHECK(same_outputs(af, yf, ANJSON_WRITE_PRETTY), "mutable float pretty parity");
    anjson_mut_free(af); yyjson_mut_doc_free(yf);

    /* non-finite flags */
    int64_t anf = anjson_mut_new();
    yyjson_mut_doc *ynf = yyjson_mut_doc_new(NULL);
    int64_t aa = anjson_mut_new_arr(anf);
    yyjson_mut_val *ya = yyjson_mut_arr(ynf);
    anjson_mut_set_root(anf, aa);
    yyjson_mut_doc_set_root(ynf, ya);
    double nv[] = {NAN, INFINITY, -INFINITY};
    for (size_t i = 0; i < 3; i++) {
        CHECK(anjson_mut_arr_add_f64(anf, aa, nv[i]) == 0, "nonfinite add");
        CHECK(yyjson_mut_arr_add_real(ynf, ya, nv[i]), "yyjson nonfinite add");
    }
    CHECK(same_outputs(anf, ynf, ANJSON_WRITE_ALLOW_INF_AND_NAN), "inf/nan flag parity");
    CHECK(same_outputs(anf, ynf, ANJSON_WRITE_INF_AND_NAN_AS_NULL), "inf/nan null parity");
    anjson_mut_free(anf); yyjson_mut_doc_free(ynf);

    anjson_mut_free(ad); yyjson_mut_doc_free(yd);
    anjson_mut_free(ap); yyjson_mut_doc_free(ymd);
    printf("mutable_diff_c_smoke: %d checks ok\n", checks);
    return 0;
}
