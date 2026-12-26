#include "zengge_protocol.h"

#include <algorithm>
#include <cstring>

#include "esphome/components/ble_device_base/ble_aes_ccm.h"

namespace esphome::zengge_mesh {

// Telink runs AES with key, input and output byte-reversed.
static void encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
  uint8_t k[16], v[16];
  std::reverse_copy(key, key + 16, k);
  std::reverse_copy(in, in + 16, v);
  ble_device_base::aes128_encrypt_block(k, v, out);
  std::reverse(out, out + 16);
}

static void make_checksum(const uint8_t key[16], const uint8_t nonce[8], const uint8_t *payload, size_t len,
                          uint8_t out[16]) {
  uint8_t block[16] = {};
  memcpy(block, nonce, 8);
  block[8] = len;
  encrypt(key, block, out);
  for (size_t i = 0; i < len; i += 16) {
    memcpy(block, out, 16);
    for (size_t j = 0; j < 16 && i + j < len; j++)
      block[j] ^= payload[i + j];
    encrypt(key, block, out);
  }
}

// CTR mode: the same operation encrypts and decrypts.
static void crypt_payload(const uint8_t key[16], const uint8_t nonce[8], uint8_t *payload, size_t len) {
  uint8_t base[16] = {}, stream[16];
  memcpy(base + 1, nonce, 8);
  for (size_t i = 0; i < len; i += 16) {
    encrypt(key, base, stream);
    for (size_t j = 0; j < 16 && i + j < len; j++)
      payload[i + j] ^= stream[j];
    base[0]++;
  }
}

void make_name_pass(const char *name, const char *password, uint8_t out[16]) {
  memset(out, 0, 16);
  for (size_t i = 0; i < 16 && name[i] != '\0'; i++)
    out[i] = name[i];
  for (size_t i = 0; i < 16 && password[i] != '\0'; i++)
    out[i] ^= password[i];
}

void make_pair_packet(const uint8_t name_pass[16], const uint8_t random[8], uint8_t out[PAIR_PACKET_SIZE]) {
  uint8_t key[16] = {}, proof[16];
  memcpy(key, random, 8);
  encrypt(key, name_pass, proof);
  out[0] = 0x0C;
  memcpy(out + 1, random, 8);
  memcpy(out + 9, proof, 8);
}

void make_session_key(const uint8_t name_pass[16], const uint8_t random[8], const uint8_t response[8],
                      uint8_t out[16]) {
  uint8_t value[16];
  memcpy(value, random, 8);
  memcpy(value + 8, response, 8);
  encrypt(name_pass, value, out);
}

void make_command_packet(const uint8_t key[16], const uint8_t mac[6], const uint8_t seq[3], uint16_t dest,
                         uint8_t opcode, const uint8_t *data, size_t len, uint8_t out[MESH_PACKET_SIZE]) {
  const uint8_t nonce[8] = {mac[5], mac[4], mac[3], mac[2], 0x01, seq[0], seq[1], seq[2]};
  uint8_t *payload = out + 5;
  constexpr size_t payload_size = MESH_PACKET_SIZE - 5;
  memset(payload, 0, payload_size);
  payload[0] = dest & 0xFF;
  payload[1] = dest >> 8;
  payload[2] = opcode;
  payload[3] = 0x11;  // vendor id 0x0211
  payload[4] = 0x02;
  if (len > 0)
    memcpy(payload + 5, data, std::min(len, MAX_COMMAND_DATA));

  uint8_t check[16];
  make_checksum(key, nonce, payload, payload_size, check);
  crypt_payload(key, nonce, payload, payload_size);
  memcpy(out, seq, 3);
  memcpy(out + 3, check, 2);
}

bool decrypt_packet(const uint8_t key[16], const uint8_t mac[6], uint8_t packet[MESH_PACKET_SIZE]) {
  const uint8_t nonce[8] = {mac[5], mac[4], mac[3], packet[0], packet[1], packet[2], packet[3], packet[4]};
  uint8_t *payload = packet + 7;
  constexpr size_t payload_size = MESH_PACKET_SIZE - 7;
  crypt_payload(key, nonce, payload, payload_size);
  uint8_t check[16];
  make_checksum(key, nonce, payload, payload_size, check);
  return memcmp(check, packet + 5, 2) == 0;
}

}  // namespace esphome::zengge_mesh
