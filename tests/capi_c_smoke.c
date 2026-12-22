/* C11 smoke test for the anjson C ABI shared library. */
#include "anjson.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;

#define CHECK(cond, what)                                                    \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            fprintf(stderr, "capi_c_smoke FAIL: %s (line %d)\n", (what),     \
                    __LINE__);                                               \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static const char *SMALL = "{\"a\":42,\"b\":\"hi\",\"c\":[true,null,1.5],"
                           "\"d\":{\"e\":\"x\\ny\"}}";

static int64_t parse_text(const char *s, size_t *off) {
    return anjson_parse((const uint8_t *)s, strlen(s), off);
}

static uint32_t ptype(int64_t doc, const char *p) {
    return anjson_path_type(doc, (const uint8_t *)p, strlen(p));
}

static int64_t plen(int64_t doc, const char *p) {
    return anjson_path_len(doc, (const uint8_t *)p, strlen(p));
}

static uint64_t pu64(int64_t doc, const char *p, uint64_t fb) {
    return anjson_path_u64(doc, (const uint8_t *)p, strlen(p), fb);
}

static int64_t pi64(int64_t doc, const char *p, int64_t fb) {
    return anjson_path_i64(doc, (const uint8_t *)p, strlen(p), fb);
}

static double pf64(int64_t doc, const char *p, double fb) {
    return anjson_path_f64(doc, (const uint8_t *)p, strlen(p), fb);
}

static bool pbool(int64_t doc, const char *p, bool fb) {
    return anjson_path_bool(doc, (const uint8_t *)p, strlen(p), fb);
}

static int64_t pstr(int64_t doc, const char *p, uint8_t *out, size_t cap,
                    size_t *out_len) {
    return anjson_path_string(doc, (const uint8_t *)p, strlen(p), out, cap,
                              out_len);
}

static char big_doc[65536];

static size_t build_doc_34k(void) {
    size_t pos = 0;
    pos += (size_t)snprintf(big_doc + pos, sizeof(big_doc) - pos,
                            "{\"items\":[");
    for (int i = 0; i < 250; i++) {
        pos += (size_t)snprintf(
            big_doc + pos, sizeof(big_doc) - pos,
            "%s{\"id\":%d,\"name\":\"item-%04d\",\"active\":%s,"
            "\"score\":%.2f,\"tags\":[\"alpha\",\"beta\",\"gamma\"],"
            "\"meta\":{\"x\":%d,\"ok\":true,\"note\":\"json-bench\"}}",
            i ? "," : "", i, i, (i % 2 == 0) ? "true" : "false",
            (double)i * 1.25, i * 3);
    }
    pos += (size_t)snprintf(big_doc + pos, sizeof(big_doc) - pos,
                            "],\"count\":250,\"ok\":true}");
    return pos;
}

int main(void) {
    size_t off = 0xDEAD;
    int64_t doc = parse_text(SMALL, &off);
    CHECK(doc > 0, "parse small returns handle");
    CHECK(off == 0, "parse error_offset 0");
    CHECK(anjson_type(doc) == ANJSON_TYPE_OBJECT, "root object");
    printf("parse small: handle_ok=%d error_offset=%zu root_type=%u\n",
           doc > 0, off, anjson_type(doc));

    size_t bad_off = 0xDEAD;
    CHECK(anjson_parse((const uint8_t *)"[1,]", 4, &bad_off) == 0 &&
              bad_off == 4,
          "parse invalid JSON offset");
    bad_off = 0xDEAD;
    CHECK(anjson_parse(NULL, 2, &bad_off) == 0 && bad_off == 0,
          "parse NULL len>0 invalid");
    bad_off = 0xDEAD;
    CHECK(anjson_parse(NULL, 0, &bad_off) == 0 && bad_off == 1,
          "parse empty offset 1");
    int64_t ok_doc = anjson_parse((const uint8_t *)"{}", 2, NULL);
    CHECK(ok_doc > 0, "parse NULL error_offset ok");
    anjson_free(ok_doc);
    printf("parse failure: handle=0 error_offset=4 invalid_arg=0/0 empty=1\n");

    CHECK(ptype(doc, "") == ANJSON_TYPE_OBJECT, "root empty path");
    CHECK(anjson_path_type(doc, NULL, 0) == ANJSON_TYPE_OBJECT,
          "root NULL path len 0");
    CHECK(ptype(doc, "a") == ANJSON_TYPE_INT, "a int");
    CHECK(ptype(doc, "b") == ANJSON_TYPE_STRING, "b string");
    CHECK(ptype(doc, "c") == ANJSON_TYPE_ARRAY, "c array");
    CHECK(ptype(doc, "c/0") == ANJSON_TYPE_BOOL, "c/0 bool");
    CHECK(ptype(doc, "c/1") == ANJSON_TYPE_NULL, "c/1 null");
    CHECK(ptype(doc, "c/2") == ANJSON_TYPE_REAL, "c/2 real");
    CHECK(ptype(doc, "d/e") == ANJSON_TYPE_STRING, "d/e string");
    CHECK(ptype(doc, "missing") == ANJSON_TYPE_INVALID, "missing type");
    CHECK(anjson_path_type(doc, NULL, 1) == ANJSON_TYPE_INVALID,
          "NULL path len 1 invalid");
    CHECK(anjson_path_type(0, (const uint8_t *)"a", 1) == ANJSON_TYPE_INVALID,
          "doc 0 path_type invalid");

    CHECK(plen(doc, "") == 4, "root len 4");
    CHECK(plen(doc, "c") == 3, "c len 3");
    CHECK(plen(doc, "d") == 1, "d len 1");
    CHECK(plen(doc, "a") == -1, "a len -1");
    CHECK(plen(doc, "missing") == -1, "missing len -1");
    CHECK(anjson_path_len(doc, NULL, 1) == -1, "NULL path len 1");

    CHECK(pu64(doc, "a", 99) == 42, "u64 a");
    CHECK(pu64(doc, "missing", 99) == 99, "u64 missing fallback");
    CHECK(pu64(doc, "b", 99) == 99, "u64 mismatch fallback");
    CHECK(pi64(doc, "a", -7) == 42, "i64 a");
    CHECK(pi64(doc, "missing", -7) == -7, "i64 fallback");
    CHECK(fabs(pf64(doc, "c/2", 0.0) - 1.5) < 1e-12, "f64 c/2");
    CHECK(fabs(pf64(doc, "missing", 2.5) - 2.5) < 1e-12, "f64 fallback");
    CHECK(pbool(doc, "c/0", false) == true, "bool true");
    CHECK(pbool(doc, "c/2", false) == false, "bool mismatch fallback");
    CHECK(anjson_path_u64(0, (const uint8_t *)"a", 1, 55) == 55,
          "doc 0 fallback");
    printf("queries: path_type/len/u64/i64/f64/bool ok\n");

    uint8_t out[64];
    size_t n = 0xDEAD;
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(doc, "d/e", out, 4, &n) == ANJSON_OK && n == 3,
          "d/e with NUL cap");
    CHECK(memcmp(out, "x\ny", 3) == 0 && out[3] == 0, "d/e decoded + NUL");
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(doc, "d/e", out, 3, &n) == ANJSON_OK && n == 3,
          "d/e exact cap");
    CHECK(memcmp(out, "x\ny", 3) == 0 && out[3] == 0xAA,
          "d/e exact cap no NUL");
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(doc, "d/e", out, 2, &n) == ANJSON_ERR_BUFFER_TOO_SMALL &&
              n == 3,
          "d/e too small reports required");
    CHECK(out[0] == 0xAA && out[1] == 0xAA, "d/e too small untouched");
    n = 0xDEAD;
    CHECK(anjson_path_string(doc, (const uint8_t *)"d/e", 3, NULL, 0, &n) ==
                  ANJSON_ERR_BUFFER_TOO_SMALL &&
              n == 3,
          "d/e NULL size query");
    n = 0xDEAD;
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(doc, "a", out, 8, &n) == ANJSON_ERR_MISSING && n == 0,
          "non-string missing");
    CHECK(out[0] == 0xAA, "missing leaves out untouched");
    n = 0xDEAD;
    CHECK(pstr(doc, "missing", out, 8, &n) == ANJSON_ERR_MISSING && n == 0,
          "missing path");
    n = 0xDEAD;
    CHECK(anjson_path_string(doc, (const uint8_t *)"b", 1, NULL, 1, &n) ==
                  ANJSON_ERR_INVALID_ARGUMENT &&
              n == 0,
          "out NULL cap>0 invalid");
    CHECK(anjson_path_string(doc, (const uint8_t *)"b", 1, out, 8, NULL) ==
              ANJSON_ERR_INVALID_ARGUMENT,
          "out_len NULL invalid");
    n = 0xDEAD;
    CHECK(anjson_path_string(doc, NULL, 1, out, 8, &n) ==
                  ANJSON_ERR_INVALID_ARGUMENT &&
              n == 0,
          "path NULL len>0 invalid");

    size_t roff = 0xDEAD;
    int64_t root_doc = parse_text("\"root\"", &roff);
    CHECK(root_doc > 0 && roff == 0, "root string parse");
    memset(out, 0xAA, sizeof(out));
    CHECK(anjson_path_string(root_doc, NULL, 0, out, 5, &n) == ANJSON_OK &&
              n == 4 && memcmp(out, "root", 4) == 0 && out[4] == 0,
          "root path NULL,0");
    anjson_free(root_doc);

    int64_t empty_doc = parse_text("{\"empty\":\"\",\"neg\":-17}", &roff);
    CHECK(empty_doc > 0 && roff == 0, "empty doc parse");
    n = 0xDEAD;
    CHECK(anjson_path_string(empty_doc, (const uint8_t *)"empty", 5, NULL, 0,
                             &n) == ANJSON_OK &&
              n == 0,
          "empty string NULL query ok");
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(empty_doc, "empty", out, 1, &n) == ANJSON_OK && n == 0 &&
              out[0] == 0,
          "empty string writes NUL");
    CHECK(pi64(empty_doc, "neg", 0) == -17, "negative i64");
    anjson_free(empty_doc);
    printf("path_string: escape decode/exact-cap/NUL/too-small/missing/empty/root/NULL ok\n");

    const char *good = "{\"a\":1}";
    n = 0xDEAD;
    CHECK(anjson_validate((const uint8_t *)good, strlen(good), &n) == 0 &&
              n == 0,
          "validate valid");
    const char *badp = "[1,]";
    n = 0xDEAD;
    CHECK(anjson_validate((const uint8_t *)badp, 4, &n) == 4 && n == 4,
          "validate invalid offset");
    n = 0xDEAD;
    CHECK(anjson_validate((const uint8_t *)"", 0, &n) == 1 && n == 1,
          "validate empty offset 1");
    n = 0xDEAD;
    CHECK(anjson_validate(NULL, 2, &n) == 0 && n == 0,
          "validate NULL len>0 invalid");
    CHECK(anjson_validate((const uint8_t *)good, strlen(good), NULL) == 0,
          "validate NULL error_offset");
    printf("validate: valid=0 invalid=4 NULL_len>0=0\n");

    const char *src = "{ \"a\" : 42 , \"b\" : \" h i \" }";
    const char *want = "{\"a\":42,\"b\":\" h i \"}";
    size_t wlen = strlen(want);
    n = 0xDEAD;
    CHECK(anjson_minify((const uint8_t *)src, strlen(src), NULL, 0, &n) ==
                  ANJSON_ERR_BUFFER_TOO_SMALL &&
              n == wlen,
          "minify NULL size query");
    memset(out, 0xAA, sizeof(out));
    n = 0xDEAD;
    CHECK(anjson_minify((const uint8_t *)src, strlen(src), out, wlen - 1,
                        &n) == ANJSON_ERR_BUFFER_TOO_SMALL &&
              n == wlen,
          "minify too small");
    CHECK(out[0] == 0xAA, "minify too small untouched");
    memset(out, 0xAA, sizeof(out));
    CHECK(anjson_minify((const uint8_t *)src, strlen(src), out, wlen, &n) ==
                  ANJSON_OK &&
              n == wlen && memcmp(out, want, wlen) == 0 &&
              out[wlen] == 0xAA,
          "minify exact cap no NUL");
    memset(out, 0xAA, sizeof(out));
    CHECK(anjson_minify((const uint8_t *)src, strlen(src), out, wlen + 1,
                        &n) == ANJSON_OK &&
              n == wlen && memcmp(out, want, wlen) == 0 &&
              out[wlen] == 0,
          "minify with NUL");
    const char *already = "{\"a\":1}";
    memset(out, 0xAA, sizeof(out));
    CHECK(anjson_minify((const uint8_t *)already, strlen(already), out,
                        strlen(already) + 1, &n) == ANJSON_OK &&
              n == strlen(already) &&
              memcmp(out, already, strlen(already)) == 0 && out[strlen(already)] == 0,
          "minify already-minified");
    n = 0xDEAD;
    CHECK(anjson_minify((const uint8_t *)badp, 4, out, 8, &n) ==
                  ANJSON_ERR_PARSE &&
              n == 0,
          "minify invalid JSON");
    CHECK(anjson_minify((const uint8_t *)src, strlen(src), out, 8, NULL) ==
              ANJSON_ERR_INVALID_ARGUMENT,
          "minify out_len NULL");
    n = 0xDEAD;
    CHECK(anjson_minify(NULL, 2, out, 8, &n) == ANJSON_ERR_INVALID_ARGUMENT &&
              n == 0,
          "minify data NULL");
    n = 0xDEAD;
    CHECK(anjson_minify((const uint8_t *)src, strlen(src), NULL, 8, &n) ==
                  ANJSON_ERR_INVALID_ARGUMENT &&
              n == 0,
          "minify out NULL cap>0");
    printf("minify: ok=%zu bytes, invalid_json=%d, too_small=%d\n", wlen,
           ANJSON_ERR_PARSE, ANJSON_ERR_BUFFER_TOO_SMALL);

    size_t big_len = build_doc_34k();
    CHECK(big_len > 30000, "34KB generated size");
    n = 0xDEAD;
    int64_t bdoc = anjson_parse((const uint8_t *)big_doc, big_len, &n);
    CHECK(bdoc > 0 && n == 0, "34KB parse");
    CHECK(anjson_type(bdoc) == ANJSON_TYPE_OBJECT, "34KB root");
    CHECK(plen(bdoc, "items") == 250, "34KB items len");
    CHECK(plen(bdoc, "items/0/tags") == 3, "34KB tags len");
    CHECK(pu64(bdoc, "items/249/id", 0) == 249, "34KB id 249");
    CHECK(pi64(bdoc, "count", 0) == 250, "34KB count");
    CHECK(fabs(pf64(bdoc, "items/3/score", 0.0) - 3.75) < 1e-12,
          "34KB score");
    CHECK(pbool(bdoc, "items/0/active", false) == true, "34KB active true");
    CHECK(pbool(bdoc, "items/1/active", true) == false, "34KB active false");
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(bdoc, "items/249/name", out, 16, &n) == ANJSON_OK && n == 9 &&
              memcmp(out, "item-0249", 9) == 0 && out[9] == 0,
          "34KB name");
    memset(out, 0xAA, sizeof(out));
    CHECK(pstr(bdoc, "items/0/meta/note", out, 16, &n) == ANJSON_OK &&
              n == 10 && memcmp(out, "json-bench", 10) == 0 && out[10] == 0,
          "34KB note");
    printf("34KB: parsed bytes=%zu items=%lld id249=%llu score3=%.2f active1=%d\n",
           big_len, (long long)plen(bdoc, "items"),
           (unsigned long long)pu64(bdoc, "items/249/id", 0),
           pf64(bdoc, "items/3/score", 0.0),
           (int)pbool(bdoc, "items/1/active", true));

    anjson_free(doc);
    anjson_free(bdoc);
    anjson_free(0);
    anjson_free(-1);
    CHECK(anjson_type(0) == 0, "type 0 invalid");
    printf("free: valid/0/-1 no crash\n");

    for (int i = 0; i < 500; i++) {
        size_t loff = 0xDEAD;
        int64_t d = parse_text(SMALL, &loff);
        if (d <= 0 || loff != 0 || ptype(d, "c/2") != ANJSON_TYPE_REAL ||
            pu64(d, "a", 0) != 42 ||
            pstr(d, "d/e", out, 3, &n) != ANJSON_OK) {
            fprintf(stderr, "capi_c_smoke FAIL: loop at %d\n", i);
            return 1;
        }
        anjson_free(d);
    }
    printf("loop: 500 parse/query/free cycles ok\n");

    /* --- DOM access, iteration and RFC 6901 JSON Pointer --- */
    {
        const char *dj =
            "{\"obj\":{\"a\":1,\"nested\":{\"k\":\"v\"}},"
            "\"arr\":[1,\"two\",3.5,true,null,[],{},[7,{\"z\":8}]],"
            "\"empty_obj\":{},\"empty_arr\":[],"
            "\"u\":\"h\\u00e9\\u4e2d\",\"esc\":\"a\\nb\","
            "\"slash/key\":10,\"tilde~key\":20,\"quote\\\"key\":30,"
            "\"nul\\u0000key\":40,\"dup\":1,\"dup\":2,"
            "\"long\":\"LLLL\","
            "\"i64min\":-9223372036854775808,"
            "\"i64max\":9223372036854775807,"
            "\"u64max\":18446744073709551615,"
            "\"neg\":-17,\"real\":1.5,\"tiny\":1e-300,"
            "\"f\":false,\"t\":true,\"n\":null}";
        size_t doff = 0xDEAD;
        int64_t dd = anjson_parse((const uint8_t *)dj, strlen(dj), &doff);
        CHECK(dd > 0 && doff == 0, "dom doc parse");
        anjson_val dr = anjson_doc_root(dd);
        CHECK(dr != NULL, "doc_root non-null");
        CHECK(anjson_val_type(dr) == ANJSON_TYPE_OBJECT, "val_type object");
        CHECK(anjson_obj_len(dr) == 22, "obj_len 22");
        CHECK(anjson_val_is_null(dr) == false, "root not null");
        CHECK(anjson_obj_len(NULL) == -1 && anjson_arr_len(NULL) == -1 &&
                  anjson_str_len(NULL) == -1,
              "len NULL -1");
        CHECK(anjson_val_type(NULL) == ANJSON_TYPE_INVALID &&
                  anjson_val_is_null(NULL) == false,
              "val_type NULL");
        anjson_val dobj = anjson_obj_get(dr, "obj");
        CHECK(dobj != NULL && anjson_obj_len(dobj) == 2, "obj_get cstr");
        CHECK(anjson_arr_len(dobj) == -1 && anjson_str_len(dobj) == -1,
              "mismatched len -1");
        anjson_val dnest = anjson_obj_getn(dobj, (const uint8_t *)"nested", 6);
        CHECK(dnest != NULL && anjson_val_type(dnest) == ANJSON_TYPE_OBJECT,
              "obj_getn nested");
        anjson_val dkv = anjson_obj_getn(dnest, (const uint8_t *)"k", 1);
        size_t sn = 0xDEAD;
        const uint8_t *sp = anjson_str_data(dkv, &sn);
        CHECK(sp != NULL && sn == 1 && memcmp(sp, "v", 1) == 0, "str_data");
        CHECK(anjson_str_len(dkv) == 1, "str_len");
        CHECK(anjson_obj_getn(dobj, (const uint8_t *)"a", 0) == NULL,
              "obj_getn wrong len");
        CHECK(anjson_obj_getn(dobj, (const uint8_t *)"a", 1) != NULL,
              "obj_getn len 1");
        CHECK(anjson_obj_get(dobj, NULL) == NULL, "obj_get NULL key");
        CHECK(anjson_obj_getn(dobj, NULL, 1) == NULL,
              "obj_getn NULL key len>0");
        CHECK(anjson_obj_get(dobj, "missing") == NULL, "obj_get missing");

        const char *ek = "{\"\":42}";
        int64_t ed = anjson_parse((const uint8_t *)ek, strlen(ek), NULL);
        anjson_val er = anjson_doc_root(ed);
        anjson_val ev0 = anjson_obj_getn(er, NULL, 0);
        CHECK(ev0 != NULL && anjson_val_u64(ev0, 0) == 42,
              "obj_getn NULL/0 empty key");
        CHECK(anjson_obj_getn(er, (const uint8_t *)"", 0) != NULL,
              "obj_getn empty key");
        anjson_free(ed);

        anjson_val du = anjson_obj_getn(dr, (const uint8_t *)"u", 1);
        sp = anjson_str_data(du, &sn);
        CHECK(sp != NULL && sn == 6 &&
                  memcmp(sp, "h\xC3\xA9\xE4\xB8\xAD", 6) == 0,
              "unicode string decode");
        anjson_val desc = anjson_obj_get(dr, "esc");
        sp = anjson_str_data(desc, &sn);
        CHECK(sp != NULL && sn == 3 && memcmp(sp, "a\nb", 3) == 0,
              "escaped string decode");
        anjson_val dslash = anjson_obj_getn(dr, (const uint8_t *)"slash/key", 9);
        anjson_val dtilde = anjson_obj_getn(dr, (const uint8_t *)"tilde~key", 9);
        anjson_val dquote = anjson_obj_getn(dr, (const uint8_t *)"quote\"key", 9);
        anjson_val dnul = anjson_obj_getn(dr, (const uint8_t *)"nul\0key", 7);
        CHECK(dslash && anjson_val_u64(dslash, 0) == 10, "escaped key slash");
        CHECK(dtilde && anjson_val_u64(dtilde, 0) == 20, "escaped key tilde");
        CHECK(dquote && anjson_val_u64(dquote, 0) == 30, "escaped key quote");
        CHECK(dnul && anjson_val_u64(dnul, 0) == 40, "NUL key obj_getn");

        /* str_copy buffer semantics */
        uint8_t sbuf[16];
        memset(sbuf, 0xAA, sizeof(sbuf));
        size_t on = 0xDEAD;
        CHECK(anjson_str_copy(desc, sbuf, 4, &on) == ANJSON_OK && on == 3 &&
                  memcmp(sbuf, "a\nb", 3) == 0 && sbuf[3] == 0,
              "str_copy NUL cap");
        memset(sbuf, 0xAA, sizeof(sbuf));
        CHECK(anjson_str_copy(desc, sbuf, 3, &on) == ANJSON_OK && on == 3 &&
                  sbuf[3] == 0xAA,
              "str_copy exact cap");
        memset(sbuf, 0xAA, sizeof(sbuf));
        CHECK(anjson_str_copy(desc, sbuf, 2, &on) ==
                      ANJSON_ERR_BUFFER_TOO_SMALL &&
                  on == 3 && sbuf[0] == 0xAA,
              "str_copy too small");
        on = 0xDEAD;
        CHECK(anjson_str_copy(dobj, sbuf, 8, &on) == ANJSON_ERR_MISSING &&
                  on == 0,
              "str_copy non-string");
        CHECK(anjson_str_copy(desc, sbuf, 8, NULL) ==
                  ANJSON_ERR_INVALID_ARGUMENT,
              "str_copy out_len NULL");

        /* numeric/bool/null/raw getters */
        CHECK(anjson_val_i64(anjson_obj_get(dr, "i64min"), 7) ==
                  INT64_MIN,
              "i64 min");
        CHECK(anjson_val_i64(anjson_obj_get(dr, "i64max"), 7) ==
                  INT64_MAX,
              "i64 max");
        CHECK(anjson_val_u64(anjson_obj_get(dr, "u64max"), 7) ==
                  UINT64_MAX,
              "u64 max");
        CHECK(anjson_val_i64(anjson_obj_get(dr, "u64max"), -9) == -9,
              "i64 overflow fallback");
        CHECK(anjson_val_u64(anjson_obj_get(dr, "neg"), 99) == 99,
              "u64 negative fallback");
        CHECK(anjson_val_i64(anjson_obj_get(dr, "neg"), 0) == -17,
              "negative i64");
        CHECK(fabs(anjson_val_f64(anjson_obj_get(dr, "real"), 0.0) - 1.5) <
                  1e-12,
              "real f64");
        CHECK(anjson_val_i64(anjson_obj_get(dr, "real"), 55) == 55,
              "i64 real fallback");
        CHECK(anjson_val_bool(anjson_obj_get(dr, "t"), false) == true,
              "bool true");
        CHECK(anjson_val_bool(anjson_obj_get(dr, "f"), true) == false,
              "bool false");
        CHECK(anjson_val_bool(anjson_obj_get(dr, "n"), true) == true,
              "bool mismatch fallback");
        anjson_val dnull = anjson_obj_get(dr, "n");
        CHECK(dnull != NULL && anjson_val_is_null(dnull) == true,
              "null handle");
        uint64_t rawreal = anjson_val_raw(anjson_obj_get(dr, "real"), 0);
        double rd = 1.5;
        uint64_t rd_bits = 0;
        memcpy(&rd_bits, &rd, 8);
        CHECK(rawreal == rd_bits, "val_raw real bits");
        CHECK(anjson_val_raw(dnull, 0) == 0, "val_raw null");
        CHECK(anjson_val_raw(anjson_obj_get(dr, "t"), 0) == 1,
              "val_raw bool");
        CHECK(anjson_val_raw(du, 44) == 44, "val_raw mismatch");
        CHECK(anjson_val_i64(NULL, 111) == 111 &&
                  anjson_val_u64(NULL, 112) == 112 &&
                  anjson_val_raw(NULL, 113) == 113,
              "NULL getters fallback");
        CHECK(anjson_val_bool(NULL, true) == true &&
                  fabs(anjson_val_f64(NULL, 2.5) - 2.5) < 1e-12,
              "NULL bool/f64 fallback");

        /* arrays, nested containers and empty containers */
        anjson_val darr = anjson_obj_get(dr, "arr");
        CHECK(anjson_arr_len(darr) == 8, "arr_len 8");
        CHECK(anjson_val_type(anjson_arr_get_first(darr)) == ANJSON_TYPE_INT,
              "arr first");
        CHECK(anjson_val_type(anjson_arr_get_last(darr)) == ANJSON_TYPE_ARRAY,
              "arr last");
        CHECK(anjson_val_type(anjson_arr_get(darr, 0)) == ANJSON_TYPE_INT,
              "arr 0");
        CHECK(anjson_val_type(anjson_arr_get(darr, 1)) == ANJSON_TYPE_STRING,
              "arr 1");
        CHECK(anjson_val_type(anjson_arr_get(darr, 2)) == ANJSON_TYPE_REAL,
              "arr 2");
        CHECK(anjson_val_type(anjson_arr_get(darr, 3)) == ANJSON_TYPE_BOOL,
              "arr 3");
        CHECK(anjson_val_is_null(anjson_arr_get(darr, 4)) == true,
              "arr 4 null");
        CHECK(anjson_val_type(anjson_arr_get(darr, 5)) == ANJSON_TYPE_ARRAY &&
                  anjson_arr_len(anjson_arr_get(darr, 5)) == 0,
              "arr 5 empty arr");
        CHECK(anjson_val_type(anjson_arr_get(darr, 6)) == ANJSON_TYPE_OBJECT &&
                  anjson_obj_len(anjson_arr_get(darr, 6)) == 0,
              "arr 6 empty obj");
        anjson_val dsub = anjson_arr_get(darr, 7);
        CHECK(dsub != NULL && anjson_arr_len(dsub) == 2 &&
                  anjson_val_u64(anjson_arr_get(dsub, 0), 0) == 7 &&
                  anjson_val_u64(anjson_obj_get(
                                     anjson_arr_get(dsub, 1), "z"),
                                 0) == 8,
              "arr 7 nested");
        CHECK(anjson_arr_get(darr, 8) == NULL &&
                  anjson_arr_get(darr, 999999) == NULL &&
                  anjson_arr_get(NULL, 0) == NULL,
              "arr bounds/NULL");
        {
            const char *bj = "[1,\"x\"]";
            int64_t bd = anjson_parse((const uint8_t *)bj, strlen(bj), NULL);
            anjson_val br = anjson_doc_root(bd);
            CHECK(anjson_arr_get(br, 1) != NULL &&
                      anjson_val_type(anjson_arr_get(br, 1)) ==
                          ANJSON_TYPE_STRING &&
                      anjson_arr_get(br, 2) == NULL &&
                      anjson_arr_get(br, 3) == NULL &&
                      anjson_arr_get(br, 4) == NULL,
                  "arr short bounds idx1..3");
            anjson_free(bd);
        }
        CHECK(anjson_arr_get(dobj, 0) == NULL, "arr_get on object");
        anjson_val dempty = anjson_obj_get(dr, "empty_arr");
        CHECK(anjson_arr_get_first(dempty) == NULL &&
                  anjson_arr_get_last(dempty) == NULL &&
                  anjson_arr_get(dempty, 1) == NULL &&
                  anjson_arr_get(dempty, 2) == NULL &&
                  anjson_arr_get(dempty, 3) == NULL,
              "empty arr first/last/bounds");
        const char *sj = "[{\"a\":1},[2,3],4,{\"b\":[5,6]},7]";
        int64_t sd = anjson_parse((const uint8_t *)sj, strlen(sj), NULL);
        anjson_val sr = anjson_doc_root(sd);
        CHECK(anjson_arr_len(sr) == 5, "skip arr len");
        CHECK(anjson_val_u64(anjson_obj_get(anjson_arr_get(sr, 0), "a"), 0) == 1,
              "skip 0");
        CHECK(anjson_val_u64(anjson_arr_get(anjson_arr_get(sr, 1), 1), 0) == 3,
              "skip 1");
        CHECK(anjson_val_u64(anjson_arr_get(sr, 2), 0) == 4, "skip 2");
        CHECK(anjson_val_u64(anjson_arr_get(
                                 anjson_obj_get(anjson_arr_get(sr, 3), "b"), 0),
                             0) == 5,
              "skip 3");
        CHECK(anjson_val_u64(anjson_arr_get(sr, 4), 0) == 7, "skip 4");
        anjson_free(sd);

        /* duplicate keys: first lookup, iteration preserves all */
        const char *dups = "{\"a\":1,\"b\":2,\"a\":3,\"a\":4,\"c\":5}";
        int64_t dupd = anjson_parse((const uint8_t *)dups, strlen(dups), NULL);
        anjson_val dupr = anjson_doc_root(dupd);
        CHECK(anjson_obj_len(dupr) == 5, "dup obj len");
        CHECK(anjson_val_u64(anjson_obj_get(dupr, "a"), 0) == 1,
              "dup first lookup");
        anjson_obj_iter dupit;
        CHECK(anjson_obj_iter_init(dupr, &dupit) == true, "dup iter init");
        anjson_kv dkv2;
        const char *dupk[5];
        size_t dupl[5];
        uint64_t dupv[5];
        int dn = 0;
        while (anjson_obj_iter_next_kv(&dupit, &dkv2) == 1 && dn < 5) {
            dupk[dn] = (const char *)dkv2.key;
            dupl[dn] = dkv2.key_len;
            dupv[dn] = anjson_val_u64(dkv2.val, 0);
            dn++;
        }
        CHECK(dn == 5 && dupl[0] == 1 && dupk[0][0] == 'a' && dupv[0] == 1 &&
                  dupk[1][0] == 'b' && dupv[1] == 2 &&
                  dupk[2][0] == 'a' && dupv[2] == 3 &&
                  dupk[3][0] == 'a' && dupv[3] == 4 &&
                  dupk[4][0] == 'c' && dupv[4] == 5,
              "dup iterator order/values");
        anjson_obj_iter_free(&dupit);
        anjson_free(dupd);

        /* object iterator: full traversal, order, counts, empty/invalid */
        anjson_obj_iter oit;
        CHECK(anjson_obj_iter_init(dr, &oit) == true, "obj iter init");
        CHECK(anjson_obj_iter_has_next(&oit) == true, "obj iter has_next");
        const char *want_order[22] = {
            "obj", "arr", "empty_obj", "empty_arr", "u", "esc",
            "slash/key", "tilde~key", "quote\"key", "nul\0key", "dup",
            "dup", "long", "i64min", "i64max", "u64max", "neg", "real",
            "tiny", "f", "t", "n"
        };
        size_t want_len[22] = {3, 3, 9, 9, 1, 3, 9, 9, 9, 7, 3, 3, 4, 6,
                               6, 6, 3, 4, 4, 1, 1, 1};
        int oi = 0;
        anjson_kv one;
        while (anjson_obj_iter_next_kv(&oit, &one) == 1) {
            if (oi < 22) {
                CHECK(one.key != NULL && one.key_len == want_len[oi] &&
                          memcmp(one.key, want_order[oi], want_len[oi]) == 0 &&
                          anjson_val_type(one.val) != ANJSON_TYPE_INVALID,
                      "object iter entry");
            }
            oi++;
        }
        CHECK(oi == 22, "object iter count 22");
        /* next + key API agrees on a small object */
        anjson_obj_iter oit2;
        CHECK(anjson_obj_iter_init(dobj, &oit2) == true, "obj iter2 init");
        anjson_val v2 = anjson_obj_iter_next(&oit2);
        size_t kl2 = 0;
        const uint8_t *kp2 = anjson_obj_iter_key(&oit2, &kl2);
        CHECK(v2 != NULL && kp2 != NULL && kl2 == 1 && kp2[0] == 'a',
              "obj iter next/key");
        v2 = anjson_obj_iter_next(&oit2);
        kp2 = anjson_obj_iter_key(&oit2, &kl2);
        CHECK(v2 != NULL && kp2 != NULL && kl2 == 6 &&
                  memcmp(kp2, "nested", 6) == 0,
              "obj iter second key");
        CHECK(anjson_obj_iter_next(&oit2) == NULL, "obj iter end NULL");
        anjson_obj_iter_free(&oit2);
        CHECK(anjson_obj_iter_init(anjson_obj_get(dr, "empty_obj"), &oit2) ==
                  true &&
                  anjson_obj_iter_has_next(&oit2) == false &&
                  anjson_obj_iter_next(&oit2) == NULL,
              "empty obj iter");
        CHECK(anjson_obj_iter_init(darr, &oit2) == false &&
                  anjson_obj_iter_init(NULL, &oit2) == false &&
                  anjson_obj_iter_init(dr, NULL) == false,
              "obj iter invalid init");
        CHECK(anjson_obj_iter_next(NULL) == NULL &&
                  anjson_obj_iter_key(NULL, NULL) == NULL &&
                  anjson_obj_iter_next_kv(NULL, &one) == -1 &&
                  anjson_obj_iter_next_kv(&oit2, NULL) == -1 &&
                  anjson_obj_iter_has_next(NULL) == false,
              "obj iter invalid calls");

        /* array iterator */
        anjson_arr_iter ait;
        CHECK(anjson_arr_iter_init(darr, &ait) == true, "arr iter init");
        CHECK(anjson_arr_iter_has_next(&ait) == true, "arr iter has_next");
        int atypes[8];
        int ai = 0;
        anjson_val av;
        while ((av = anjson_arr_iter_next(&ait)) != NULL && ai < 8) {
            atypes[ai++] = (int)anjson_val_type(av);
        }
        CHECK(ai == 8 && atypes[0] == ANJSON_TYPE_INT &&
                  atypes[1] == ANJSON_TYPE_STRING &&
                  atypes[2] == ANJSON_TYPE_REAL &&
                  atypes[3] == ANJSON_TYPE_BOOL &&
                  atypes[4] == ANJSON_TYPE_NULL &&
                  atypes[5] == ANJSON_TYPE_ARRAY &&
                  atypes[6] == ANJSON_TYPE_OBJECT &&
                  atypes[7] == ANJSON_TYPE_ARRAY &&
                  anjson_arr_iter_next(&ait) == NULL,
              "arr iterator order/types");
        anjson_arr_iter_free(&ait);
        CHECK(anjson_arr_iter_init(anjson_obj_get(dr, "empty_arr"), &ait) ==
                  true &&
                  anjson_arr_iter_has_next(&ait) == false &&
                  anjson_arr_iter_next(&ait) == NULL,
              "empty arr iter");
        CHECK(anjson_arr_iter_init(dobj, &ait) == false &&
                  anjson_arr_iter_init(NULL, &ait) == false &&
                  anjson_arr_iter_init(darr, NULL) == false,
              "arr iter invalid init");
        CHECK(anjson_arr_iter_next(NULL) == NULL &&
                  anjson_arr_iter_has_next(NULL) == false,
              "arr iter invalid calls");

        /* RFC 6901 JSON Pointer */
        CHECK(anjson_ptr_get(dd, NULL, 0) != NULL &&
                  anjson_val_type(anjson_ptr_get(dd, NULL, 0)) ==
                      ANJSON_TYPE_OBJECT,
              "ptr empty/NULL root");
        anjson_val pv = anjson_ptr_get(dd, (const uint8_t *)"/obj/a", 6);
        CHECK(pv != NULL && anjson_val_u64(pv, 0) == 1, "ptr nested");
        pv = anjson_ptr_get(dd, (const uint8_t *)"/arr/7/1/z", 10);
        CHECK(pv != NULL && anjson_val_u64(pv, 0) == 8, "ptr deep arr");
        pv = anjson_ptr_get(dd, (const uint8_t *)"/n", 2);
        CHECK(pv != NULL && anjson_val_is_null(pv) == true, "ptr null non-null");
        CHECK(anjson_ptr_get(dd, (const uint8_t *)"/missing", 8) == NULL,
              "ptr missing");
        CHECK(anjson_ptr_get(dd, (const uint8_t *)"/obj/a/x", 8) == NULL,
              "ptr type mismatch");
        CHECK(anjson_ptr_get(dd, (const uint8_t *)"/arr/01", 7) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/00", 7) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/-", 6) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/-1", 7) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/+1", 7) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/a", 6) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/", 5) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/arr/8", 6) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)
                                         "/arr/99999999999999999999999", 26) ==
                      NULL,
              "ptr invalid array tokens");
        CHECK(anjson_ptr_get(dd, (const uint8_t *)"noslash", 7) == NULL,
              "ptr no leading slash");
        CHECK(anjson_ptr_get(dd, (const uint8_t *)"/a~2b", 5) == NULL &&
                  anjson_ptr_get(dd, (const uint8_t *)"/a~", 3) == NULL,
              "ptr invalid escapes");
        CHECK(anjson_ptr_get(0, NULL, 0) == NULL &&
                  anjson_ptr_get(-1, NULL, 0) == NULL &&
                  anjson_ptr_get(dd, NULL, 1) == NULL,
              "ptr invalid args");
        CHECK(anjson_val_u64(
                  anjson_ptr_get(dd, (const uint8_t *)"/slash~1key", 11), 0) ==
                  10,
              "ptr ~1");
        CHECK(anjson_val_u64(
                  anjson_ptr_get(dd, (const uint8_t *)"/tilde~0key", 11), 0) ==
                  20,
              "ptr ~0");
        CHECK(anjson_ptr_get(dd, (const uint8_t *)"/slash~01key", 12) == NULL,
              "ptr ~01 left-to-right");
        pv = anjson_ptr_get(dd, (const uint8_t *)"/nul\0key", 8);
        CHECK(pv != NULL && anjson_val_u64(pv, 0) == 40, "ptr NUL token");
        const char *pj = "{\"a/b\":1,\"m~n\":2,\"~1\":3,\"~0\":4,\"\":5,"
                         "\"a\":{\"b\":[6,7]}}";
        int64_t pd = anjson_parse((const uint8_t *)pj, strlen(pj), NULL);
        CHECK(anjson_val_u64(anjson_ptr_get(pd, (const uint8_t *)"/a~1b", 5),
                             0) == 1,
              "ptr esc doc a/b");
        CHECK(anjson_val_u64(anjson_ptr_get(pd, (const uint8_t *)"/m~0n", 5),
                             0) == 2,
              "ptr esc doc m~n");
        CHECK(anjson_val_u64(anjson_ptr_get(pd, (const uint8_t *)"/~01", 4),
                             0) == 3,
              "ptr esc doc ~1");
        CHECK(anjson_val_u64(anjson_ptr_get(pd, (const uint8_t *)"/~00", 4),
                             0) == 4,
              "ptr esc doc ~0");
        CHECK(anjson_val_u64(anjson_ptr_get(pd, (const uint8_t *)"/", 1), 0) ==
                  5,
              "ptr esc doc empty key");
        CHECK(anjson_val_u64(anjson_ptr_get(pd, (const uint8_t *)"/a/b/1", 6),
                             0) == 7,
              "ptr esc doc nested");
        anjson_free(pd);
        /* pointer longer than the 48-byte cache line */
        char long_key[81];
        memset(long_key, 'k', 80);
        long_key[80] = '\0';
        char long_json[256];
        snprintf(long_json, sizeof(long_json), "{\"%s\":{\"v\":9}}", long_key);
        int64_t ld = anjson_parse((const uint8_t *)long_json,
                                  strlen(long_json), NULL);
        char long_ptr[128];
        snprintf(long_ptr, sizeof(long_ptr), "/%s/v", long_key);
        CHECK(anjson_val_u64(anjson_ptr_get(ld, (const uint8_t *)long_ptr,
                                            strlen(long_ptr)),
                             0) == 9,
              "ptr long path");
        anjson_free(ld);
        /* long string data/copy (> small threshold and long cap) */
        char long_str_json[5200];
        long_str_json[0] = '{';
        memcpy(long_str_json + 1, "\"s\":\"", 5);
        memset(long_str_json + 6, 'x', 5000);
        memcpy(long_str_json + 5006, "\"}", 2);
        long_str_json[5008] = '\0';
        int64_t lsd = anjson_parse((const uint8_t *)long_str_json,
                                   strlen(long_str_json), NULL);
        anjson_val lsv = anjson_obj_get(anjson_doc_root(lsd), "s");
        sp = anjson_str_data(lsv, &sn);
        CHECK(sp != NULL && sn == 5000 && sp[0] == 'x' && sp[4999] == 'x',
              "long string data");
        uint8_t *lbuf = (uint8_t *)malloc(5001);
        CHECK(lbuf != NULL &&
                  anjson_str_copy(lsv, lbuf, 5001, &on) == ANJSON_OK &&
                  on == 5000 && lbuf[5000] == 0 && memcmp(lbuf, sp, 5000) == 0,
              "long string copy");
        free(lbuf);
        anjson_free(lsd);
        /* key and string longer than the 16-bit packed length sentinel */
        size_t lklen = 66000, lvlen = 66000;
        char *lj = (char *)malloc(2 * lklen + 32);
        char *lk = (char *)malloc(lklen + 1);
        CHECK(lj != NULL && lk != NULL, "long key buffers");
        memset(lk, 'K', lklen); lk[lklen] = 0;
        size_t lp = 0;
        lj[lp++] = '{'; lj[lp++] = '"';
        memset(lj + lp, 'K', lklen); lp += lklen;
        lj[lp++] = '"'; lj[lp++] = ':'; lj[lp++] = '"';
        memset(lj + lp, 'V', lvlen); lp += lvlen;
        lj[lp++] = '"'; lj[lp++] = '}'; lj[lp] = 0;
        int64_t lkd = anjson_parse((const uint8_t *)lj, lp, NULL);
        anjson_val lkr = anjson_doc_root(lkd);
        anjson_val lkv = anjson_obj_getn(lkr, (const uint8_t *)lk, lklen);
        CHECK(lkv != NULL && anjson_str_len(lkv) == (int64_t)lvlen,
              "long key lookup and long string len");
        sp = anjson_str_data(lkv, &sn);
        CHECK(sp != NULL && sn == lvlen && sp[0] == 'V' && sp[lvlen - 1] == 'V',
              "long string data > 65534");
        anjson_obj_iter lkit;
        CHECK(anjson_obj_iter_init(lkr, &lkit) == true, "long key iter init");
        anjson_kv lkkv;
        CHECK(anjson_obj_iter_next_kv(&lkit, &lkkv) == 1 &&
                  lkkv.key_len == lklen && lkkv.key[0] == 'K' &&
                  lkkv.key[lklen - 1] == 'K',
              "long key iteration");
        anjson_free(lkd);
        free(lj);
        free(lk);

        /* fast-parser small ASCII doc */
        const char *fj = "{\"a\":\"x\\ny\",\"b\":[\"z\",1],\"c\":{\"d\":true}}";
        int64_t fd = anjson_parse((const uint8_t *)fj, strlen(fj), NULL);
        anjson_val fr = anjson_doc_root(fd);
        sp = anjson_str_data(anjson_obj_get(fr, "a"), &sn);
        CHECK(sp != NULL && sn == 3 && memcmp(sp, "x\ny", 3) == 0,
              "fast parser escaped string");
        CHECK(anjson_val_type(anjson_ptr_get(fd, (const uint8_t *)"/c/d", 4)) ==
                  ANJSON_TYPE_BOOL,
              "fast parser ptr");
        anjson_free(fd);

        /* values that were materialized/iterated/pointed are released cleanly */
        anjson_obj_iter gcit;
        CHECK(anjson_obj_iter_init(dr, &gcit) == true, "gc iter init");
        anjson_obj_iter_next_kv(&gcit, &one);
        anjson_free(dd);
        /* server/inline value-handle mixing and decoded-key iteration */
        const char *mx =
            "{\"a\":\"hello\",\"n\":12,\"obj\":{\"k\":1},"
            "\"arr\":[7,8],\"z\":\"\\u4e2d\" ,"
            "\"a\\nb\":1,\"\\u4e2d\":2,\"quote\\\"k\":3,"
            "\"back\\\\k\":4,\"pair\":5,\"pair\":6}";
        int64_t md = anjson_parse((const uint8_t *)mx, strlen(mx), NULL);
        CHECK(md > 0, "mix parse");
        anjson_val mr = anjson_doc_root(md);
        anjson_obj_iter mit;
        CHECK(anjson_obj_iter_init(mr, &mit) == true, "mix iter init");
        anjson_kv mkv;
        anjson_val m_ival = NULL, m_iobj = NULL, m_iarr = NULL;
        while (anjson_obj_iter_next_kv(&mit, &mkv) == 1) {
            if (mkv.key_len == 1 && mkv.key[0] == 'a') m_ival = mkv.val;
            if (mkv.key_len == 3 && memcmp(mkv.key, "obj", 3) == 0)
                m_iobj = mkv.val;
            if (mkv.key_len == 3 && memcmp(mkv.key, "arr", 3) == 0)
                m_iarr = mkv.val;
        }
        CHECK(m_ival != NULL && m_iobj != NULL && m_iarr != NULL,
              "mix inline values found");
        /* pass inline-produced (tagged) values to the exported symbols */
        CHECK((anjson_val_type)(m_ival) == ANJSON_TYPE_STRING,
              "mix server val_type");
        memset(sbuf, 0, sizeof(sbuf));
        on = 0;
        CHECK((anjson_str_copy)(m_ival, sbuf, sizeof(sbuf), &on) == ANJSON_OK &&
                  on == 5 && memcmp(sbuf, "hello", 5) == 0,
              "mix server str_copy tagged value");
        CHECK((anjson_obj_len)(m_iobj) == 1 &&
                  anjson_val_u64((anjson_obj_getn)(m_iobj,
                                                   (const uint8_t *)"k", 1),
                                 0) == 1,
              "mix server obj_getn tagged object");
        CHECK((anjson_arr_len)(m_iarr) == 2 &&
                  anjson_val_u64((anjson_arr_get)(m_iarr, 1), 0) == 8,
              "mix server arr_get tagged array");
        sp = (const uint8_t *)(anjson_str_data)(anjson_obj_get(mr, "z"), &sn);
        CHECK(sp != NULL && sn == 3 && memcmp(sp, "\xE4\xB8\xAD", 3) == 0,
              "mix server str_data tagged unicode");
        /* decoded multi-escape object keys, order and duplicates */
        anjson_obj_iter kit;
        CHECK(anjson_obj_iter_init(mr, &kit) == true, "key iter init");
        const char *dk[11];
        size_t dl[11];
        int kn = 0;
        while (anjson_obj_iter_next_kv(&kit, &mkv) == 1 && kn < 11) {
            dk[kn] = (const char *)mkv.key;
            dl[kn] = mkv.key_len;
            kn++;
        }
        CHECK(kn == 11 && dl[5] == 3 && memcmp(dk[5], "a\nb", 3) == 0 &&
                  dl[6] == 3 && memcmp(dk[6], "\xE4\xB8\xAD", 3) == 0 &&
                  dl[7] == 7 && memcmp(dk[7], "quote\"k", 7) == 0 &&
                  dl[8] == 6 && memcmp(dk[8], "back\\k", 6) == 0 &&
                  dl[9] == 4 && memcmp(dk[9], "pair", 4) == 0 &&
                  dl[10] == 4 && memcmp(dk[10], "pair", 4) == 0,
              "decoded escaped/unicode keys/order");
        CHECK(anjson_val_u64(anjson_obj_getn(mr, (const uint8_t *)"a\nb", 3),
                             0) == 1 &&
                  anjson_val_u64(
                      anjson_obj_getn(mr, (const uint8_t *)"\xE4\xB8\xAD", 3),
                      0) == 2,
              "obj_getn decoded escaped keys");
        anjson_val mturn = anjson_obj_get(mr, "n");
        CHECK((anjson_val_i64)(mturn, 9) == 12 &&
                  (anjson_val_u64)(mturn, 9) == 12 &&
                  (anjson_val_bool)(mturn, true) == true,
              "mix server typed getters on tagged value");
        anjson_free(md);
        /* server-side lookup then inline lookup must not alias all-zero keys */
        const char *zk = "{\"abc\":1,\"\\u0000\\u0000\\u0000\":2}";
        int64_t zd = anjson_parse((const uint8_t *)zk, strlen(zk), NULL);
        anjson_val zr = anjson_doc_root(zd);
        anjson_val zs = (anjson_obj_getn)(zr, (const uint8_t *)"abc", 3);
        anjson_val zv = anjson_obj_getn(zr, (const uint8_t *)"\0\0\0", 3);
        CHECK(zs != NULL && zv != NULL && anjson_val_u64(zv, 99) == 2,
              "server/inline all-zero key cache");
        anjson_free(zd);
        /* negative zero typed getters match yyjson predicates */
        const char *nj = "{\"nz\":-0,\"big\":18446744073709551615}";
        int64_t nd = anjson_parse((const uint8_t *)nj, strlen(nj), NULL);
        anjson_val nr = anjson_doc_root(nd);
        anjson_val nz = anjson_obj_get(nr, "nz");
        CHECK(anjson_val_type(nz) == ANJSON_TYPE_INT &&
                  anjson_val_i64(nz, 5) == 0 &&
                  anjson_val_u64(nz, 77) == 77 &&
                  anjson_val_f64(nz, -1.0) == 0.0,
              "negative zero getters");
        double bigd = anjson_val_f64(anjson_obj_get(nr, "big"), -1.0);
        CHECK(bigd > 1.84467440737095e19 && bigd < 1.84467440737096e19,
              "u64max f64 conversion");
        anjson_free(nd);
        /* long escaped value string (materialized cell copy) */
        char *escj = (char *)malloc(4100);
        CHECK(escj != NULL, "esc alloc");
        if (escj) {
            char *q = escj;
            memcpy(q, "{\"s\":\"", 6); q += 6;
            for (int i = 0; i < 1000; i++) { *q++ = '\\'; *q++ = 'n'; }
            memcpy(q, "\"}", 2); q += 2; *q = 0;
            int64_t esd = anjson_parse((const uint8_t *)escj, (size_t)(q - escj),
                                       NULL);
            anjson_val esv = anjson_obj_get(anjson_doc_root(esd), "s");
            sp = anjson_str_data(esv, &sn);
            int okesc = sp != NULL && sn == 1000;
            for (size_t i = 0; okesc && i < 1000; i++)
                if (sp[i] != '\n') okesc = 0;
            CHECK(okesc && anjson_str_len(esv) == 1000,
                  "long escaped string decode");
            anjson_free(esd);
            free(escj);
        }
        /* arr_iter_next_info type output reset and unchecked init */
        const char *aj2 = "{\"a\":1,\"e\":[],\"o\":{}}";
        int64_t ad2 = anjson_parse((const uint8_t *)aj2, strlen(aj2), NULL);
        anjson_val ar2 = anjson_doc_root(ad2);
        anjson_val ae = anjson_obj_get(ar2, "e");
        anjson_arr_iter aei;
        CHECK(anjson_arr_iter_init_unchecked(ae, &aei) == true &&
                  anjson_arr_iter_has_next(&aei) == false,
              "unchecked empty arr init");
        anjson_val ao = anjson_obj_get(ar2, "o");
        anjson_obj_iter aoi;
        CHECK(anjson_obj_iter_init_unchecked(ao, &aoi) == true &&
                  anjson_obj_iter_has_next(&aoi) == false,
              "unchecked empty obj init");
        uint32_t outt = 0xBEEF;
        CHECK(anjson_arr_iter_next_info(&aei, &outt) == NULL && outt == 0,
              "arr_iter_next_info end zero type");
        anjson_val aa = anjson_obj_get(ar2, "a");
        (void)aa;
        const char *aj3 = "[1,true]";
        int64_t ad3 = anjson_parse((const uint8_t *)aj3, strlen(aj3), NULL);
        anjson_arr_iter a3i;
        CHECK(anjson_arr_iter_init(anjson_doc_root(ad3), &a3i) == true,
              "arr info init");
        outt = 0xDEAD;
        anjson_val a3v = anjson_arr_iter_next_info(&a3i, &outt);
        CHECK(a3v != NULL && outt == ANJSON_TYPE_INT &&
                  anjson_val_type(a3v) == ANJSON_TYPE_INT,
              "arr info first");
        outt = 0xDEAD;
        a3v = anjson_arr_iter_next_info(&a3i, &outt);
        CHECK(a3v != NULL && outt == ANJSON_TYPE_BOOL &&
                  anjson_val_type(a3v) == ANJSON_TYPE_BOOL,
              "arr info second");
        outt = 0xDEAD;
        CHECK(anjson_arr_iter_next_info(&a3i, &outt) == NULL && outt == 0,
              "arr info exhausted");
        anjson_free(ad2);
        anjson_free(ad3);
        /* 70000-element array exercises counts beyond the 65535 tag range */
        {
            size_t cap = 70000 * 7 + 16;
            char *lj = (char *)malloc(cap);
            CHECK(lj != NULL, "large arr alloc");
            if (lj) {
                char *q = lj;
                *q++ = '[';
                for (int i = 0; i < 70000; i++) {
                    if (i) *q++ = ',';
                    q += sprintf(q, "%d", i);
                }
                *q++ = ']';
                int64_t lg = anjson_parse((const uint8_t *)lj, (size_t)(q - lj),
                                          NULL);
                anjson_val lgr = anjson_doc_root(lg);
                anjson_arr_iter lgi;
                CHECK(anjson_arr_len(lgr) == 70000 &&
                          anjson_val_u64(anjson_arr_get(lgr, 69999), 0) == 69999 &&
                          anjson_val_u64(anjson_arr_get_last(lgr), 0) == 69999 &&
                          anjson_arr_iter_init(lgr, &lgi) == true,
                      "large array len/get");
                int cnt = 0;
                while (anjson_arr_iter_next(&lgi) != NULL) cnt++;
                CHECK(cnt == 70000, "large array iter count");
                free(lj);
                anjson_free(lg);
            }
        }
        /* arr_get index boundaries with container children (indices 0..3) */
        {
            const char *aj4 = "[[1],[1,2],[1,2,3],[1,2,3,4],[9],10]";
            int64_t ad4 = anjson_parse((const uint8_t *)aj4, strlen(aj4), NULL);
            anjson_val ar4 = anjson_doc_root(ad4);
            CHECK(anjson_arr_len(ar4) == 6, "nested arr len");
            anjson_val e1 = anjson_arr_get(ar4, 1);
            CHECK(e1 != NULL && anjson_arr_len(e1) == 2 &&
                      anjson_val_u64(anjson_arr_get(e1, 1), 0) == 2,
                  "arr_get idx1 nested");
            anjson_val e2 = anjson_arr_get(ar4, 2);
            CHECK(e2 != NULL && anjson_arr_get_last(e2) != NULL &&
                      anjson_val_u64(anjson_arr_get_last(e2), 0) == 3,
                  "arr_get idx2 nested");
            anjson_val e3 = anjson_arr_get(ar4, 3);
            CHECK(e3 != NULL && anjson_val_u64(anjson_arr_get(e3, 3), 0) == 4,
                  "arr_get idx3 nested");
            CHECK(anjson_arr_get(ar4, 4) != NULL &&
                      anjson_arr_get(ar4, 6) == NULL &&
                      anjson_arr_get(ar4, (size_t)-1) == NULL,
                  "arr_get bounds");
            anjson_val e0 = anjson_arr_get(ar4, 0);
            CHECK(e0 != NULL && anjson_arr_len(e0) == 1 &&
                      anjson_val_u64(anjson_arr_get_first(e0), 0) == 1,
                  "arr_get idx0 nested");
            anjson_free(ad4);
        }
        /* key length fingerprints (1..65), long-key collisions, duplicates,
           mutable key buffers and decode-once cache fallback */
        {
            size_t jcap = 200000;
            char *kj = (char *)malloc(jcap);
            uint8_t *valbuf = (uint8_t *)malloc(jcap);
            CHECK(kj != NULL && valbuf != NULL, "key test alloc");
            if (kj && valbuf) {
                char *q = kj;
                *q++ = '{';
                int nk = 0;
                static const size_t lens[] = {1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17, 32, 33, 64, 65};
                for (size_t li = 0; li < sizeof(lens) / sizeof(lens[0]); li++) {
                    size_t L = lens[li];
                    if (nk++) *q++ = ',';
                    *q++ = '"';
                    for (size_t j = 0; j < L; j++) *q++ = (char)('a' + (j % 26));
                    *q++ = '"';
                    q += sprintf(q, ":%zu", L);
                }
                /* two long keys sharing first 8 and last 8 bytes */
                const char *la = "prefix__AAAA__middle__BBBB__suffix__11111111";
                const char *lb = "prefix__AAAA__other___BBBB__suffix__11111111";
                *q++ = ','; *q++ = '"';
                size_t lalen = strlen(la);
                memcpy(q, la, lalen); q += lalen;
                q += sprintf(q, "\":101");
                *q++ = ','; *q++ = '"';
                size_t lblen = strlen(lb);
                memcpy(q, lb, lblen); q += lblen;
                q += sprintf(q, "\":102");
                *q++ = ','; q += sprintf(q, "\"dup\":201,\"dup\":202");
                *q++ = ','; *q++ = '"';
                q += sprintf(q, "mnop\":301,\"mnoq\":302");
                *q++ = ','; *q++ = '"';
                q += sprintf(q, "a\\u0000b\":401,\"a\\u0000c\":402");
                *q++ = '}';
                int64_t kd = anjson_parse((const uint8_t *)kj, (size_t)(q - kj), NULL);
                anjson_val kr = anjson_doc_root(kd);
                CHECK(kd > 0 && kr != NULL, "key parity parse");
                for (size_t li = 0; li < sizeof(lens) / sizeof(lens[0]); li++) {
                    size_t L = lens[li];
                    for (size_t j = 0; j < L; j++) valbuf[j] = (uint8_t)('a' + (j % 26));
                    anjson_val kv = anjson_obj_getn(kr, valbuf, L);
                    CHECK(kv != NULL && anjson_val_u64(kv, 0) == L,
                          "key length fingerprint lookup");
                }
                /* fresh buffer copy of a long key hits the fallback path safely */
                memcpy(valbuf, la, lalen);
                anjson_val lv = anjson_obj_getn(kr, valbuf, lalen);
                CHECK(lv != NULL && anjson_val_u64(lv, 0) == 101,
                      "long key cache hit");
                memcpy(valbuf, lb, lblen);
                lv = anjson_obj_getn(kr, valbuf, lblen);
                CHECK(lv != NULL && anjson_val_u64(lv, 0) == 102,
                      "long key collision rejected");
                CHECK(anjson_val_u64(anjson_obj_get(kr, "dup"), 0) == 201,
                      "duplicate key first wins");
                uint8_t mb[5] = {'m', 'n', 'o', 'p', 0};
                CHECK(anjson_val_u64(anjson_obj_getn(kr, mb, 4), 0) == 301,
                      "mutable key buffer mnop");
                mb[3] = 'q';
                CHECK(anjson_val_u64(anjson_obj_getn(kr, mb, 4), 0) == 302,
                      "mutable key buffer mnoq");
                mb[0] = 'z';
                CHECK(anjson_obj_getn(kr, mb, 4) == NULL,
                      "mutable key buffer miss");
                static const uint8_t nulb[3] = {'a', 0, 'b'};
                static const uint8_t nulc[3] = {'a', 0, 'c'};
                CHECK(anjson_val_u64(anjson_obj_getn(kr, nulb, 3), 0) == 401 &&
                          anjson_val_u64(anjson_obj_getn(kr, nulc, 3), 0) == 402,
                      "embedded NUL key lookup");
                /* long key above the cache limit (65534) uses fallback scan */
                size_t biglen = 70000;
                char *bj = (char *)malloc(biglen + 32);
                CHECK(bj != NULL, "big key alloc");
                if (bj) {
                    char *bq = bj;
                    *bq++ = '{'; *bq++ = '"';
                    memset(bq, 'q', biglen); bq += biglen;
                    *bq++ = '"'; bq += sprintf(bq, ":77}");
                    int64_t bd = anjson_parse((const uint8_t *)bj, (size_t)(bq - bj),
                                              NULL);
                    anjson_val br = anjson_doc_root(bd);
                    memset(valbuf, 'q', biglen);
                    CHECK(bd > 0 && br != NULL &&
                              anjson_val_u64(anjson_obj_getn(br, valbuf, biglen), 0) == 77,
                          "huge key fallback lookup");
                    anjson_free(bd);
                    free(bj);
                }
                anjson_free(kd);
            }
            free(kj);
            free(valbuf);
        }
        printf("dom/iter/pointer: access/identifiers/iterators/RFC6901 ok\n");
    }

    printf("capi_c_smoke ok (%d checks)\n", checks);
    return 0;
}
