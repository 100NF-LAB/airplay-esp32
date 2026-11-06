#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../main/plist/plist_xml.c"

int main(int argc, char **argv) {
  assert(argc == 2);
  char out[4096];
  const char *names[] = {"Living Room", "\xe4\xb8\xad\xe6\x96\x87",
                         "\xf0\x9f\xaa\xab \xe9\x9f\xb3\xe7\xae\xb1",
                         "\xe2\x9a\xa0\xef\xb8\x8f A&B<Room>\"'"};
  const char *key = "A&B<Key>\"'";
  for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
    plist_t p;
    plist_init(&p, out, sizeof(out));
    plist_begin(&p);
    plist_dict_begin(&p);
    plist_dict_string(&p, "name", names[i]);
    plist_dict_string(&p, "model", "Macmini9,1");
    plist_dict_string(&p, key, names[i]);
    plist_dict_int(&p, "signed&<>", INT64_MIN);
    plist_dict_uint(&p, "unsigned&<>", UINT64_MAX);
    plist_dict_bool(&p, "true&<>", true);
    plist_dict_bool(&p, "false&<>", false);
    const uint8_t data[] = {0, 1, 127, 255};
    plist_dict_data(&p, "data&<>", data, sizeof(data));
    plist_dict_array_begin(&p, "array&<>");
    plist_array_int(&p, 96);
    plist_array_int(&p, 103);
    plist_array_end(&p);
    plist_dict_end(&p);
    size_t size = plist_end(&p);
    assert(size == strlen(out));
    char path[1024];
    snprintf(path, sizeof(path), "%s/info-xml-%u.plist", argv[1], i);
    FILE *file = fopen(path, "wb");
    assert(file && fwrite(out, 1, size, file) == size);
    fclose(file);
  }
  /* Insufficient room leaves the prior document bytes and terminator intact;
   * an exact fit includes the complete entities and never consumes a guard. */
  plist_t p;
  memset(out, 'Z', sizeof(out));
  plist_init(&p, out, 20);
  plist_append(&p, "prefix");
  plist_dict_string(&p, "&", "<&>");
  assert(p.size == 6 && !strcmp(out, "prefix") && out[20] == 'Z');
  char expected[256];
  plist_t full;
  plist_init(&full, expected, sizeof(expected));
  plist_dict_string(&full, "&", "<&>");
  size_t needed = full.size;
  memset(out, 'Z', sizeof(out));
  plist_init(&p, out, needed + 1);
  plist_dict_string(&p, "&", "<&>");
  assert(p.size == needed && !strcmp(out, expected) && out[needed + 1] == 'Z');
  memset(out, 'Z', sizeof(out));
  plist_init(&p, out, needed);
  plist_dict_string(&p, "&", "<&>");
  assert(!p.size && out[0] == 0 && out[needed] == 'Z');
  plist_init(&p, out, 0);
  plist_dict_string(&p, "&", "<&>");
  plist_dict_array_begin(&p, "&");
  plist_array_int(&p, 1);
  assert(!p.size);
  puts("AirPlay XML: UTF-8, escaped values/all dictionary keys and capacity "
       "guards passed");
  return 0;
}
