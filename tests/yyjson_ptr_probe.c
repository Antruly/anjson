/* Evaluation helper for JSON Pointer parity tests.
 * Usage: yyjson_ptr_probe <json-file> <paths-hex-file>
 * Prints one line per path: found type len digest (all decimal).
 */
#include "yyjson.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t mix64(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
    return h;
}

static uint64_t fnv_sample(const char *p, size_t n) {
    uint64_t h = 14695981039346656037ull;
    h = mix64(h, (uint64_t)n);
    if (n <= 48) {
        for (size_t i = 0; i < n; i++) h = mix64(h, (unsigned char)p[i]);
    } else {
        for (size_t i = 0; i < 16; i++) h = mix64(h, (unsigned char)p[i]);
        for (size_t i = n / 2 - 8; i < n / 2 + 8; i++)
            h = mix64(h, (unsigned char)p[i]);
        for (size_t i = n - 16; i < n; i++) h = mix64(h, (unsigned char)p[i]);
    }
    return h;
}

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return 2; }
    char *buf = (char *)malloc((size_t)sz + 8);
    if (!buf) { fclose(f); return 2; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    yyjson_doc *doc = yyjson_read(buf, got, 0);
    free(buf);
    if (!doc) { printf("PARSE_FAIL\n"); return 1; }
    yyjson_val *root = yyjson_doc_get_root(doc);

    FILE *pf = fopen(argv[2], "rb");
    if (!pf) { yyjson_doc_free(doc); return 2; }
    char line[4096];
    while (fgets(line, sizeof(line), pf)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) l--;
        uint8_t *path = (uint8_t *)malloc(l / 2 + 1);
        size_t plen = 0;
        for (size_t i = 0; i + 1 < l; i += 2) {
            int a = hexval((unsigned char)line[i]);
            int b = hexval((unsigned char)line[i + 1]);
            if (a < 0 || b < 0) { free(path); path = NULL; break; }
            path[plen++] = (uint8_t)((a << 4) | b);
        }
        if (!path) { printf("BAD_HEX\n"); continue; }
        yyjson_ptr_err err;
        yyjson_val *v = yyjson_ptr_getx(root, (const char *)path, plen, &err);
        free(path);
        if (!v) {
            printf("0 0 0 0\n");
            continue;
        }
        int type = 0;
        uint64_t len = 0, dig = 0;
        if (yyjson_is_null(v)) {
            type = 1;
        } else if (yyjson_is_bool(v)) {
            type = 2;
            dig = yyjson_get_bool(v) ? 1 : 0;
        } else if (yyjson_is_uint(v)) {
            type = 3;
            dig = yyjson_get_uint(v);
        } else if (yyjson_is_sint(v)) {
            type = 3;
            dig = (uint64_t)yyjson_get_sint(v);
        } else if (yyjson_is_real(v)) {
            type = 4;
            double d = yyjson_get_real(v);
            memcpy(&dig, &d, sizeof(dig));
        } else if (yyjson_is_str(v)) {
            type = 5;
            len = yyjson_get_len(v);
            const char *s = yyjson_get_str(v);
            dig = s ? fnv_sample(s, (size_t)len) : 0;
        } else if (yyjson_is_arr(v)) {
            type = 6;
            len = yyjson_arr_size(v);
        } else if (yyjson_is_obj(v)) {
            type = 7;
            len = yyjson_obj_size(v);
        }
        printf("1 %d %llu %llu\n", type, (unsigned long long)len,
               (unsigned long long)dig);
    }
    fclose(pf);
    yyjson_doc_free(doc);
    return 0;
}
