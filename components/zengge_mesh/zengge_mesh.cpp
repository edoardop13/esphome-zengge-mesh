#include "zengge_mesh.h"

#ifdef USE_ESP32

#include <algorithm>
#include <cinttypes>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome::zengge_mesh {

static const char *const TAG = "zengge_mesh";

static const char *const SERVICE_UUID = "00010203-0405-0607-0809-0a0b0c0d1910";
static const char *const STATUS_UUID = "00010203-0405-0607-0809-0a0b0c0d1911";
static const char *const COMMAND_UUID = "00010203-0405-0607-0809-0a0b0c0d1912";
static const char *const PAIR_UUID = "00010203-0405-0607-0809-0a0b0c0d1914";

static constexpr uint32_t SEARCH_TIME = 3000;           // compare signals this long before choosing
static constexpr uint32_t SEARCH_EXPIRY = 15000;        // the chosen light went silent: choose again
static constexpr uint32_t RECONNECT_DELAY = 2000;       // pause between connections
static constexpr uint32_t BLOCK_TIME = 30000;           // avoid a light that failed, so others get a turn
static constexpr uint32_t STEP_DELAY = 300;             // the lights need this between login steps
static constexpr uint32_t STEP_TIMEOUT = 8000;          // for every login step and write
static constexpr uint32_t COMMAND_GAP = 150;            // let the mesh relay one command before the next
static constexpr uint32_t COMMAND_EXPIRY = 10000;       // too late to be what the user still wants
static constexpr uint32_t POLL_INTERVAL = 30000;        // status request
static constexpr uint32_t NOTIFICATION_TIMEOUT = 95000;  // three polls without an answer
static constexpr uint8_t BRIDGE_ADDRESS = 0xFF;         // the vendor's Wi-Fi bridge, not a light

void ZenggeMesh::setup() {
  BLEClientBase::setup();
  make_name_pass(this->mesh_name_, this->mesh_password_, this->name_pass_);
}

void ZenggeMesh::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Zengge Mesh:\n"
                "  Mesh name: %s\n"
                "  Lights: %u",
                this->mesh_name_, (unsigned) this->lights_.size());
}

void ZenggeMesh::set_stage_(Stage stage) {
  this->stage_ = stage;
  this->stage_since_ = millis();
}

void ZenggeMesh::set_state(espbt::ClientState state) {
  BLEClientBase::set_state(state);
  if (state == espbt::ClientState::DISCOVERED) {
    this->attempting_ = true;
  } else if (state == espbt::ClientState::IDLE || state == espbt::ClientState::DISCONNECTING) {
    if (this->stage_ == Stage::READY)
      ESP_LOGW(TAG, "Connection to the mesh lost");
    if (this->attempting_) {  // never got through the login
      this->attempting_ = false;
      this->blocked_address_ = this->address_;
      this->blocked_at_ = millis();
    }
    this->set_stage_(Stage::OFFLINE);
    this->write_pending_ = false;
    this->best_address_ = 0;
    this->idle_since_ = millis();
  }
}

// ---------------------------------------------------------------- discovery

void ZenggeMesh::log_discovered_(const espbt::ESPBTDevice &device) {
  const uint64_t address = device.address_uint64();
  if (std::find(this->seen_devices_.begin(), this->seen_devices_.end(), address) != this->seen_devices_.end())
    return;
  // Telink advertisement: mesh id (2), MAC (4), product (2), status (1), mesh address (2)
  for (const auto &entry : device.get_manufacturer_datas()) {
    if (entry.uuid != espbt::ESPBTUUID::from_uint16(0x0211) || entry.data.size() < 11)
      continue;
    const uint16_t mesh_address = entry.data[9] | (entry.data[10] << 8);
    ESP_LOGI(TAG, "Found light: mesh_address 0x%02X, signal %d dBm", mesh_address, device.get_rssi());
    this->seen_devices_.push_back(address);
    return;
  }
}

bool ZenggeMesh::parse_device(const espbt::ESPBTDevice &device) {
  if (device.get_name() != this->mesh_name_)
    return false;
  this->log_discovered_(device);

  if (this->state() != espbt::ClientState::IDLE || this->gattc_if_ == ESP_GATT_IF_NONE)
    return false;
  const uint32_t now = millis();
  if (now - this->idle_since_ < RECONNECT_DELAY)
    return false;
  const uint64_t address = device.address_uint64();
  if (address == this->blocked_address_ && now - this->blocked_at_ < BLOCK_TIME)
    return false;

  if (this->best_address_ == 0 || now - this->search_started_ > SEARCH_EXPIRY) {
    this->search_started_ = now;
    this->best_address_ = address;
    this->best_rssi_ = device.get_rssi();
  } else if (device.get_rssi() > this->best_rssi_) {
    this->best_address_ = address;
    this->best_rssi_ = device.get_rssi();
  }
  if (now - this->search_started_ < SEARCH_TIME || address != this->best_address_)
    return false;

  this->set_address(address);
  this->set_remote_addr_type(device.get_address_type());
  this->set_state(espbt::ClientState::DISCOVERED);  // the tracker calls connect() next
  return true;
}

// ---------------------------------------------------------------- connection

bool ZenggeMesh::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t gattc_if,
                                     esp_ble_gattc_cb_param_t *param) {
  if (!BLEClientBase::gattc_event_handler(event, gattc_if, param))
    return false;

  switch (event) {
    case ESP_GATTC_SEARCH_CMPL_EVT:
      this->start_login_();
      break;
    case ESP_GATTC_WRITE_CHAR_EVT:
      this->write_pending_ = false;
      if (param->write.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Write failed, status=%d", param->write.status);
        this->disconnect();
      } else if (this->stage_ == Stage::LOGIN_WRITE) {
        this->set_stage_(Stage::LOGIN_WAIT);
      } else if (this->stage_ == Stage::NOTIFY_WRITE) {
        this->set_stage_(Stage::NOTIFY_WAIT);
      }
      break;
    case ESP_GATTC_READ_CHAR_EVT:
      if (this->stage_ != Stage::LOGIN_READ || param->read.handle != this->pair_handle_)
        break;
      if (param->read.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Reading the login answer failed, status=%d", param->read.status);
        this->disconnect();
      } else {
        this->finish_login_(param->read.value, param->read.value_len);
      }
      break;
    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      // These lights have no notify descriptor (the base class warns about it): writing 0x01 to the
      // status characteristic, which the first poll does, turns notifications on instead.
      if (this->stage_ != Stage::NOTIFY_WAIT)
        break;
      if (param->reg_for_notify.status != ESP_GATT_OK) {
        ESP_LOGW(TAG, "Registering for status failed, status=%d", param->reg_for_notify.status);
        this->disconnect();
        break;
      }
      ESP_LOGI(TAG, "Connected to the mesh through %s", this->address_str());
      this->attempting_ = false;
      this->last_notification_ = millis();
      this->last_poll_ = millis() - POLL_INTERVAL;  // poll right away
      this->set_stage_(Stage::READY);
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (this->stage_ == Stage::READY && param->notify.handle == this->status_handle_)
        this->handle_notification_(param->notify.value, param->notify.value_len);
      break;
    default:
      break;
  }
  return true;
}

void ZenggeMesh::start_login_() {
  const auto service = espbt::ESPBTUUID::from_raw(SERVICE_UUID);
  auto *pair = this->get_characteristic(service, espbt::ESPBTUUID::from_raw(PAIR_UUID));
  auto *command = this->get_characteristic(service, espbt::ESPBTUUID::from_raw(COMMAND_UUID));
  auto *status = this->get_characteristic(service, espbt::ESPBTUUID::from_raw(STATUS_UUID));
  if (pair == nullptr || command == nullptr || status == nullptr) {
    ESP_LOGW(TAG, "%s is not a Zengge mesh light", this->address_str());
    this->disconnect();
    return;
  }
  this->pair_handle_ = pair->handle;
  this->command_handle_ = command->handle;
  this->status_handle_ = status->handle;

  uint8_t packet[PAIR_PACKET_SIZE];
  random_bytes(this->session_random_, sizeof(this->session_random_));
  make_pair_packet(this->name_pass_, this->session_random_, packet);
  this->set_stage_(Stage::LOGIN_WRITE);
  this->write_(this->pair_handle_, packet, sizeof(packet));
}

void ZenggeMesh::finish_login_(const uint8_t *data, uint16_t len) {
  if (len < 9 || data[0] != 0x0D) {
    if (len > 0 && data[0] == 0x0E) {
      ESP_LOGE(TAG, "%s rejected mesh_name / mesh_password", this->address_str());
    } else {
      ESP_LOGW(TAG, "%s sent an unexpected login answer", this->address_str());
    }
    this->disconnect();
    return;
  }
  make_session_key(this->name_pass_, this->session_random_, data + 1, this->session_key_);

  uint8_t packet[MESH_PACKET_SIZE];
  this->build_packet_(0x0211, 0x01, nullptr, 0, packet);
  this->set_stage_(Stage::NOTIFY_WRITE);
  this->write_(this->status_handle_, packet, sizeof(packet));
}

void ZenggeMesh::build_packet_(uint16_t dest, uint8_t opcode, const uint8_t *data, size_t len, uint8_t *out) {
  uint8_t seq[3];
  random_bytes(seq, sizeof(seq));
  make_command_packet(this->session_key_, this->get_remote_bda(), seq, dest, opcode, data, len, out);
}

bool ZenggeMesh::write_(uint16_t handle, uint8_t *data, size_t len) {
  this->last_write_ = millis();
  const esp_err_t err = esp_ble_gattc_write_char(this->gattc_if_, this->conn_id_, handle, len, data,
                                                 ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Write not accepted, error=%d", err);
    this->disconnect();
    return false;
  }
  this->write_pending_ = true;
  return true;
}

void ZenggeMesh::loop() {
  BLEClientBase::loop();
  if (this->stage_ == Stage::OFFLINE)
    return;
  const uint32_t now = millis();

  if (this->stage_ != Stage::READY) {
    const uint32_t elapsed = now - this->stage_since_;
    if (elapsed > STEP_TIMEOUT) {
      ESP_LOGW(TAG, "Login to %s timed out", this->address_str());
      this->disconnect();
    } else if (this->stage_ == Stage::LOGIN_WAIT && elapsed >= STEP_DELAY) {
      this->set_stage_(Stage::LOGIN_READ);
      if (esp_ble_gattc_read_char(this->gattc_if_, this->conn_id_, this->pair_handle_, ESP_GATT_AUTH_REQ_NONE) !=
          ESP_OK)
        this->disconnect();
    } else if (this->stage_ == Stage::NOTIFY_WAIT && elapsed >= STEP_DELAY && !this->notify_registration_pending()) {
      if (this->register_for_notify(this->status_handle_) != ESP_OK)
        this->disconnect();
    }
    return;
  }

  if (this->write_pending_) {
    if (now - this->last_write_ > STEP_TIMEOUT) {
      ESP_LOGW(TAG, "No answer to a write");
      this->disconnect();
    }
    return;
  }
  if (now - this->last_notification_ > NOTIFICATION_TIMEOUT) {
    ESP_LOGW(TAG, "The mesh stopped reporting its status");
    this->disconnect();
    return;
  }
  if (now - this->last_write_ < COMMAND_GAP)
    return;

  while (!this->queue_.empty()) {
    const Command command = this->queue_.front();
    this->queue_.erase(this->queue_.begin());
    if (now - command.queued_at > COMMAND_EXPIRY) {
      ESP_LOGW(TAG, "Dropped an old command for 0x%02X", command.dest);
      continue;
    }
    uint8_t packet[MESH_PACKET_SIZE];
    this->build_packet_(command.dest, command.opcode, command.data, command.len, packet);
    this->write_(this->command_handle_, packet, sizeof(packet));
    return;
  }

  if (now - this->last_poll_ >= POLL_INTERVAL) {
    this->last_poll_ = now;
    uint8_t request = 0x01;
    this->write_(this->status_handle_, &request, 1);
  }
}

// ---------------------------------------------------------------- commands and status

static bool covers(uint16_t dest, uint16_t other) { return dest == ALL_LIGHTS || dest == other; }

void ZenggeMesh::send_command(uint16_t dest, uint8_t opcode, std::initializer_list<uint8_t> data) {
  Command command{};
  command.queued_at = millis();
  command.dest = dest;
  command.opcode = opcode;
  command.len = std::min(data.size(), MAX_COMMAND_DATA);
  std::copy_n(data.begin(), command.len, command.data);
  // data[1] tells power from brightness; colour and white exclude each other, so any E2 replaces an E2.
  // The new command goes last: replacing in place could send "off" before an older "colour".
  this->queue_.erase(std::remove_if(this->queue_.begin(), this->queue_.end(),
                                    [&command](const Command &other) {
                                      return covers(command.dest, other.dest) && other.opcode == command.opcode &&
                                             (command.opcode == OPCODE_COLOR || other.data[1] == command.data[1]);
                                    }),
                     this->queue_.end());
  this->queue_.push_back(command);
}

void ZenggeMesh::drop_commands(uint16_t dest) {
  this->queue_.erase(std::remove_if(this->queue_.begin(), this->queue_.end(),
                                    [dest](const Command &command) { return covers(dest, command.dest); }),
                     this->queue_.end());
}

void ZenggeMesh::handle_notification_(const uint8_t *data, uint16_t len) {
  if (len != MESH_PACKET_SIZE)
    return;
  uint8_t packet[MESH_PACKET_SIZE];
  memcpy(packet, data, sizeof(packet));
  if (!decrypt_packet(this->session_key_, this->get_remote_bda(), packet)) {
    ESP_LOGD(TAG, "Ignored a status that does not decrypt");
    return;
  }
  this->last_notification_ = millis();
  if (packet[7] != OPCODE_STATUS)
    return;
  this->handle_light_status_(packet + 10);  // each packet reports up to two lights
  this->handle_light_status_(packet + 15);
}

void ZenggeMesh::handle_light_status_(const uint8_t *data) {
  const uint8_t address = data[0];
  if (address == 0 || address == BRIDGE_ADDRESS)
    return;
  const LightStatus status{
      .online = data[1] != 0,
      .rgb = data[3] == 63 || data[3] == 42,
      .brightness = std::min<uint8_t>(data[2], 100),
      .value = data[4],
  };
  ESP_LOGD(TAG, "Light 0x%02X: online=%d brightness=%u mode=%u value=%u", address, status.online, data[2], data[3],
           data[4]);
  bool known = false;
  for (auto *light : this->lights_) {
    if (light->get_mesh_address() == address) {
      light->reported = status;
      light->on_mesh_status(status);
      known = true;
    }
  }
  if (known)
    this->update_all_lights_();
  if (!known && std::find(this->unknown_addresses_.begin(), this->unknown_addresses_.end(), address) ==
                    this->unknown_addresses_.end()) {
    this->unknown_addresses_.push_back(address);
    ESP_LOGW(TAG, "Light 0x%02X is in the mesh but not in your configuration", address);
  }
}

void ZenggeMesh::update_all_lights_() {
  // On while any light is on, showing the first of those in configuration order.
  const MeshLight *shown = nullptr;
  for (const auto *light : this->lights_) {
    if (light->get_mesh_address() == ALL_LIGHTS || !light->reported.online)
      continue;
    if (shown == nullptr || (shown->reported.brightness == 0 && light->reported.brightness > 0))
      shown = light;
  }
  if (shown == nullptr)
    return;
  for (auto *light : this->lights_) {
    if (light->get_mesh_address() == ALL_LIGHTS)
      light->on_mesh_status(shown->reported);
  }
}

}  // namespace esphome::zengge_mesh

#endif  // USE_ESP32
