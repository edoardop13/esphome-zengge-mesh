#pragma once

#ifdef USE_ESP32

#include "esphome/components/light/light_output.h"
#include "esphome/components/light/light_state.h"
#include "zengge_mesh.h"

namespace esphome::zengge_mesh {

class ZenggeLight final : public light::LightOutput, public MeshLight {
 public:
  void set_parent(ZenggeMesh *parent) { this->parent_ = parent; }
  void set_cold_white_temperature(float mireds) { this->cold_mireds_ = mireds; }
  void set_warm_white_temperature(float mireds) { this->warm_mireds_ = mireds; }

  light::LightTraits get_traits() override;
  void setup_state(light::LightState *state) override { this->state_ = state; }
  void write_state(light::LightState *state) override;
  void on_mesh_status(const LightStatus &status) override;

 protected:
  /// A light's state in the units of the mesh commands.
  struct Target {
    bool on;
    bool rgb;
    uint8_t brightness;   // 1-100
    uint8_t color[3];     // when rgb
    uint8_t temperature;  // when white: 0 (cold) to 100 (warm)
  };

  Target to_target_(const light::LightColorValues &values) const;

  ZenggeMesh *parent_{nullptr};
  light::LightState *state_{nullptr};
  float cold_mireds_{0};
  float warm_mireds_{0};
  Target last_{};
  uint32_t last_command_{0};
  bool started_{false};
  bool commanded_{false};
};

}  // namespace esphome::zengge_mesh

#endif  // USE_ESP32
