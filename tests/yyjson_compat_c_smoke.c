/* C11 smoke test for the yyjson-compatible read/query subset. */
#include "yyjson.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0;

#define CHECK(cond, what)                                                    \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            fprintf(stderr, "yyjson_compat_c_smoke FAIL: %s (line %d)\n",    \
                    (what), __LINE__);                                       \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static yyjson_doc *read_text(const char *s) {
    return yyjson_read(s, strlen(s), YYJSON_READ_NOFLAG);
}

int main(void) {
    /* Constants follow yyjson 0.13.0. */
    CHECK(YYJSON_TYPE_NONE == 0 && YYJSON_TYPE_RAW == 1 &&
              YYJSON_TYPE_NULL == 2 && YYJSON_TYPE_BOOL == 3 &&
              YYJSON_TYPE_NUM == 4 && YYJSON_TYPE_STR == 5 &&
              YYJSON_TYPE_ARR == 6 && YYJSON_TYPE_OBJ == 7,
          "type constants");
    CHECK(YYJSON_SUBTYPE_NONE == 0 && YYJSON_SUBTYPE_FALSE == 0 &&
              YYJSON_SUBTYPE_TRUE == 8 && YYJSON_SUBTYPE_UINT == 0 &&
              YYJSON_SUBTYPE_SINT == 8 && YYJSON_SUBTYPE_REAL == 16 &&
              YYJSON_SUBTYPE_NOESC == 8,
          "subtype constants");
    CHECK(YYJSON_READ_NOFLAG == 0, "noflag");

    /* NULL / invalid argument behavior. */
    yyjson_doc_free(NULL);
    const char *tiny = "1";
    CHECK(yyjson_read(NULL, 0, 0) == NULL, "read NULL len 0");
    CHECK(yyjson_read(NULL, 1, 0) == NULL, "read NULL len 1");
    CHECK(yyjson_read(tiny, 0, 0) == NULL, "read len 0");
    CHECK(yyjson_read(tiny, 1, 1) == NULL, "read nonzero flag");
    CHECK(yyjson_read(tiny, 1, YYJSON_READ_NOFLAG) != NULL, "read 1");
    CHECK(read_text("") == NULL, "read empty");
    CHECK(read_text(" ") == NULL, "read whitespace");
    CHECK(read_text("[1,]") == NULL, "read trailing comma");
    CHECK(read_text("{\"a\":1} x") == NULL, "read trailing content");
    CHECK(read_text("01") == NULL, "read leading zero");
    CHECK(read_text("NaN") == NULL, "read NaN");
    CHECK(read_text("\"\\ud800\"") == NULL, "read lone surrogate");

    CHECK(yyjson_doc_get_root(NULL) == NULL, "root NULL doc");
    CHECK(!yyjson_is_null(NULL) && !yyjson_is_true(NULL) &&
              !yyjson_is_false(NULL) && !yyjson_is_bool(NULL) &&
              !yyjson_is_int(NULL) && !yyjson_is_sint(NULL) &&
              !yyjson_is_uint(NULL) && !yyjson_is_real(NULL) &&
              !yyjson_is_str(NULL) && !yyjson_is_arr(NULL) &&
              !yyjson_is_obj(NULL) && !yyjson_is_num(NULL),
          "predicates NULL");
    CHECK(yyjson_get_type(NULL) == YYJSON_TYPE_NONE, "type NULL");
    CHECK(yyjson_get_subtype(NULL) == YYJSON_SUBTYPE_NONE, "subtype NULL");
    CHECK(yyjson_get_len(NULL) == 0, "len NULL");
    CHECK(yyjson_get_int(NULL) == 0 && yyjson_get_sint(NULL) == 0 &&
              yyjson_get_uint(NULL) == 0 && yyjson_get_real(NULL) == 0.0 &&
              !yyjson_get_bool(NULL) && yyjson_get_str(NULL) == NULL,
          "getters NULL");
    CHECK(yyjson_obj_size(NULL) == 0 && yyjson_arr_size(NULL) == 0, "sizes NULL");
    CHECK(yyjson_obj_get(NULL, "x") == NULL, "obj_get NULL obj");
    CHECK(yyjson_obj_getn(NULL, "x", 1) == NULL, "obj_getn NULL obj");
    CHECK(yyjson_arr_get(NULL, 0) == NULL, "arr_get NULL arr");
    CHECK(yyjson_arr_get_first(NULL) == NULL &&
              yyjson_arr_get_last(NULL) == NULL,
          "arr_get first/last NULL");
    CHECK(!yyjson_equals_str(NULL, "x") && !yyjson_equals_strn(NULL, "x", 1),
          "equals NULL val");

    /* Scalar roots, including -0 typing. */
    yyjson_doc *d = read_text("null");
    CHECK(d != NULL, "root null doc");
    yyjson_val *v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_is_null(v) && yyjson_get_type(v) == YYJSON_TYPE_NULL &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_NONE &&
              yyjson_get_len(v) == 0,
          "root null value");
    yyjson_doc_free(d);

    d = read_text("true");
    v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_is_true(v) && yyjson_is_bool(v) &&
              !yyjson_is_false(v) && yyjson_get_type(v) == YYJSON_TYPE_BOOL &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_TRUE &&
              yyjson_get_bool(v),
          "root true");
    yyjson_doc_free(d);

    d = read_text("false");
    v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_is_false(v) && yyjson_is_bool(v) &&
              !yyjson_is_true(v) && yyjson_get_type(v) == YYJSON_TYPE_BOOL &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_FALSE &&
              !yyjson_get_bool(v),
          "root false");
    yyjson_doc_free(d);

    d = read_text("-0");
    v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_get_type(v) == YYJSON_TYPE_NUM &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_SINT &&
              yyjson_is_sint(v) && !yyjson_is_uint(v) && yyjson_is_int(v) &&
              yyjson_get_sint(v) == 0 && yyjson_get_uint(v) == 0 &&
              yyjson_get_int(v) == 0,
          "root -0 is sint zero");
    yyjson_doc_free(d);

    d = read_text("0");
    v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_get_subtype(v) == YYJSON_SUBTYPE_UINT &&
              yyjson_is_uint(v) && !yyjson_is_sint(v),
          "root 0 is uint");
    yyjson_doc_free(d);

    d = read_text("0.0");
    v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_get_subtype(v) == YYJSON_SUBTYPE_REAL &&
              yyjson_is_real(v) && yyjson_get_real(v) == 0.0,
          "root 0.0 is real");
    yyjson_doc_free(d);

    d = read_text("\"abc\"");
    v = yyjson_doc_get_root(d);
    CHECK(v != NULL && yyjson_is_str(v) && yyjson_get_type(v) == YYJSON_TYPE_STR &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_NOESC &&
              yyjson_get_len(v) == 3 && yyjson_get_str(v) != NULL &&
              strcmp(yyjson_get_str(v), "abc") == 0 &&
              yyjson_equals_str(v, "abc") && yyjson_equals_strn(v, "abc", 3) &&
              !yyjson_equals_str(v, "ab") && !yyjson_equals_strn(v, "abc", 2),
          "root string");
    yyjson_doc_free(d);

    /* Main document. */
    static const char DOC[] =
        "{"
        "\"int\":42,"
        "\"neg\":-7,"
        "\"zero\":0,"
        "\"nzero\":-0,"
        "\"big\":18446744073709551615,"
        "\"huge\":18446744073709551616,"
        "\"min\":-9223372036854775808,"
        "\"toobig\":-9223372036854775809,"
        "\"real\":1.5,"
        "\"exp\":1e2,"
        "\"t\":true,"
        "\"f\":false,"
        "\"n\":null,"
        "\"s\":\"hi\","
        "\"esc\":\"a\\nb\\u0041\\ud83d\\ude00\","
        "\"empty\":\"\","
        "\"nulstr\":\"a\\u0000b\","
        "\"arr\":[10,\"x\",false,null,{\"k\":1}],"
        "\"obj\":{\"a\":1},"
        "\"empty_arr\":[],"
        "\"slash/key\":2,"
        "\"123\":3,"
        "\"sp ace\":4,"
        "\"quote\\\"key\":5,"
        "\"uni\\u00e9\":6,"
        "\"line\\nbreak\":9,"
        "\"x\\u0000y\":8,"
        "\"\":7,"
        "\"dup\":1,"
        "\"dup\":2"
        "}";

    /* Read from a heap copy, then poison/free the input to prove the
       document owns its bytes. */
    size_t dlen = sizeof(DOC) - 1;
    char *input = (char *)malloc(dlen);
    CHECK(input != NULL, "malloc input");
    memcpy(input, DOC, dlen);
    d = yyjson_read(input, dlen, 0);
    memset(input, 0x7f, dlen);
    free(input);
    CHECK(d != NULL, "parse main doc");
    yyjson_val *root = yyjson_doc_get_root(d);
    CHECK(root != NULL && yyjson_is_obj(root), "root object");
    CHECK(yyjson_get_type(root) == YYJSON_TYPE_OBJ &&
              yyjson_get_subtype(root) == YYJSON_SUBTYPE_NONE &&
              yyjson_obj_size(root) == 30,
          "root object size/type");

#define GET(key) yyjson_obj_get(root, key)
    CHECK(yyjson_obj_get(root, NULL) == NULL, "obj_get NULL key");

    v = GET("int");
    CHECK(v && yyjson_is_int(v) && yyjson_is_uint(v) && !yyjson_is_sint(v) &&
              yyjson_is_num(v) && yyjson_get_type(v) == YYJSON_TYPE_NUM &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_UINT &&
              yyjson_get_uint(v) == 42 && yyjson_get_sint(v) == 42 &&
              yyjson_get_int(v) == 42 && yyjson_get_real(v) == 0.0 &&
              yyjson_get_bool(v) == false && yyjson_get_str(v) == NULL &&
              yyjson_get_len(v) == 0,
          "int getters");

    v = GET("neg");
    CHECK(v && yyjson_is_sint(v) && !yyjson_is_uint(v) && yyjson_is_int(v) &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_SINT &&
              yyjson_get_sint(v) == -7 && yyjson_get_int(v) == -7 &&
              yyjson_get_uint(v) == (uint64_t)-7 && yyjson_get_real(v) == 0.0,
          "negative int");

    v = GET("zero");
    CHECK(v && yyjson_is_uint(v) && !yyjson_is_sint(v) &&
              yyjson_get_uint(v) == 0,
          "zero");

    v = GET("nzero");
    CHECK(v && yyjson_is_sint(v) && yyjson_get_sint(v) == 0 &&
              yyjson_get_uint(v) == 0,
          "negative zero");

    v = GET("big");
    CHECK(v && yyjson_is_uint(v) && yyjson_get_uint(v) == UINT64_MAX &&
              yyjson_get_sint(v) == -1 && yyjson_get_int(v) == -1,
          "uint64 max");

    v = GET("huge");
    CHECK(v && yyjson_is_real(v) && !yyjson_is_int(v) && yyjson_is_num(v) &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_REAL &&
              yyjson_get_uint(v) == 0 && yyjson_get_sint(v) == 0 &&
              yyjson_get_int(v) == 0 &&
              yyjson_get_real(v) == 18446744073709551616.0,
          "huge integer becomes real");

    v = GET("min");
    CHECK(v && yyjson_is_sint(v) && yyjson_get_sint(v) == INT64_MIN &&
              yyjson_get_uint(v) == 0x8000000000000000ull &&
              yyjson_get_int(v) == 0,
          "int64 min");

    v = GET("toobig");
    CHECK(v && yyjson_is_real(v) &&
              yyjson_get_real(v) == -9223372036854775808.0 &&
              yyjson_get_real(v) < 0.0,
          "too-small integer becomes real");

    v = GET("real");
    CHECK(v && yyjson_is_real(v) && !yyjson_is_int(v) && yyjson_is_num(v) &&
              yyjson_get_real(v) == 1.5 && yyjson_get_int(v) == 0,
          "real");

    v = GET("exp");
    CHECK(v && yyjson_is_real(v) && yyjson_get_real(v) == 100.0, "exp real");

    v = GET("t");
    CHECK(v && yyjson_is_true(v) && yyjson_is_bool(v) && !yyjson_is_false(v) &&
              yyjson_get_bool(v) && yyjson_get_type(v) == YYJSON_TYPE_BOOL &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_TRUE,
          "true");
    v = GET("f");
    CHECK(v && yyjson_is_false(v) && yyjson_is_bool(v) && !yyjson_is_true(v) &&
              !yyjson_get_bool(v) &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_FALSE,
          "false");
    v = GET("n");
    CHECK(v && yyjson_is_null(v) && yyjson_get_type(v) == YYJSON_TYPE_NULL,
          "null");

    v = GET("s");
    CHECK(v && yyjson_is_str(v) && yyjson_get_subtype(v) == YYJSON_SUBTYPE_NOESC &&
              yyjson_get_len(v) == 2 && yyjson_get_str(v) != NULL &&
              strcmp(yyjson_get_str(v), "hi") == 0 &&
              yyjson_equals_str(v, "hi") && yyjson_equals_strn(v, "hi", 2) &&
              !yyjson_equals_str(v, "ho") && !yyjson_equals_strn(v, "h", 1) &&
              !yyjson_equals_str(v, NULL) &&
              !yyjson_equals_strn(v, NULL, 0) && yyjson_get_int(v) == 0,
          "string hi");

    v = GET("esc");
    CHECK(v && yyjson_is_str(v) && yyjson_get_subtype(v) == YYJSON_SUBTYPE_NONE &&
              yyjson_get_len(v) == 8 && yyjson_get_str(v) != NULL &&
              memcmp(yyjson_get_str(v), "a\nbA\xf0\x9f\x98\x80", 8) == 0 &&
              yyjson_get_str(v)[8] == '\0' &&
              yyjson_equals_strn(v, "a\nbA\xf0\x9f\x98\x80", 8),
          "escaped string");

    v = GET("empty");
    CHECK(v && yyjson_is_str(v) && yyjson_get_len(v) == 0 &&
              yyjson_get_str(v) != NULL && yyjson_get_str(v)[0] == '\0' &&
              yyjson_equals_str(v, "") && yyjson_equals_strn(v, "", 0) &&
              !yyjson_equals_strn(v, "", 1),
          "empty string");

    v = GET("nulstr");
    CHECK(v && yyjson_is_str(v) && yyjson_get_len(v) == 3 &&
              yyjson_get_str(v) != NULL && yyjson_get_str(v)[0] == 'a' &&
              yyjson_get_str(v)[1] == '\0' && yyjson_get_str(v)[2] == 'b' &&
              yyjson_get_str(v)[3] == '\0' &&
              yyjson_equals_strn(v, "a\0b", 3) &&
              !yyjson_equals_str(v, "a"),
          "embedded NUL string");
    {
        const char *p1 = yyjson_get_str(v);
        const char *p2 = yyjson_get_str(v);
        CHECK(p1 == p2, "get_str caches pointer");
    }

    /* Object keys with arbitrary bytes. */
    CHECK(GET("slash/key") && yyjson_get_int(GET("slash/key")) == 2,
          "key with slash");
    CHECK(GET("123") && yyjson_get_int(GET("123")) == 3, "numeric key");
    CHECK(GET("sp ace") && yyjson_get_int(GET("sp ace")) == 4, "space key");
    CHECK(GET("quote\"key") && yyjson_get_int(GET("quote\"key")) == 5,
          "escaped quote key");
    CHECK(GET("uni\xc3\xa9") && yyjson_get_int(GET("uni\xc3\xa9")) == 6,
          "unicode escape key");
    CHECK(GET("line\nbreak") && yyjson_get_int(GET("line\nbreak")) == 9,
          "escaped newline key");
    CHECK(GET("") && yyjson_get_int(GET("")) == 7, "empty key");
    CHECK(GET("dup") && yyjson_get_int(GET("dup")) == 1,
          "duplicate key first wins");
    CHECK(GET("missing") == NULL, "missing key");
    {
        static const char nulkey[3] = {'x', '\0', 'y'};
        yyjson_val *nv = yyjson_obj_getn(root, nulkey, 3);
        CHECK(nv && yyjson_get_int(nv) == 8, "key with NUL via getn");
        CHECK(yyjson_obj_getn(root, NULL, 0) == NULL, "getn NULL key");
        CHECK(yyjson_obj_getn(root, "slash/key", 9) ==
                  yyjson_obj_get(root, "slash/key"),
              "getn matches get");
        CHECK(yyjson_obj_getn(root, "slash/key", 5) == NULL,
              "getn respects length");
    }

    v = GET("s");
    CHECK(yyjson_obj_get(v, "x") == NULL, "obj_get on string");
    CHECK(yyjson_obj_size(v) == 0, "obj_size on string");
    v = GET("arr");
    CHECK(v && yyjson_is_arr(v) && yyjson_get_type(v) == YYJSON_TYPE_ARR &&
              yyjson_get_subtype(v) == YYJSON_SUBTYPE_NONE &&
              yyjson_get_len(v) == 5 && yyjson_arr_size(v) == 5,
          "array size/type");
    CHECK(yyjson_arr_get(v, 0) && yyjson_get_int(yyjson_arr_get(v, 0)) == 10,
          "arr_get 0");
    CHECK(yyjson_arr_get(v, 1) && yyjson_equals_str(yyjson_arr_get(v, 1), "x"),
          "arr_get 1");
    CHECK(yyjson_arr_get(v, 2) && yyjson_is_false(yyjson_arr_get(v, 2)),
          "arr_get 2");
    CHECK(yyjson_arr_get(v, 3) && yyjson_is_null(yyjson_arr_get(v, 3)),
          "arr_get 3");
    CHECK(yyjson_arr_get(v, 4) && yyjson_is_obj(yyjson_arr_get(v, 4)) &&
              yyjson_get_int(yyjson_obj_get(yyjson_arr_get(v, 4), "k")) == 1,
          "arr_get 4");
    CHECK(yyjson_arr_get(v, 5) == NULL, "arr_get out of range");
    CHECK(yyjson_arr_get(v, SIZE_MAX) == NULL, "arr_get huge index");
    CHECK(yyjson_arr_get_first(v) == yyjson_arr_get(v, 0), "first");
    CHECK(yyjson_arr_get_last(v) == yyjson_arr_get(v, 4), "last");
    CHECK(yyjson_arr_get(root, 0) == NULL, "arr_get on object");
    CHECK(yyjson_arr_size(GET("obj")) == 0, "arr_size on object");
    CHECK(yyjson_arr_get_first(GET("empty_arr")) == NULL &&
              yyjson_arr_get_last(GET("empty_arr")) == NULL,
          "empty array first/last");

    v = GET("obj");
    CHECK(v && yyjson_is_obj(v) && yyjson_obj_size(v) == 1 &&
              yyjson_get_len(v) == 1 &&
              yyjson_get_int(yyjson_obj_get(v, "a")) == 1,
          "nested object");

    yyjson_doc_free(d);

    /* Repeated parse/free (checks ownership/cleanup paths). */
    for (int i = 0; i < 200; i++) {
        yyjson_doc *rd = read_text("{\"a\":[1,2,{\"b\":\"c\"}]}");
        CHECK(rd != NULL, "repeat parse");
        yyjson_val *r = yyjson_doc_get_root(rd);
        yyjson_val *a = yyjson_obj_get(r, "a");
        yyjson_val *o = yyjson_arr_get(a, 2);
        yyjson_val *b = yyjson_obj_get(o, "b");
        CHECK(b && yyjson_equals_str(b, "c") && yyjson_get_str(b)[1] == '\0',
              "repeat query");
        yyjson_doc_free(rd);
    }

    printf("yyjson_compat_c_smoke: %d checks ok\n", checks);
    return 0;
}
