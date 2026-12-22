/* C11 smoke test for INSITU/pool read modes, flags and lifetime guards. */
#define _POSIX_C_SOURCE 200809L
#include "anjson.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int checks = 0;

#define CHECK(cond, what)                                                    \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            fprintf(stderr, "read_modes_c_smoke FAIL: %s (line %d)\n",       \
                    (what), __LINE__);                                       \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static long read_vmrss_kb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[256];
    long kb = -1;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "VmRSS:", 6) == 0) {
            if (sscanf(line + 6, "%ld", &kb) != 1) kb = -1;
            break;
        }
    }
    fclose(f);
    return kb;
}

static int path_string(int64_t doc, const char *path, uint8_t *out,
                       size_t cap, size_t *out_len) {
    return (int)anjson_path_string(doc, (const uint8_t *)path, strlen(path),
                                   out, cap, out_len);
}

static int path_raw(int64_t doc, const char *path, uint8_t *out,
                    size_t cap, size_t *out_len) {
    return (int)anjson_path_raw(doc, (const uint8_t *)path, strlen(path),
                                out, cap, out_len);
}

static int test_insitu(void) {
    const char *src = "{\"a\":12,\"s\":\"hi\\n\\u0041\",\"f\":1.5,"
                      "\"arr\":[1,2]}";
    size_t len = strlen(src);
    uint8_t *buf = (uint8_t *)malloc(len + 8 + 64);
    CHECK(buf != NULL, "alloc insitu buffer");
    memset(buf, 0x5A, len + 8 + 64);
    memcpy(buf + 8, src, len);
    anjson_parse_error err;
    err.code = 0xDEAD;
    err.offset = 0xDEAD;
    int64_t doc = anjson_parse_insitu(buf + 8, len, 0, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK && err.offset == 0, "insitu parse");
    for (int i = 0; i < 8; i++) CHECK(buf[i] == 0x5A, "insitu pre-guard");
    for (size_t i = 0; i < 64; i++)
        CHECK(buf[8 + len + i] == 0x5A, "insitu post-guard");
    /* yyjson-compatible in-place mutation. */
    CHECK(memcmp(buf + 8, "{\"a\0", 4) == 0, "key closing quote NUL");
    int found_hi = 0;
    for (size_t i = 0; i + 5 <= len; i++) {
        if (memcmp(buf + 8 + i, "hi\nA\0", 5) == 0) {
            found_hi = 1;
            break;
        }
    }
    CHECK(found_hi, "escaped string in place");
    uint8_t out[64];
    size_t n = 0;
    CHECK(anjson_type(doc) == ANJSON_TYPE_OBJECT, "insitu root type");
    CHECK(anjson_path_u64(doc, (const uint8_t *)"a", 1, 99) == 12, "insitu int");
    CHECK(anjson_path_f64(doc, (const uint8_t *)"f", 1, -1.0) == 1.5, "insitu real");
    CHECK(anjson_path_u64(doc, (const uint8_t *)"arr/1", 5, 99) == 2,
          "insitu array");
    CHECK(path_string(doc, "s", out, sizeof out, &n) == ANJSON_OK && n == 4 &&
              memcmp(out, "hi\nA", 4) == 0, "insitu decoded string");
    uint8_t snap[256];
    memcpy(snap, buf, len + 8 + 64);
    anjson_free(doc);
    CHECK(memcmp(snap, buf, len + 8 + 64) == 0, "insitu free leaves buffer");
    free(buf);

    /* Exact-length unaligned buffer: no write outside [data, data+len). */
    uint8_t small[128];
    memset(small, 0x6B, sizeof small);
    memcpy(small + 1, "{\"a\":1}", 7);
    err.code = 0xDEAD;
    doc = anjson_parse_insitu(small + 1, 7, 0, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "insitu unaligned exact");
    CHECK(small[0] == 0x6B && small[8] == 0x6B, "insitu exact guards");
    if (doc > 0) anjson_free(doc);

    /* ALLOW_INVALID_UNICODE: control characters and invalid UTF-8 allowed. */
    uint8_t badstr[64];
    memset(badstr, 0, sizeof badstr);
    memcpy(badstr, "\"a\x01\xff\"", 5);
    err.code = 0xDEAD;
    doc = anjson_parse_insitu(badstr, 5, ANJSON_READ_ALLOW_INVALID_UNICODE, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "insitu invalid unicode flag");
    if (doc > 0) {
        CHECK(path_string(doc, "", out, sizeof out, &n) == ANJSON_OK &&
                  n == 3 && out[0] == 'a' && out[1] == 0x01 && out[2] == 0xFF,
              "invalid unicode bytes kept");
        anjson_free(doc);
    }
    return 0;
}

static int test_pool(void) {
    const char *src = "{\"a\":12,\"s\":\"hi\\n\\u0041\",\"arr\":[1,2,true]}";
    size_t len = strlen(src);
    uint8_t *pbuf = (uint8_t *)malloc(2048);
    CHECK(pbuf != NULL, "alloc pool");
    CHECK(anjson_pool_init(NULL, 2048) == 0, "pool init NULL");
    CHECK(anjson_pool_init(pbuf, 256) == 0, "pool init too small");
    anjson_pool pool = anjson_pool_init(pbuf, 2048);
    CHECK(pool > 0, "pool init");
    CHECK(anjson_pool_used(pool) == 0, "pool used initial");
    anjson_parse_error err;
    err.code = 0xDEAD;
    uint8_t *in = (uint8_t *)malloc(len + 1);
    CHECK(in != NULL, "alloc pool input");
    memcpy(in, src, len);
    in[len] = 0x7E;
    int64_t doc = anjson_pool_parse(pool, in, len, 0, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "pool parse");
    size_t used = anjson_pool_used(pool);
    CHECK(used > 368 + len, "pool used formula");
    CHECK(anjson_type(doc) == ANJSON_TYPE_OBJECT, "pool root type");
    CHECK(anjson_path_u64(doc, (const uint8_t *)"a", 1, 99) == 12, "pool int");
    CHECK(anjson_path_bool(doc, (const uint8_t *)"arr/2", 5, false) == true,
          "pool bool");
    uint8_t out[64];
    size_t n = 0;
    CHECK(path_string(doc, "s", out, sizeof out, &n) == ANJSON_OK && n == 4 &&
              memcmp(out, "hi\nA", 4) == 0, "pool decoded string");
    anjson_free(doc);
    CHECK(in[len] == 0x7E, "pool input guard");
    CHECK(anjson_pool_used(pool) == 0, "pool free resets used");

    /* Failure returns PARSE and leaves the pool usable with used=0. */
    err.code = 0xDEAD;
    doc = anjson_pool_parse(pool, (const uint8_t *)"[1,", 3, 0, &err);
    CHECK(doc == 0 && err.code == ANJSON_ERR_PARSE && err.offset == 4,
          "pool parse error");
    CHECK(anjson_pool_used(pool) == 0, "pool failed parse used");
    doc = anjson_pool_parse(pool, in, len, 0, &err);
    CHECK(doc > 0, "pool reusable");
    if (doc > 0) anjson_free(doc);

    /* Too-small pool reports NO_MEMORY. */
    uint8_t tiny[512];
    anjson_pool sp = anjson_pool_init(tiny, sizeof tiny);
    CHECK(sp > 0, "tiny pool init");
    char big[208];
    memset(big, 'a', sizeof big);
    memcpy(big, "{\"x\":\"", 6);
    memcpy(big + 206, "\"}", 2);
    err.code = 0xDEAD;
    doc = anjson_pool_parse(sp, (const uint8_t *)big, sizeof big, 0, &err);
    CHECK(doc == 0 && err.code == ANJSON_ERR_NO_MEMORY, "pool NO_MEMORY");
    anjson_pool_free(sp);
    CHECK(anjson_pool_parse(sp, in, len, 0, &err) == 0 &&
              err.code == ANJSON_ERR_INVALID_ARGUMENT, "freed pool rejected");

    /* INSITU pool borrows caller buffer and excludes its bytes from used. */
    uint8_t *ibuf = (uint8_t *)malloc(len + 5 + 32);
    CHECK(ibuf != NULL, "alloc insitu pool buffer");
    memset(ibuf, 0x4C, len + 5 + 32);
    memcpy(ibuf + 5, src, len);
    err.code = 0xDEAD;
    doc = anjson_pool_parse(pool, ibuf + 5, len, ANJSON_READ_INSITU, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "pool insitu");
    CHECK(anjson_pool_used(pool) <= 368 + 16 * 32, "pool insitu used");
    for (int i = 0; i < 5; i++) CHECK(ibuf[i] == 0x4C, "pool insitu pre-guard");
    for (size_t i = 0; i < 32; i++)
        CHECK(ibuf[5 + len + i] == 0x4C, "pool insitu post-guard");
    CHECK(anjson_path_u64(doc, (const uint8_t *)"arr/1", 5, 0) == 2,
          "pool insitu query");
    anjson_free(doc);
    free(ibuf);

    /* 1000 parse/free cycles reuse one pool without RSS growth. */
    uint8_t *loopbuf = (uint8_t *)malloc(4096);
    CHECK(loopbuf != NULL, "alloc loop pool");
    anjson_pool lp = anjson_pool_init(loopbuf, 4096);
    CHECK(lp > 0, "loop pool init");
    (void)read_vmrss_kb(); /* warm up /proc and stdio lazy pages */
    for (int i = 0; i < 100; i++) {
        memcpy(in, src, len);
        doc = anjson_pool_parse(lp, in, len, 0, &err);
        CHECK(doc > 0, "warm cycle parse");
        CHECK(anjson_path_u64(doc, (const uint8_t *)"a", 1, 0) == 12,
              "warm cycle query");
        anjson_free(doc);
    }
    long rss0 = read_vmrss_kb();
    for (int i = 0; i < 1000; i++) {
        doc = anjson_pool_parse(lp, in, len, 0, &err);
        CHECK(doc > 0 && anjson_path_u64(doc, (const uint8_t *)"a", 1, 0) == 12,
              "loop cycle parse");
        anjson_free(doc);
        CHECK(anjson_pool_used(lp) == 0, "loop cycle used 0");
    }
    long rss1 = read_vmrss_kb();
    for (int i = 0; i < 1000; i++) {
        doc = anjson_pool_parse(lp, in, len, 0, &err);
        CHECK(doc > 0 && anjson_path_u64(doc, (const uint8_t *)"a", 1, 0) == 12,
              "loop2 cycle parse");
        anjson_free(doc);
    }
    long rss2 = read_vmrss_kb();
    printf("pool 1000 cycles rss_kb: before=%ld after=%ld delta=%ld "
           "second_delta=%ld\n",
           rss0, rss1, rss1 - rss0, rss2 - rss1);
    CHECK(rss0 > 0 && rss1 - rss0 <= 64 && rss2 - rss1 <= 64,
          "pool 1000 cycles RSS stable");
    anjson_pool_free(lp);
    free(loopbuf);
    free(in);
    free(pbuf);
    return 0;
}

static int test_flags(void) {
    anjson_parse_error err;
    int64_t doc;
    uint8_t buf[256];

    memcpy(buf, "{\"a\":1} trailing", 16);
    err.code = 0xDEAD;
    doc = anjson_parse_ex(buf, 16, ANJSON_READ_STOP_WHEN_DONE, 0, &err);
    CHECK(doc > 0, "STOP_WHEN_DONE");
    if (doc > 0) anjson_free(doc);

    memcpy(buf, "[1,2,]", 6);
    doc = anjson_parse_ex(buf, 6, ANJSON_READ_ALLOW_TRAILING_COMMAS, 0, &err);
    CHECK(doc > 0, "trailing comma flag");
    if (doc > 0) anjson_free(doc);

    memcpy(buf, "//c\n[1]", 7);
    doc = anjson_parse_ex(buf, 7, ANJSON_READ_ALLOW_COMMENTS, 0, &err);
    CHECK(doc > 0, "comments flag");
    if (doc > 0) anjson_free(doc);

    memcpy(buf, "[NaN,-Infinity]", 15);
    doc = anjson_parse_ex(buf, 15, ANJSON_READ_ALLOW_INF_AND_NAN, 0, &err);
    CHECK(doc > 0, "inf/nan flag");
    if (doc > 0) anjson_free(doc);

    memcpy(buf, "\xEF\xBB\xBF{\"a\":1}", 10);
    doc = anjson_parse_ex(buf, 10, ANJSON_READ_ALLOW_BOM, 0, &err);
    CHECK(doc > 0, "BOM flag");
    if (doc > 0) anjson_free(doc);

    memcpy(buf, "[123,1e400,18446744073709551616]", 32);
    doc = anjson_parse_ex(buf, 32, ANJSON_READ_BIGNUM_AS_RAW, 0, &err);
    CHECK(doc > 0 && anjson_path_type(doc, (const uint8_t *)"0", 1) ==
                         ANJSON_TYPE_INT, "bignum normal int");
    CHECK(anjson_path_type(doc, (const uint8_t *)"1", 1) == ANJSON_TYPE_RAW,
          "bignum overflow real raw");
    CHECK(anjson_path_type(doc, (const uint8_t *)"2", 1) == ANJSON_TYPE_RAW,
          "bignum overflow int raw");
    uint8_t raw[64];
    size_t n = 0;
    CHECK(path_raw(doc, "1", raw, sizeof raw, &n) == ANJSON_OK && n == 5 &&
              memcmp(raw, "1e400", 5) == 0, "bignum raw bytes");
    CHECK(anjson_path_u64(doc, (const uint8_t *)"0", 1, 99) == 123,
          "bignum flag keeps normal int");
    CHECK(anjson_path_u64(doc, (const uint8_t *)"1", 1, 99) == 99,
          "raw number not typed as int");
    if (doc > 0) anjson_free(doc);

    memcpy(buf, "[1,2]", 5);
    err.code = 0xDEAD;
    err.offset = 0xDEAD;
    doc = anjson_parse_ex(buf, 5, 1u << 15, 0, &err);
    CHECK(doc == 0 && err.code == ANJSON_ERR_INVALID_ARGUMENT &&
              err.offset == 0, "unsupported flag bit");

    {
        const char *j5 = "{a: 'x\\x41', b: +0x10, c: [1,2,],}";
        size_t j5len = strlen(j5);
        memcpy(buf, j5, j5len);
        doc = anjson_parse_ex(buf, j5len,
                              ANJSON_READ_ALLOW_EXT_NUMBER |
                              ANJSON_READ_ALLOW_EXT_ESCAPE |
                              ANJSON_READ_ALLOW_SINGLE_QUOTED_STR |
                              ANJSON_READ_ALLOW_UNQUOTED_KEY |
                              ANJSON_READ_ALLOW_TRAILING_COMMAS, 0, &err);
        CHECK(doc > 0, "extended flags parse");
        if (doc > 0) {
            uint8_t str[16];
            size_t sl = 0;
            CHECK(anjson_path_u64(doc, (const uint8_t *)"b", 1, 0) == 16,
                  "extended hex number");
            CHECK(path_string(doc, "a", str, sizeof str, &sl) == ANJSON_OK &&
                      sl == 2 && memcmp(str, "xA", 2) == 0,
                  "extended escape value");
            anjson_free(doc);
        }
    }

    memcpy(buf, "[123]", 5);
    doc = anjson_parse_ex(buf, 5, ANJSON_READ_NUMBER_AS_RAW, 0, &err);
    CHECK(doc > 0 && anjson_type(doc) == ANJSON_TYPE_ARRAY &&
              anjson_path_type(doc, (const uint8_t *)"0", 1) == ANJSON_TYPE_RAW,
          "NUMBER_AS_RAW type");
    CHECK(path_raw(doc, "0", raw, sizeof raw, &n) == ANJSON_OK && n == 3 &&
              memcmp(raw, "123", 3) == 0, "NUMBER_AS_RAW bytes");
    if (doc > 0) anjson_free(doc);
    return 0;
}

static int test_guard_pages(void) {
    long ps = sysconf(_SC_PAGESIZE);
    CHECK(ps > 0, "page size");
    size_t mapsz = (size_t)ps * 3;
    uint8_t *m = (uint8_t *)mmap(NULL, mapsz, PROT_READ | PROT_WRITE,
                                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(m != MAP_FAILED, "mmap guard");
    CHECK(mprotect(m, (size_t)ps, PROT_NONE) == 0, "mprotect first");
    CHECK(mprotect(m + (size_t)ps * 2, (size_t)ps, PROT_NONE) == 0,
          "mprotect last");
    uint8_t *end = m + (size_t)ps * 2;
    const char *js = "{\"a\":[1,2,3],\"s\":\"x\\ny\"}";
    size_t len = strlen(js);
    /* Data ends exactly at the guard page: catches over-reads and over-writes. */
    uint8_t *p = end - len;
    memcpy(p, js, len);
    anjson_parse_error err;
    int64_t doc = anjson_parse_insitu(p, len, 0, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "guard end insitu");
    if (doc > 0) anjson_free(doc);
    /* Data starts exactly after the guard page: catches under-reads. */
    uint8_t *q = m + (size_t)ps;
    memcpy(q, js, len);
    doc = anjson_parse_insitu(q, len, 0, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "guard start insitu");
    if (doc > 0) anjson_free(doc);
    /* Non-insitu copy path also reads exactly len bytes. */
    memcpy(q, js, len);
    doc = anjson_parse_ex(q, len, 0, 0, &err);
    CHECK(doc > 0 && err.code == ANJSON_OK, "guard start parse_ex");
    if (doc > 0) anjson_free(doc);
    munmap(m, mapsz);
    return 0;
}

static int test_deep(void) {
    size_t depth = 100000;
    size_t len = depth * 2 + 1;
    uint8_t *text = (uint8_t *)malloc(len);
    CHECK(text != NULL, "alloc deep text");
    memset(text, '[', depth);
    text[depth] = '1';
    memset(text + depth + 1, ']', depth);
    anjson_parse_error err;
    int64_t doc = anjson_parse_insitu(text, len, 0, &err);
    CHECK(doc > 0 && anjson_type(doc) == ANJSON_TYPE_ARRAY &&
              anjson_path_len(doc, (const uint8_t *)"", 0) == 1,
          "deep 100k insitu");
    if (doc > 0) anjson_free(doc);
    free(text);

    size_t psz = len * 2 + depth * 16 + 8192;
    uint8_t *pb = (uint8_t *)malloc(psz);
    uint8_t *tb = (uint8_t *)malloc(len);
    CHECK(pb != NULL && tb != NULL, "alloc deep pool");
    size_t d = depth;
    memset(tb, '[', d);
    tb[d] = '1';
    memset(tb + d + 1, ']', d);
    anjson_pool pool = anjson_pool_init(pb, psz);
    CHECK(pool > 0, "deep pool init");
    doc = anjson_pool_parse(pool, tb, len, 0, &err);
    CHECK(doc > 0 && anjson_type(doc) == ANJSON_TYPE_ARRAY &&
              anjson_path_len(doc, (const uint8_t *)"", 0) == 1,
          "deep 100k pool");
    if (doc > 0) anjson_free(doc);
    anjson_pool_free(pool);
    free(pb);
    free(tb);
    return 0;
}

int main(void) {
    if (test_insitu()) return 1;
    if (test_pool()) return 1;
    if (test_flags()) return 1;
    if (test_guard_pages()) return 1;
    if (test_deep()) return 1;
    printf("read_modes_c_smoke ok (%d checks)\n", checks);
    return 0;
}
