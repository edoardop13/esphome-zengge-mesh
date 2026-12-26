// Exposes the component's packet functions to test_protocol.py. All arguments are hex.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../components/zengge_mesh/zengge_protocol.h"

using namespace esphome::zengge_mesh;

static std::vector<uint8_t> hex(const char *text) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i + 1 < strlen(text); i += 2)
    out.push_back(strtoul(std::string(text + i, 2).c_str(), nullptr, 16));
  return out;
}

static void print(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++)
    printf("%02x", data[i]);
  printf("\n");
}

int main(int, char **argv) {
  const std::string mode = argv[1];
  if (mode == "login") {  // name password random response
    uint8_t name_pass[16], pair[PAIR_PACKET_SIZE], key[16];
    make_name_pass(argv[2], argv[3], name_pass);
    make_pair_packet(name_pass, hex(argv[4]).data(), pair);
    make_session_key(name_pass, hex(argv[4]).data(), hex(argv[5]).data(), key);
    print(pair, sizeof(pair));
    print(key, sizeof(key));
  } else if (mode == "command") {  // key mac seq dest opcode data
    uint8_t packet[MESH_PACKET_SIZE];
    const auto data = hex(argv[7]);
    make_command_packet(hex(argv[2]).data(), hex(argv[3]).data(), hex(argv[4]).data(), strtoul(argv[5], nullptr, 16),
                        strtoul(argv[6], nullptr, 16), data.data(), data.size(), packet);
    print(packet, sizeof(packet));
  } else {  // decrypt key mac packet
    auto packet = hex(argv[4]);
    if (decrypt_packet(hex(argv[2]).data(), hex(argv[3]).data(), packet.data())) {
      print(packet.data(), packet.size());
    } else {
      printf("rejected\n");
    }
  }
}
