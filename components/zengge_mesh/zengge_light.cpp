#include "zengge_light.h"

#ifdef USE_ESP32

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"

namespace esphome::zengge_mesh {

// Reports sent before a command took effect would undo it in the UI.
static constexpr uint32_t STATUS_HOLD_OFF = 3000;
// The mesh reports only a coarse hue; smaller differences are rounding.
static constexpr int HUE_TOLERANCE = 10;

light::LightTraits ZenggeLight::get_traits() {
  auto traits = light::LightTraits();
  traits.set_supported_color_modes({light::ColorMode::RGB, light::ColorMode::COLOR_TEMPERATURE});
  traits.set_min_mireds(this->cold_mireds_);
  traits.set_max_mireds(this->warm_mireds_);
  return traits;
}

ZenggeLight::Target ZenggeLight::to_target_(const light::LightColorValues &values) const {
  Target target{};
  target.on = values.is_on();
  target.rgb = values.get_color_mode() == light::ColorMode::RGB;
  target.brightness = std::clamp<int>(lroundf(values.get_brightness() * 100), 1, 100);
  if (target.rgb) {
    const float scale = values.get_color_brightness() * 255;
    target.color[0] = lroundf(values.get_red() * scale);
    target.color[1] = lroundf(values.get_green() * scale);
    target.color[2] = lroundf(values.get_blue() * scale);
  } else {
    // The lights' scale is linear in Kelvin.
    const float cold = 1e6f / this->cold_mireds_, warm = 1e6f / this->warm_mireds_;
    const float mireds = std::clamp(values.get_color_temperature(), this->cold_mireds_, this->warm_mireds_);
    target.temperature = std::clamp<int>(lroundf((cold - 1e6f / mireds) / (cold - warm) * 100), 0, 100);
  }
  return target;
}

void ZenggeLight::write_state(light::LightState *state) {
  // Target values, not the steps of a transition: the mesh is too slow for those.
  const Target target = this->to_target_(state->remote_values);
  const Target last = this->last_;
  this->last_ = target;
  if (!this->started_) {
    // Start-up: leave the lights as they are, their first status report updates this entity.
    this->started_ = true;
    return;
  }

  const uint16_t dest = this->mesh_address_;
  const bool power_changed = target.on != last.on;
  const bool color_changed = target.rgb != last.rgb || !std::equal(target.color, target.color + 3, last.color) ||
                             target.temperature != last.temperature;
  const bool brightness_changed = target.brightness != last.brightness;
  const bool changed = power_changed || (target.on && (color_changed || brightness_changed));
  if (!changed && state->is_transitioning())
    return;
  this->last_command_ = millis();
  this->commanded_ = true;

  if (!target.on) {
    this->parent_->drop_commands(dest);
    this->parent_->send_command(dest, OPCODE_POWER, {0xFF, 0x01, 0x00});
    return;
  }
  // Without a change this repeats "on", for a light that missed the command.
  if (power_changed || !changed)
    this->parent_->send_command(dest, OPCODE_POWER, {0xFF, 0x01, 0x01});
  // On turning on, send everything: what was set while off never reached the light.
  if (target.rgb) {
    if (color_changed || power_changed)
      this->parent_->send_command(dest, OPCODE_COLOR,
                                  {0xFF, 0x60, target.color[0], target.color[1], target.color[2]});
    if (brightness_changed || color_changed || power_changed)
      this->parent_->send_command(dest, OPCODE_POWER, {0xFF, 0x02, target.brightness, 0x06});
  } else if (color_changed || brightness_changed || power_changed) {
    // The white command carries the brightness.
    this->parent_->send_command(dest, OPCODE_COLOR, {0xFF, 0x62, target.temperature, target.brightness});
  }
}

void ZenggeLight::on_mesh_status(const LightStatus &status) {
  if (this->state_ == nullptr || !this->started_ || !status.online)
    return;
  if (this->commanded_ && millis() - this->last_command_ < STATUS_HOLD_OFF)
    return;

  auto values = this->state_->remote_values;
  const bool on = status.brightness > 0;
  values.set_state(on);
  if (on) {
    // Only touch what differs in the lights' units, to keep the exact values the user chose.
    if (status.brightness != this->last_.brightness)
      values.set_brightness(status.brightness / 100.0f);

    if (status.rgb) {
      int hue;
      float saturation, value;
      rgb_to_hsv(values.get_red(), values.get_green(), values.get_blue(), hue, saturation, value);
      const int reported = lroundf(status.value * 360.0f / 255.0f) % 360;
      const int distance = std::abs(hue - reported);
      // A pale colour has no reliable hue, so keep it.
      const bool hue_differs = saturation > 0.2f && std::min(distance, 360 - distance) > HUE_TOLERANCE;
      if (!this->last_.rgb || hue_differs) {
        float red, green, blue;
        hsv_to_rgb(reported, 1.0f, 1.0f, red, green, blue);
        values.set_color_mode(light::ColorMode::RGB);
        values.set_color_brightness(1.0f);
        values.set_red(red);
        values.set_green(green);
        values.set_blue(blue);
      }
    } else if (this->last_.rgb || std::abs(status.value - this->last_.temperature) > 1) {
      const float cold = 1e6f / this->cold_mireds_, warm = 1e6f / this->warm_mireds_;
      const float kelvin = cold - (cold - warm) * std::min<int>(status.value, 100) / 100.0f;
      values.set_color_mode(light::ColorMode::COLOR_TEMPERATURE);
      values.set_color_temperature(1e6f / kelvin);
    }
  }
  if (this->state_->set_external_state(values))
    this->last_ = this->to_target_(values);
}

}  // namespace esphome::zengge_mesh

#endif  // USE_ESP32
