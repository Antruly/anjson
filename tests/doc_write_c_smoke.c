#include "anjson.h"
#include <stdio.h>
#include <string.h>
static int checks = 0;
#define CHECK(c, w) do { checks++; if (!(c)) { fprintf(stderr, "doc_write_c_smoke FAIL: %s (line %d)\n", (w), __LINE__); return 1; } } while (0)
int main(void) {
    const char *json = "{\"a\":42,\"b\":\"hi\\n\",\"c\":[1e3,-0.0,true]}";
    size_t err = 0;
    int64_t doc = anjson_parse((const uint8_t *)json, strlen(json), &err);
    CHECK(doc > 0 && err == 0, "parse");
    size_t n = 0;
    CHECK(anjson_doc_write(doc, 0, NULL, 0, &n) == ANJSON_ERR_BUFFER_TOO_SMALL && n > 0, "size query");
    uint8_t buf[256];
    CHECK(anjson_doc_write(doc, 0, buf, sizeof(buf), &n) == ANJSON_OK, "write compact");
    const char *want = "{\"a\":42,\"b\":\"hi\\n\",\"c\":[1000.0,-0.0,true]}";
    CHECK(n == strlen(want) && memcmp(buf, want, n) == 0 && buf[n] == 0, "compact bytes");
    CHECK(anjson_doc_write(doc, ANJSON_WRITE_PRETTY, buf, sizeof(buf), &n) == ANJSON_OK, "write pretty");
    CHECK(n > 0 && buf[1] == '\n' && buf[2] == ' ', "pretty newline/indent");
    CHECK(anjson_doc_write(doc, ANJSON_WRITE_ESCAPE_UNICODE, NULL, 0, &n) == ANJSON_ERR_BUFFER_TOO_SMALL, "escape size");
    CHECK(anjson_doc_write(doc, 0, buf, 3, &n) == ANJSON_ERR_BUFFER_TOO_SMALL && n == strlen(want), "small cap");
    CHECK(anjson_doc_write(doc, 0, NULL, 8, &n) == ANJSON_ERR_INVALID_ARGUMENT, "null out cap>0");
    CHECK(anjson_doc_write(doc, 0, buf, sizeof(buf), NULL) == ANJSON_ERR_INVALID_ARGUMENT, "null out_len");
    CHECK(anjson_doc_write(doc, 1u << 20, buf, sizeof(buf), &n) == ANJSON_ERR_INVALID_ARGUMENT, "bad flags");
    CHECK(anjson_doc_write(0, 0, buf, sizeof(buf), &n) == ANJSON_ERR_INVALID_ARGUMENT, "bad doc");
    anjson_free(doc);
    printf("doc_write_c_smoke: %d checks ok\n", checks);
    return 0;
}
