#include <cstdio>
#include <vector>
#include <cstdint>
#include <rfb/obfuscate.h>
int main() {
  std::vector<uint8_t> v = rfb::obfuscate("testpass");
  for (auto b : v) printf("%02x", b);
  printf("\n");
  std::string back = rfb::deobfuscate(v.data(), v.size());
  printf("roundtrip: %s\n", back.c_str());
  return 0;
}
