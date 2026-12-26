#pragma once

#include <cstddef>
#include <cstdint>

// Telink BLE mesh packet format as used by Zengge / Hao Deng lights.
// No ESP32 dependencies here, so tests/ can build it on a computer.
//
// Protocol details from https://github.com/SleepyNinja0o/Zengge-Home (MIT).
namespace esphome::zengge_mesh {

static constexpr size_t PAIR_PACKET_SIZE = 17;
static constexpr size_t MESH_PACKET_SIZE = 20;
static constexpr size_t MAX_COMMAND_DATA = 10;

static constexpr uint8_t OPCODE_POWER = 0xD0;
static constexpr uint8_t OPCODE_COLOR = 0xE2;
static constexpr uint8_t OPCODE_STATUS = 0xDC;

/// Mesh name XOR password, each zero-padded to 16 bytes.
void make_name_pass(const char *name, const char *password, uint8_t out[16]);

/// Login request: 0x0C, our 8 random bytes, 8 bytes proving we know the credentials.
void make_pair_packet(const uint8_t name_pass[16], const uint8_t random[8], uint8_t out[PAIR_PACKET_SIZE]);

/// Session key from our random bytes and the 8 the light answered with.
void make_session_key(const uint8_t name_pass[16], const uint8_t random[8], const uint8_t response[8],
                      uint8_t out[16]);

/// Encrypted command. `mac` is most significant byte first, `seq` must differ between packets.
void make_command_packet(const uint8_t key[16], const uint8_t mac[6], const uint8_t seq[3], uint16_t dest,
                         uint8_t opcode, const uint8_t *data, size_t len, uint8_t out[MESH_PACKET_SIZE]);

/// Decrypt a notification in place. False when its checksum does not match.
bool decrypt_packet(const uint8_t key[16], const uint8_t mac[6], uint8_t packet[MESH_PACKET_SIZE]);

}  // namespace esphome::zengge_mesh
