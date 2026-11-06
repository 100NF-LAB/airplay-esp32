#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../main/plist/bplist_builder.c"

int main(int argc, char **argv) {
  assert(argc == 2);
  uint8_t out[1024], key[32] = {0};
  const char *names[] = {"Living Room", "\xe4\xb8\xad\xe6\x96\x87",
                         "\xf0\x9f\xaa\xab \xe9\x9f\xb3\xe7\xae\xb1",
                         "\xe2\x9a\xa0\xef\xb8\x8f Room"};
  for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
    size_t size = bplist_build_info_response(
        out, sizeof(out), "AA:BB:CC:DD:12:34", names[i], "Macmini9,1", key,
        sizeof(key), UINT64_C(0x567800001234), 2);
    assert(size && size < sizeof(out));
    char path[1024];
    snprintf(path, sizeof(path), "%s/info-%u.plist", argv[1], i);
    FILE *file = fopen(path, "wb");
    assert(file && fwrite(out, 1, size, file) == size);
    fclose(file);
  }
  const char *invalid[] = {"\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80",
                           "\xe4",     "\xf0\x9f",     "\x80"};
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
    assert(!bplist_build_info_response(out, sizeof(out), "device", invalid[i],
                                       "model", key, sizeof(key), 1, 2));
  char too_long[251];
  memset(too_long, 'A', sizeof(too_long) - 1);
  too_long[sizeof(too_long) - 1] = 0;
  assert(!bplist_build_info_response(out, 512, "device", too_long, "model", key,
                                     sizeof(key), 1, 2));
  puts("AirPlay binary plist: valid names, malformed UTF-8 and bounded "
       "capacity passed");
  return 0;
}
