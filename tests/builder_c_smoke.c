/* C11 smoke test for the native anjson JSON builder/writer C ABI. */
#include "anjson.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks = 0;

#define CHECK(cond, what)                                                    \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            fprintf(stderr, "builder_c_smoke FAIL: %s (line %d)\n", (what),  \
                    __LINE__);                                               \
            return 1;                                                        \
        }                                                                    \
    } while (0)

int main(void) {
    anjson_builder b = anjson_builder_new();
    CHECK(b > 0, "builder_new");
    CHECK(anjson_builder_reserve(b, 1u << 16) == ANJSON_OK, "reserve");

    CHECK(anjson_builder_begin_object(b) == ANJSON_OK, "begin object");
    CHECK(anjson_builder_key(b, (const uint8_t *)"i64min", 6) == ANJSON_OK,
          "key i64min");
    CHECK(anjson_builder_add_i64(b, INT64_MIN) == ANJSON_OK, "add i64min");
    CHECK(anjson_builder_key(b, (const uint8_t *)"u64max", 6) == ANJSON_OK,
          "key u64max");
    CHECK(anjson_builder_add_u64(b, UINT64_MAX) == ANJSON_OK, "add u64max");
    CHECK(anjson_builder_key(b, (const uint8_t *)"s", 1) == ANJSON_OK,
          "key s");
    static const uint8_t sval[] = "\"\\/\b\f\n\r\t\x01\x1f";
    CHECK(anjson_builder_add_string(b, sval, sizeof(sval) - 1) == ANJSON_OK,
          "add string escaped");
    CHECK(anjson_builder_key(b, (const uint8_t *)"a", 1) == ANJSON_OK,
          "key a");
    CHECK(anjson_builder_begin_array(b) == ANJSON_OK, "begin nested array");
    CHECK(anjson_builder_add_bool(b, true) == ANJSON_OK, "add true");
    CHECK(anjson_builder_add_null(b) == ANJSON_OK, "add null");
    CHECK(anjson_builder_add_f64(b, 1.5) == ANJSON_OK, "add f64 1.5");
    CHECK(anjson_builder_add_f64(b, 1e21) == ANJSON_OK, "add f64 1e21");
    CHECK(anjson_builder_end_array(b) == ANJSON_OK, "end nested array");
    CHECK(anjson_builder_end_object(b) == ANJSON_OK, "end object");

    const char *want =
        "{\"i64min\":-9223372036854775808,"
        "\"u64max\":18446744073709551615,"
        "\"s\":\"\\\"\\\\/\\b\\f\\n\\r\\t\\u0001\\u001F\","
        "\"a\":[true,null,1.5,1e21]}";
    CHECK(anjson_builder_complete(b), "complete");
    CHECK(anjson_builder_error(b) == ANJSON_OK, "no error");
    size_t n = anjson_builder_len(b);
    CHECK(n == strlen(want), "length matches");
    const uint8_t *data = anjson_builder_data(b);
    CHECK(data != NULL, "data non-NULL");
    CHECK(memcmp(data, want, n) == 0, "data bytes match");

    size_t qlen = 0;
    CHECK(anjson_builder_write_into(b, NULL, 0, &qlen) ==
              ANJSON_ERR_BUFFER_TOO_SMALL &&
              qlen == n,
          "write_into size query");
    uint8_t buf[256];
    memset(buf, 0xAA, sizeof(buf));
    CHECK(anjson_builder_write_into(b, buf, n, &qlen) == ANJSON_OK, "exact");
    CHECK(qlen == n && memcmp(buf, want, n) == 0, "exact bytes");
    CHECK(buf[n] == 0xAA, "cap==len does not write NUL");
    memset(buf, 0, sizeof(buf));
    CHECK(anjson_builder_write_into(b, buf, n + 1, &qlen) == ANJSON_OK,
          "with NUL");
    CHECK(qlen == n && memcmp(buf, want, n) == 0 && buf[n] == 0,
          "NUL terminated");
    CHECK(anjson_builder_write_into(b, buf, 8, &qlen) ==
              ANJSON_ERR_BUFFER_TOO_SMALL &&
              qlen == n,
          "small buffer");
    CHECK(anjson_builder_write_into(b, NULL, 0, NULL) ==
              ANJSON_ERR_INVALID_ARGUMENT,
          "NULL out_len");

    /* combined key/value convenience calls */
    CHECK(anjson_builder_reset(b) == ANJSON_OK, "reset before combined");
    CHECK(anjson_builder_begin_object(b) == ANJSON_OK, "combined begin");
    CHECK(anjson_builder_key_null(b, (const uint8_t *)"n", 1) == ANJSON_OK,
          "key_null");
    CHECK(anjson_builder_key_bool(b, (const uint8_t *)"b", 1, true) == ANJSON_OK,
          "key_bool");
    CHECK(anjson_builder_key_i64(b, (const uint8_t *)"i", 1, -5) == ANJSON_OK,
          "key_i64");
    CHECK(anjson_builder_key_u64(b, (const uint8_t *)"u", 1, UINT64_MAX) ==
              ANJSON_OK, "key_u64");
    CHECK(anjson_builder_key_f64(b, (const uint8_t *)"f", 1, 1.5) == ANJSON_OK,
          "key_f64");
    CHECK(anjson_builder_key_string(b, (const uint8_t *)"s", 1,
                                    (const uint8_t *)"x\ny", 3) == ANJSON_OK,
          "key_string");
    CHECK(anjson_builder_key_begin_object(b, (const uint8_t *)"o", 1) ==
              ANJSON_OK, "key_begin_object");
    CHECK(anjson_builder_end_object(b) == ANJSON_OK, "end combined object value");
    CHECK(anjson_builder_key_begin_array(b, (const uint8_t *)"a", 1) ==
              ANJSON_OK, "key_begin_array");
    CHECK(anjson_builder_end_array(b) == ANJSON_OK, "end combined array");
    CHECK(anjson_builder_end_object(b) == ANJSON_OK, "end combined root");
    static const char *want_combined =
        "{\"n\":null,\"b\":true,\"i\":-5,\"u\":18446744073709551615,"
        "\"f\":1.5,\"s\":\"x\\ny\",\"o\":{},\"a\":[]}";
    n = anjson_builder_len(b);
    CHECK(n == strlen(want_combined) &&
              memcmp(anjson_builder_data(b), want_combined, n) == 0,
          "combined output bytes");

    /* reset reuse */
    CHECK(anjson_builder_reset(b) == ANJSON_OK, "reset");
    CHECK(anjson_builder_error(b) == ANJSON_OK, "reset error");
    CHECK(anjson_builder_begin_array(b) == ANJSON_OK, "reset begin array");
    CHECK(anjson_builder_add_f64(b, NAN) == ANJSON_ERR_NONFINITE,
          "reject NaN");
    CHECK(anjson_builder_error(b) == ANJSON_ERR_NONFINITE, "sticky NaN");
    CHECK(anjson_builder_data(b) == NULL && anjson_builder_len(b) == 0,
          "error state not readable");
    CHECK(anjson_builder_reset(b) == ANJSON_OK, "reset after NaN");
    CHECK(anjson_builder_begin_array(b) == ANJSON_OK, "begin after reset");
    CHECK(anjson_builder_add_f64(b, -0.0) == ANJSON_OK, "add -0.0");
    CHECK(anjson_builder_add_f64(b, 0.1) == ANJSON_OK, "add 0.1");
    CHECK(anjson_builder_add_f64(b, 5e-324) == ANJSON_OK, "add min subnormal");
    CHECK(anjson_builder_end_array(b) == ANJSON_OK, "end array");
    n = anjson_builder_len(b);
    CHECK(n == strlen("[-0.0,0.1,5e-324]") &&
              memcmp(anjson_builder_data(b), "[-0.0,0.1,5e-324]", n) == 0,
          "reset floats output");

    /* structural error recovery */
    CHECK(anjson_builder_reset(b) == ANJSON_OK, "reset state");
    CHECK(anjson_builder_begin_object(b) == ANJSON_OK, "begin state obj");
    CHECK(anjson_builder_end_array(b) == ANJSON_ERR_STATE, "mismatch state");
    CHECK(anjson_builder_error(b) == ANJSON_ERR_STATE, "sticky state");
    CHECK(anjson_builder_reset(b) == ANJSON_OK, "reset state recovery");
    CHECK(anjson_builder_add_null(b) == ANJSON_OK, "null after recovery");
    n = anjson_builder_len(b);
    CHECK(n == 4 && memcmp(anjson_builder_data(b), "null", 4) == 0,
          "null output");

    anjson_builder_free(b);
    anjson_builder_free(0);
    anjson_builder_free(-1);
    printf("builder_c_smoke: %d checks ok\n", checks);
    return 0;
}
