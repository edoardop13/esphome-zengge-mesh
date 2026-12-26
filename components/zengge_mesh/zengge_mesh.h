#pragma once

#ifdef USE_ESP32

#include <vector>

#include "esphome/components/esp32_ble_client/ble_client_base.h"
#include "zengge_protocol.h"

namespace esphome::zengge_mesh {

namespace espbt = esphome::esp32_ble_tracker;

/// Commands sent here reach every light in the mesh at once.
static constexpr uint16_t ALL_LIGHTS = 0xFFFF;

struct LightStatus {
  bool online;
  bool rgb;
  uint8_t brightness;  // 0 (off) to 100
  uint8_t value;       // hue 0-255 when rgb, else white temperature 0 (cold) to 100 (warm)
};

class MeshLight {
 public:
  void set_mesh_address(uint16_t address) { this->mesh_address_ = address; }
  uint16_t get_mesh_address() const { return this->mesh_address_; }
  virtual void on_mesh_status(const LightStatus &status) = 0;

  /// The light's latest report; offline until the first one.
  LightStatus reported{};

 protected:
  uint16_t mesh_address_{0};
};

/// One connection to whichever light has the best signal; the mesh relays commands to the others.
class ZenggeMesh final : public esp32_ble_client::BLEClientBase {
 public:
  void set_mesh_name(const char *name) { this->mesh_name_ = name; }
  void set_mesh_password(const char *password) { this->mesh_password_ = password; }
  void register_light(MeshLight *light) { this->lights_.push_back(light); }

  void setup() override;
  void loop() override;
  void dump_config() override;
  void set_state(espbt::ClientState state) override;
  bool parse_device(const espbt::ESPBTDevice &device) override;
  bool gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                           esp_ble_gattc_cb_param_t *param) override;

  /// Queue a command. It replaces waiting ones of the same kind for the same light, or for any light
  /// when sent to ALL_LIGHTS.
  void send_command(uint16_t dest, uint8_t opcode, std::initializer_list<uint8_t> data);
  /// Forget the commands still waiting for a light, or for any light with ALL_LIGHTS.
  void drop_commands(uint16_t dest);

 protected:
  enum class Stage : uint8_t { OFFLINE, LOGIN_WRITE, LOGIN_WAIT, LOGIN_READ, NOTIFY_WRITE, NOTIFY_WAIT, READY };

  struct Command {
    uint32_t queued_at;
    uint16_t dest;
    uint8_t opcode;
    uint8_t len;
    uint8_t data[MAX_COMMAND_DATA];
  };

  void log_discovered_(const espbt::ESPBTDevice &device);
  void set_stage_(Stage stage);
  void start_login_();
  void finish_login_(const uint8_t *data, uint16_t len);
  void handle_notification_(const uint8_t *data, uint16_t len);
  void handle_light_status_(const uint8_t *data);
  void update_all_lights_();
  void build_packet_(uint16_t dest, uint8_t opcode, const uint8_t *data, size_t len, uint8_t *out);
  bool write_(uint16_t handle, uint8_t *data, size_t len);

  const char *mesh_name_{""};
  const char *mesh_password_{""};
  std::vector<MeshLight *> lights_;
  std::vector<Command> queue_;
  std::vector<uint64_t> seen_devices_;
  std::vector<uint8_t> unknown_addresses_;

  uint8_t name_pass_[16];
  uint8_t session_random_[8];
  uint8_t session_key_[16];

  uint64_t best_address_{0};
  uint64_t blocked_address_{0};
  uint32_t search_started_{0};
  uint32_t blocked_at_{0};
  uint32_t idle_since_{0};
  uint32_t stage_since_{0};
  uint32_t last_write_{0};
  uint32_t last_poll_{0};
  uint32_t last_notification_{0};
  int best_rssi_{0};
  uint16_t pair_handle_{0};
  uint16_t command_handle_{0};
  uint16_t status_handle_{0};
  Stage stage_{Stage::OFFLINE};
  bool write_pending_{false};
  bool attempting_{false};
};

}  // namespace esphome::zengge_mesh

#endif  // USE_ESP32
