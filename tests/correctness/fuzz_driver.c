/* Bulk case driver for tests/fuzz_json_capi.py.
 *
 * Protocol on stdin: repeated [little-endian u32 length][length bytes].
 * For each case the driver calls anjson_validate and anjson_parse/free, checks
 * the validate==0 <-> parse-success invariant, optionally calls yyjson_read
 * with default flags (-DHAVE_YYJSON), and prints one line of 11 integers:
 *   validate_ret validate_offset_ok parse_ok free_ok consistent
 *   root_type root_len yyjson_ok yyjson_error_code yyjson_error_pos
 *   parse_offset_matches_validate
 * A 5 s alarm terminates the process if a single case hangs.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "anjson.h"

#ifdef HAVE_YYJSON
#include "yyjson.h"
#else
#ifndef YYJSON_PADDING_SIZE
#define YYJSON_PADDING_SIZE 0
#endif
#endif

int main(void) {
  size_t cap = 0;
  unsigned char *buf = NULL;
  unsigned char hdr[4];
  unsigned char empty = 0;

  for (;;) {
    size_t got = fread(hdr, 1, 4, stdin);
    if (got == 0) return 0;
    if (got != 4) return 2;
    uint32_t len = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) |
                   ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
    if (len > 64u * 1024u * 1024u) return 3;
    size_t need = (size_t)len + YYJSON_PADDING_SIZE + 1;
    if (need > cap) {
      unsigned char *nb = (unsigned char *)realloc(buf, need);
      if (!nb) { free(buf); return 4; }
      buf = nb;
      cap = need;
    }
    if (len > 0 && fread(buf, 1, len, stdin) != len) {
      free(buf);
      return 5;
    }
    for (size_t i = 0; i < YYJSON_PADDING_SIZE + 1; i++) buf[len + i] = 0;
    const unsigned char *data = len > 0 ? buf : &empty;

    alarm(5);
    size_t voff = 0;
    int64_t vo = anjson_validate(data, len, &voff);
    size_t poff = 0;
    int64_t doc = anjson_parse(data, len, &poff);
    int parse_ok = doc > 0;
    int free_ok = 1;
    uint32_t type = 0;
    int64_t root_len = -1;
    if (parse_ok) {
      type = anjson_type(doc);
      root_len = anjson_path_len(doc, (const uint8_t *)"", 0);
      anjson_free(doc);
    }
    int consistent = ((vo == 0) == parse_ok) ? 1 : 0;
    int voff_ok = (voff == (vo > 0 ? (size_t)vo : 0)) ? 1 : 0;
    int poff_ok = (poff == (vo > 0 ? (size_t)vo : 0)) ? 1 : 0;

    int yok = -1, ycode = 0;
    size_t ypos = 0;
#ifdef HAVE_YYJSON
    yyjson_read_err err;
    err.code = 0; err.msg = ""; err.pos = 0;
    yyjson_doc *yd = yyjson_read_opts((char *)(uintptr_t)data, len, 0,
                                      NULL, &err);
    yok = yd != NULL ? 1 : 0;
    ycode = (int)(yd ? 0u : (unsigned)err.code);
    ypos = yd ? (size_t)0 : err.pos;
    if (yd) yyjson_doc_free(yd);
#endif
    alarm(0);

    printf("%lld %d %d %d %d %u %lld %d %d %zu %d\n",
           (long long)vo, voff_ok, parse_ok, free_ok, consistent,
           type, (long long)root_len, yok, ycode, ypos, poff_ok);
    fflush(stdout);
  }
}
