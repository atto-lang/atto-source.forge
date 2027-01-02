// Explicit stdout capability for native hosted guests. Link a different
// provider to mediate records, or omit it to deny the capability at link time.
#include <cstddef>
#include <cstdio>

extern "C" int atto_host_stdout_record(const unsigned char *data, std::size_t size) {
  if (size == 0) return 0;
  return data && std::fwrite(data, 1, size, stdout) == size && std::fflush(stdout) == 0 ? 0 : 1;
}
