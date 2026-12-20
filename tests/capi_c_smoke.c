/* C11 smoke test for the anjson C ABI shared library. */
#include "anjson.h"

#include <math.h>
#include <stdio.h>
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

    printf("capi_c_smoke ok (%d checks)\n", checks);
    return 0;
}
