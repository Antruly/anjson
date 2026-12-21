/* C11 smoke test for the anjson mutable DOM C ABI. */
#include "anjson.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
static int checks = 0;
#define CHECK(c, w) do { checks++; if (!(c)) { fprintf(stderr, "mutable_c_smoke FAIL: %s (line %d)\n", (w), __LINE__); return 1; } } while (0)
int main(void) {
    anjson_mut_doc doc = anjson_mut_new();
    CHECK(doc > 0, "new doc");
    anjson_mut_val root = anjson_mut_new_obj(doc);
    CHECK(root > 0, "new obj");
    CHECK(anjson_mut_set_root(doc, root) == ANJSON_OK, "set root");
    CHECK(anjson_mut_put_i64(doc, root, (const uint8_t *)"a", 1, 42) == ANJSON_OK, "put i64");
    CHECK(anjson_mut_put_string(doc, root, (const uint8_t *)"s", 1,
                                (const uint8_t *)"hi\n", 3) == ANJSON_OK, "put string");
    anjson_mut_val arr = anjson_mut_put_arr(doc, root, (const uint8_t *)"arr", 3);
    CHECK(arr > 0, "put arr");
    CHECK(anjson_mut_arr_add_i64(doc, arr, 1) == ANJSON_OK, "arr add");
    CHECK(anjson_mut_arr_add_string(doc, arr, (const uint8_t *)"x", 1) == ANJSON_OK, "arr str");
    anjson_mut_val obj2 = anjson_mut_put_obj(doc, root, (const uint8_t *)"o", 1);
    CHECK(obj2 > 0, "put obj");
    CHECK(anjson_mut_obj_add_bool(doc, obj2, (const uint8_t *)"b", 1, true) == ANJSON_OK, "add bool");
    CHECK(anjson_mut_obj_add_null(doc, obj2, (const uint8_t *)"n", 1) == ANJSON_OK, "add null");
    CHECK(anjson_mut_obj_add_i64(doc, obj2, (const uint8_t *)"d", 1, 1) == ANJSON_OK, "dup1");
    CHECK(anjson_mut_obj_add_i64(doc, obj2, (const uint8_t *)"d", 1, 2) == ANJSON_OK, "dup2");
    size_t n = 0;
    CHECK(anjson_mut_write(doc, 0, NULL, 0, &n) == ANJSON_ERR_BUFFER_TOO_SMALL && n > 0, "size query");
    uint8_t buf[512];
    CHECK(anjson_mut_write(doc, 0, buf, sizeof(buf), &n) == ANJSON_OK, "write");
    const char *want = "{\"a\":42,\"s\":\"hi\\n\",\"arr\":[1,\"x\"],\"o\":{\"b\":true,\"n\":null,\"d\":1,\"d\":2}}";
    CHECK(n == strlen(want) && memcmp(buf, want, n) == 0 && buf[n] == 0, "bytes");
    CHECK(anjson_mut_get_i64(anjson_mut_obj_get(root, (const uint8_t *)"a", 1), -1) == 42, "get i64");
    CHECK(anjson_mut_get_type(anjson_mut_obj_get_ptr(root, (const uint8_t *)"s", 1)) == ANJSON_TYPE_STRING, "get_ptr type");
    size_t sl = 0;
    uint8_t sbuf[8];
    CHECK(anjson_mut_get_string(anjson_mut_obj_get(root, (const uint8_t *)"s", 1), sbuf, 8, &sl) == ANJSON_OK && sl == 3 && memcmp(sbuf, "hi\n", 3) == 0 && sbuf[3] == 0, "get string");
    anjson_mut_val old = anjson_mut_arr_set(arr, 0, anjson_mut_new_i64(doc, 7));
    CHECK(old > 0 && anjson_mut_get_i64(old, -1) == 1, "arr set old");
    CHECK(anjson_mut_arr_insert(arr, 0, anjson_mut_new_i64(doc, 9)) == ANJSON_OK, "arr insert");
    CHECK(anjson_mut_get_i64(anjson_mut_arr_get(arr, 1), -1) == 7, "arr insert result");
    CHECK(anjson_mut_arr_remove(arr, 0) > 0, "arr remove");
    CHECK(anjson_mut_obj_put(root, (const uint8_t *)"a", 1, 0) == ANJSON_OK, "obj put remove");
    CHECK(anjson_mut_obj_get(root, (const uint8_t *)"a", 1) == 0, "removed");
    CHECK(anjson_mut_put_f64(doc, root, (const uint8_t *)"f", 1, 1.5) == ANJSON_OK, "put f64");
    double dv = 0;
    CHECK(anjson_mut_get_number(anjson_mut_obj_get(root, (const uint8_t *)"f", 1), &dv) == ANJSON_OK && dv == 1.5, "get number");
    CHECK(anjson_mut_write(doc, 1, buf, sizeof(buf), &n) == ANJSON_OK && n > 0 && buf[1] == '\n', "pretty");
    /* deep copy and parsed mutability */
    anjson_mut_doc d2 = anjson_mut_new();
    anjson_mut_val cp = anjson_mut_deep_copy(d2, root);
    CHECK(cp > 0 && anjson_mut_set_root(d2, cp) == ANJSON_OK, "deep copy");
    anjson_mut_doc d3 = anjson_mut_new();
    CHECK(anjson_mut_write(d3, 0, buf, sizeof(buf), &n) == ANJSON_ERR_STATE, "unset root");
    const char *js = "{\"k\":[1,2]}";
    size_t off = 0;
    anjson_mut_doc pd = anjson_mut_parse((const uint8_t *)js, strlen(js), &off);
    CHECK(pd > 0 && off == 0, "parse mut");
    anjson_mut_val pr = anjson_mut_get_root(pd);
    anjson_mut_val pk = anjson_mut_obj_get(pr, (const uint8_t *)"k", 1);
    CHECK(pk > 0 && anjson_mut_arr_add_i64(pd, pk, 3) == ANJSON_OK, "modify parsed");
    CHECK(anjson_mut_write(pd, 0, buf, sizeof(buf), &n) == ANJSON_OK && n == 13 && memcmp(buf, "{\"k\":[1,2,3]}", 13) == 0, "parsed write");
    const uint8_t *bad = (const uint8_t *)"[1,]";
    off = 0xDEAD;
    CHECK(anjson_mut_parse(bad, 4, &off) == 0 && off == 4, "parse error offset");
    CHECK(anjson_mut_obj_get(root, (const uint8_t *)"missing", 7) == 0, "missing");
    CHECK(anjson_mut_put_i64(doc, root, (const uint8_t *)"x", 1, 3) == ANJSON_OK, "after errors");
    anjson_mut_free(doc);
    anjson_mut_free(d2);
    anjson_mut_free(d3);
    anjson_mut_free(pd);
    printf("mutable_c_smoke: %d checks ok\n", checks);
    return 0;
}
