/* Evaluate files with yyjson 0.13.0 default flags.
 * Usage: yyjson_eval <file>...
 * Prints one line per file: accepted error_pos error_code
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

#include "yyjson.h"

static unsigned char *read_all(const char *path, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long sz = ftell(f);
  if (sz < 0) { fclose(f); return NULL; }
  if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
  size_t len = (size_t)sz;
  unsigned char *buf = (unsigned char *)malloc(len + YYJSON_PADDING_SIZE + 1);
  if (!buf) { fclose(f); return NULL; }
  if (len > 0 && fread(buf, 1, len, f) != len) { free(buf); fclose(f); return NULL; }
  fclose(f);
  for (size_t i = 0; i < YYJSON_PADDING_SIZE; i++) buf[len + i] = 0;
  buf[len] = 0;
  *out_len = len;
  return buf;
}

int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) {
    size_t len = 0;
    unsigned char *buf = read_all(argv[i], &len);
    if (!buf) {
      printf("0 0 0\n");
      continue;
    }
    yyjson_read_err err;
    err.code = 0;
    err.msg = "";
    err.pos = 0;
    yyjson_doc *doc = yyjson_read_opts((char *)buf, len, 0, NULL, &err);
    int ok = doc != NULL;
    if (doc) yyjson_doc_free(doc);
    printf("%d %zu %u\n", ok, ok ? (size_t)0 : err.pos,
           ok ? 0u : (unsigned)err.code);
    free(buf);
  }
  return 0;
}
