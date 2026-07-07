#include "ibo_ivr10.h"

#include <cstdio>

#include "esphome/core/log.h"

namespace esphome {
namespace ibo_ivr10 {

static const char *const TAG = "ibo_ivr10";

void IBOIVR10Component::setup() {
  this->rx_buffer_.reserve(128);
  this->wake_start_ms_ = millis() + LISTEN_BEFORE_WAKE_MS;
  this->load_stored_setpoint_();

  // Warn if the YAML UART settings do not match the protocol.
  this->check_uart_settings(9600, 1, uart::UART_CONFIG_PARITY_NONE, 8);

  // Low-latency UART delivery. These are ESP32-relevant; on other platforms they may be no-ops.
  this->set_rx_full_threshold(1);
  this->set_rx_timeout(1);

  this->publish_bool_(this->connectivity_binary_sensor_, false, this->last_connectivity_pub_, this->has_last_connectivity_pub_);
  this->publish_bool_(this->running_binary_sensor_, false, this->last_running_pub_, this->has_last_running_pub_);
  this->publish_bool_(this->saturated_binary_sensor_, false, this->last_saturated_pub_, this->has_last_saturated_pub_);
  this->publish_float_(this->frequency_sensor_, 0.0f, this->last_frequency_pub_);
  this->publish_text_(this->state_text_sensor_, "idle");
}

void IBOIVR10Component::dump_config() {
  ESP_LOGCONFIG(TAG, "IBO IVR-10 monitor");
  ESP_LOGCONFIG(TAG, "  Fixed master index: 0x%02X", MASTER_INDEX);
  ESP_LOGCONFIG(TAG, "  Fixed fake slave index: 0x%02X", FAKE_SLAVE_INDEX);
  ESP_LOGCONFIG(TAG, "  Required P023: %u", REQUIRED_P023);
  ESP_LOGCONFIG(TAG, "  Required P024: %u", REQUIRED_P024);
  if (this->has_stored_setpoint_) {
    std::array<uint8_t, FRAME_LEN> wake{};
    this->build_wake_frame_(wake);
    ESP_LOGCONFIG(TAG, "  Stored setpoint: %.1f bar", this->stored_setpoint_x10_ / 10.0f);
    ESP_LOGCONFIG(TAG, "  Wake frame: %s", this->hex_(wake.data(), wake.size()).c_str());
  } else {
    ESP_LOGCONFIG(TAG, "  Stored setpoint: not available; directed wake disabled until a valid 0x01 setpoint is observed");
  }
  ESP_LOGCONFIG(TAG, "  Wake ACK quiet time: %u ms", static_cast<unsigned>(WAKE_ACK_QUIET_MS));
  ESP_LOGCONFIG(TAG, "  ACK delay: %u us", static_cast<unsigned>(ACK_DELAY_US));
}

void IBOIVR10Component::loop() {
  this->read_uart_();
  this->process_rx_buffer_();
  this->handle_alive_timeout_();
  this->handle_wake_();
}

void IBOIVR10Component::read_uart_() {
  uint8_t byte;
  while (this->available() > 0 && this->read_byte(&byte)) {
    this->rx_buffer_.push_back(byte);

    // Important for ACK timing: process as soon as one full frame is available,
    // instead of draining the whole UART FIFO first. Otherwise ACK for 01 00 01
    // may be sent only after the master has already moved on to later slots.
    if (this->rx_buffer_.size() >= FRAME_LEN) {
      this->process_rx_buffer_();
    }
  }

  // Hard resync guard.
  if (this->rx_buffer_.size() > 256) {
    const size_t keep = FRAME_LEN - 1;
    this->rx_buffer_.erase(this->rx_buffer_.begin(), this->rx_buffer_.end() - keep);
    ESP_LOGW(TAG, "RX buffer overflow/resync; kept last %u bytes", static_cast<unsigned>(keep));
  }
}

void IBOIVR10Component::process_rx_buffer_() {
  while (this->rx_buffer_.size() >= FRAME_LEN) {
    bool found = false;

    for (size_t i = 0; i <= this->rx_buffer_.size() - FRAME_LEN; i++) {
      const uint8_t *candidate = this->rx_buffer_.data() + i;

      if (checksum_ok_(candidate)) {
        std::array<uint8_t, FRAME_LEN> frame{};
        std::copy(candidate, candidate + FRAME_LEN, frame.begin());

        if (i > 0) {
          ESP_LOGV(TAG, "Dropped %u byte(s) before valid frame", static_cast<unsigned>(i));
        }
        this->rx_buffer_.erase(this->rx_buffer_.begin(), this->rx_buffer_.begin() + i + FRAME_LEN);
        this->handle_frame_(frame.data());
        found = true;
        break;
      }
    }

    if (!found) {
      // Keep a suffix which may be the beginning of the next frame.
      if (this->rx_buffer_.size() > 64) {
        this->rx_buffer_.erase(this->rx_buffer_.begin(), this->rx_buffer_.end() - (FRAME_LEN - 1));
      }
      break;
    }
  }
}

void IBOIVR10Component::handle_frame_(const uint8_t *frame) {
  switch (frame[0]) {
    case 0x01:
      this->handle_01_(frame);
      break;
    case 0x81:
      this->handle_81_(frame);
      break;
    case 0xA0:
      this->handle_a0_(frame);
      break;
    default:
      this->warn_unknown_frame_(frame);
      break;
  }
}

void IBOIVR10Component::handle_01_(const uint8_t *frame) {
  const uint8_t src = frame[1];
  const uint8_t dst = frame[2];
  const uint8_t p023 = frame[7];
  const uint8_t p024 = frame[8];

  if (src != MASTER_INDEX) {
    this->warn_unsupported_01_(frame, "source is not master index 0");
    return;
  }
  if (p023 != REQUIRED_P023 || p024 != REQUIRED_P024) {
    this->warn_unsupported_01_(frame, "required P023/P024 not met");
    return;
  }

  // From here the fixed configuration is proven on the bus.
  // ACK must be the very first side effect for timing reasons.
  if (dst == FAKE_SLAVE_INDEX) {
    // Match the timing of the working Python fake-slave. Immediate ACK after
    // a fully parsed frame appears to be too early for some IVR10 units.
    delayMicroseconds(ACK_DELAY_US);
    this->send_ack_();
  }

  this->config_ok_seen_ = true;
  this->follow_master_ = true;
  this->wake_quiet_until_ms_ = 0;
  this->mark_master_alive_();

  const float pressure = frame[3] / 10.0f;
  const uint8_t setpoint_x10 = frame[4];
  const float setpoint = setpoint_x10 / 10.0f;
  const float pressure_deviation = setpoint - pressure;
  const uint8_t group_cmd = frame[5];
  const bool running = (group_cmd & 0x01) != 0;
  // HA entity is named "saturated" by design; protocol-wise this is the assist/demand bit.
  const bool saturated = (group_cmd & 0x02) != 0;

  this->last_group_cmd_ = group_cmd;
  this->update_stored_setpoint_(setpoint_x10);

  ESP_LOGD(TAG,
           "01 raw=%s pressure=%.1f setpoint=%.1f pressure_deviation=%.1f group_cmd_raw=0x%02X running=%u saturated=%u p023=%u p024=%u dst=0x%02X",
           this->hex_(frame, FRAME_LEN).c_str(), pressure, setpoint, pressure_deviation, group_cmd, running, saturated, p023, p024,
           dst);

  this->publish_float_(this->pressure_sensor_, pressure, this->last_pressure_pub_);
  this->publish_float_(this->pressure_setpoint_sensor_, setpoint, this->last_pressure_setpoint_pub_);
  this->publish_float_(this->pressure_deviation_sensor_, pressure_deviation, this->last_pressure_deviation_pub_);
  this->publish_bool_(this->running_binary_sensor_, running, this->last_running_pub_, this->has_last_running_pub_);
  this->publish_bool_(this->saturated_binary_sensor_, saturated, this->last_saturated_pub_,
                      this->has_last_saturated_pub_);

  this->publish_derived_state_();
}

void IBOIVR10Component::handle_81_(const uint8_t *frame) {
  ESP_LOGD(TAG, "81 raw=%s", this->hex_(frame, FRAME_LEN).c_str());

  // This is P1 ACKing our directed WAKE poll:
  //   TX 01 01 00 00 00 00 02 00 02 06
  //   RX 81 01 00 01 00 00 00 00 00 83
  // It only proves that the inverter is present on the bus. It is not yet
  // FOLLOW_MASTER; for that we still require a valid 0x01 frame from P1.
  if (frame[1] == FAKE_SLAVE_INDEX && frame[2] == MASTER_INDEX && frame[3] == 0x01) {
    this->mark_master_alive_();

    if (!this->follow_master_) {
      const uint32_t until = millis() + WAKE_ACK_QUIET_MS;
      if (until > this->wake_quiet_until_ms_) {
        this->wake_quiet_until_ms_ = until;
      }
      ESP_LOGD(TAG, "WAKE acknowledged by P1; pausing wake TX and waiting for real master poll 01 00 01");
    }
  }
}

void IBOIVR10Component::handle_a0_(const uint8_t *frame) {
  const uint8_t src = frame[1];
  const uint8_t subtype = frame[2];

  if (src != MASTER_INDEX) {
    this->warn_unexpected_a0_(frame, "source is not master index 0");
    return;
  }

  if (subtype != A0_EXPECTED_SUBTYPE) {
    this->warn_unexpected_a0_(frame, "unexpected A0 subtype");
    return;
  }

  this->mark_master_alive_();

  // Do not use A0 operationally until we have seen a valid 0x01 proving required P023/P024.
  if (!this->config_ok_seen_) {
    ESP_LOGV(TAG, "Ignoring A0 before validated 0x01 config: raw=%s", this->hex_(frame, FRAME_LEN).c_str());
    return;
  }

  const uint16_t regulator_raw = (static_cast<uint16_t>(frame[3]) << 8) | frame[4];
  const float regulator = regulator_raw / 10.0f;
  const bool tail_zero = frame[5] == 0x00 && frame[6] == 0x00 && frame[7] == 0x00 && frame[8] == 0x00;
  const bool tail_valid = frame[5] == 0x01 && frame[6] == frame[7] && frame[7] == frame[8];
  const float command_hz = tail_valid ? (((static_cast<uint16_t>(frame[5]) << 8) | frame[6]) / 10.0f) : NAN;
  const bool discovery = tail_zero && frame[3] == 0x01 && frame[4] <= 0x0F;

  char command_hz_str[16];
  if (tail_valid) {
    std::snprintf(command_hz_str, sizeof(command_hz_str), "%.1f", command_hz);
  } else {
    std::snprintf(command_hz_str, sizeof(command_hz_str), "-");
  }

  ESP_LOGD(TAG, "A0 raw=%s reg_raw=%u regulator_output=%.1f tail_valid=%u command_hz=%s group_cmd_raw=0x%02X",
           this->hex_(frame, FRAME_LEN).c_str(), regulator_raw, regulator, tail_valid, command_hz_str,
           this->last_group_cmd_);

  if (!tail_zero && !tail_valid) {
    this->warn_unexpected_a0_(frame, "invalid A0 tail; expected zeros or 01 XX XX XX with equal repeated bytes");
    return;
  }

  if (discovery) {
    ESP_LOGD(TAG, "A0 discovery/countdown ignored for sensors: raw=%s", this->hex_(frame, FRAME_LEN).c_str());
    return;
  }

  this->last_regulator_output_raw_ = regulator_raw;
  this->last_regulator_output_ = regulator;
  this->last_tail_valid_ = tail_valid;
  this->last_tail_zero_ = tail_zero;
  this->last_command_hz_ = command_hz;

  this->publish_float_(this->regulator_output_sensor_, regulator, this->last_regulator_output_pub_);
  this->publish_derived_state_();
}

void IBOIVR10Component::handle_wake_() {
  if (this->follow_master_) {
    return;
  }

  const uint32_t now = millis();
  if (now < this->wake_start_ms_) {
    return;
  }

  // If P1 replied to our directed wake with 0x81, stop transmitting for a few
  // seconds. Otherwise we keep P1 in the temporary slave/0/0 display state and
  // it never gets a quiet window to become master and send 01 00 01.
  if (this->wake_quiet_until_ms_ != 0) {
    if (now < this->wake_quiet_until_ms_) {
      return;
    }
    this->wake_quiet_until_ms_ = 0;
    ESP_LOGD(TAG, "Wake quiet window expired; retrying directed wake if master poll was not seen");
  }

  if (now - this->last_wake_ms_ < WAKE_INTERVAL_MS) {
    return;
  }

  this->send_wake_();
}

void IBOIVR10Component::handle_alive_timeout_() {
  const uint32_t now = millis();
  if (this->last_master_frame_ms_ == 0) {
    return;
  }

  if (now - this->last_master_frame_ms_ <= ALIVE_TIMEOUT_MS) {
    return;
  }

  this->last_master_frame_ms_ = 0;
  this->follow_master_ = false;
  this->config_ok_seen_ = false;
  this->wake_start_ms_ = now + LISTEN_BEFORE_WAKE_MS;
  this->last_group_cmd_ = 0x00;
  this->last_tail_valid_ = false;
  this->last_tail_zero_ = true;
  this->last_command_hz_ = NAN;

  ESP_LOGW(TAG, "Master timeout; marking offline; wake will retry after listen/quiet delay");

  this->publish_bool_(this->connectivity_binary_sensor_, false, this->last_connectivity_pub_, this->has_last_connectivity_pub_);
  this->publish_bool_(this->running_binary_sensor_, false, this->last_running_pub_, this->has_last_running_pub_);
  this->publish_bool_(this->saturated_binary_sensor_, false, this->last_saturated_pub_, this->has_last_saturated_pub_);
  this->publish_float_(this->frequency_sensor_, 0.0f, this->last_frequency_pub_);
  this->publish_text_(this->state_text_sensor_, "idle");
}

void IBOIVR10Component::send_ack_() {
  this->write_array(ACK_FRAME);
  this->flush();
  ESP_LOGD(TAG, "TX ACK %s", this->hex_(ACK_FRAME.data(), ACK_FRAME.size()).c_str());
}

void IBOIVR10Component::send_wake_() {
  if (!this->has_stored_setpoint_) {
    const uint32_t now = millis();
    if (this->last_no_setpoint_warn_ms_ == 0 || now - this->last_no_setpoint_warn_ms_ >= WARN_THROTTLE_MS) {
      this->last_no_setpoint_warn_ms_ = now;
      ESP_LOGW(TAG, "Wake skipped: no stored pressure setpoint available yet");
    }
    return;
  }

  std::array<uint8_t, FRAME_LEN> wake{};
  this->build_wake_frame_(wake);
  this->write_array(wake);
  this->flush();
  this->last_wake_ms_ = millis();
  ESP_LOGD(TAG, "TX WAKE %s setpoint=%.1f", this->hex_(wake.data(), wake.size()).c_str(),
           this->stored_setpoint_x10_ / 10.0f);
}

void IBOIVR10Component::build_wake_frame_(std::array<uint8_t, FRAME_LEN> &frame) const {
  frame = {0x01,
           FAKE_SLAVE_INDEX,
           MASTER_INDEX,
           0x00,
           this->stored_setpoint_x10_,
           0x00,
           static_cast<uint8_t>(1U << FAKE_SLAVE_INDEX),
           REQUIRED_P023,
           REQUIRED_P024,
           0x00};
  frame[9] = checksum_(frame.data(), FRAME_LEN - 1);
}

void IBOIVR10Component::mark_master_alive_() {
  this->last_master_frame_ms_ = millis();
  this->publish_bool_(this->connectivity_binary_sensor_, true, this->last_connectivity_pub_, this->has_last_connectivity_pub_);
}

void IBOIVR10Component::load_stored_setpoint_() {
  this->setpoint_pref_ = global_preferences->make_preference<StoredSetpointPreference>(SETPOINT_PREF_KEY);

  StoredSetpointPreference stored{};
  if (this->setpoint_pref_.load(&stored) && stored.magic == SETPOINT_PREF_MAGIC && stored.setpoint_x10 <= 100) {
    this->stored_setpoint_x10_ = stored.setpoint_x10;
    this->has_stored_setpoint_ = true;
    ESP_LOGI(TAG, "Loaded stored pressure setpoint %.1f bar", this->stored_setpoint_x10_ / 10.0f);
  } else {
    this->stored_setpoint_x10_ = 0;
    this->has_stored_setpoint_ = false;
    ESP_LOGI(TAG, "No stored pressure setpoint available; wake is disabled until one is observed from the inverter");
  }
}

void IBOIVR10Component::update_stored_setpoint_(uint8_t setpoint_x10) {
  if (setpoint_x10 > 100) {
    ESP_LOGW(TAG, "Ignoring out-of-range setpoint from inverter: raw=%u", setpoint_x10);
    return;
  }

  if (this->has_stored_setpoint_ && this->stored_setpoint_x10_ == setpoint_x10) {
    return;
  }

  this->stored_setpoint_x10_ = setpoint_x10;
  this->has_stored_setpoint_ = true;

  StoredSetpointPreference stored{};
  stored.magic = SETPOINT_PREF_MAGIC;
  stored.setpoint_x10 = setpoint_x10;
  stored.reserved[0] = 0;
  stored.reserved[1] = 0;
  stored.reserved[2] = 0;

  if (this->setpoint_pref_.save(&stored)) {
    ESP_LOGI(TAG, "Stored pressure setpoint %.1f bar", setpoint_x10 / 10.0f);
  } else {
    ESP_LOGW(TAG, "Failed to persist pressure setpoint %.1f bar", setpoint_x10 / 10.0f);
  }
}

uint8_t IBOIVR10Component::checksum_(const uint8_t *data, size_t len) {
  uint16_t sum = 0;
  for (size_t i = 0; i < len; i++) {
    sum += data[i];
  }
  return static_cast<uint8_t>(sum & 0xFF);
}

bool IBOIVR10Component::checksum_ok_(const uint8_t *frame) { return checksum_(frame, FRAME_LEN - 1) == frame[9]; }


std::string IBOIVR10Component::hex_(const uint8_t *data, size_t len) {
  std::string out;
  out.reserve(len * 3);
  char tmp[4];
  for (size_t i = 0; i < len; i++) {
    if (i > 0) {
      out.push_back(' ');
    }
    std::snprintf(tmp, sizeof(tmp), "%02X", data[i]);
    out += tmp;
  }
  return out;
}

void IBOIVR10Component::publish_float_(sensor::Sensor *sensor, float value, float &last_value, float epsilon) {
  if (sensor == nullptr) {
    return;
  }

  if (std::isnan(last_value) || std::fabs(value - last_value) > epsilon) {
    sensor->publish_state(value);
    last_value = value;
  }
}

void IBOIVR10Component::publish_bool_(binary_sensor::BinarySensor *sensor, bool value, bool &last_value,
                                        bool &has_last) {
  if (sensor == nullptr) {
    return;
  }

  if (!has_last || value != last_value) {
    sensor->publish_state(value);
    last_value = value;
    has_last = true;
  }
}

void IBOIVR10Component::publish_text_(text_sensor::TextSensor *sensor, const std::string &value) {
  if (sensor == nullptr) {
    return;
  }

  if (value != this->last_state_pub_) {
    sensor->publish_state(value);
    this->last_state_pub_ = value;
  }
}

void IBOIVR10Component::publish_derived_state_() {
  std::string state = "idle";
  float frequency = 0.0f;

  // A0 stop-transition has priority over group_cmd.
  // During shutdown group_cmd can remain 0x01 for a few cycles while A0[3:4]
  // is already in the 00FF..00F0 range and A0 tail still contains a stale
  // 01 XX XX XX value around 50 Hz. In that case publish state=stopping and
  // use regulator_output as Frequency, not command_hz/tail.
  const bool a0_low_reg_stop_transition =
      this->last_tail_valid_ && this->last_regulator_output_raw_ < 0x0100;

  if (a0_low_reg_stop_transition || (this->last_group_cmd_ == 0x00 && this->last_tail_valid_)) {
    state = "stopping";
    frequency = this->last_regulator_output_;
  } else if (this->last_group_cmd_ != 0x00) {
    state = "running";
    if (this->last_tail_valid_ && !std::isnan(this->last_command_hz_)) {
      frequency = this->last_command_hz_;
    } else {
      // No fresh A0 command yet. Do not reuse an old latched value.
      frequency = 0.0f;
    }
  } else {
    state = "idle";
    frequency = 0.0f;
  }

  char command_hz_str[16];
  if (!std::isnan(this->last_command_hz_)) {
    std::snprintf(command_hz_str, sizeof(command_hz_str), "%.1f", this->last_command_hz_);
  } else {
    std::snprintf(command_hz_str, sizeof(command_hz_str), "-");
  }
  ESP_LOGD(TAG,
           "derived state=%s frequency=%.1f group_cmd=0x%02X tail_valid=%u reg_raw=%u reg=%.1f command_hz=%s",
           state.c_str(), frequency, this->last_group_cmd_, this->last_tail_valid_,
           this->last_regulator_output_raw_, this->last_regulator_output_, command_hz_str);

  this->publish_float_(this->frequency_sensor_, frequency, this->last_frequency_pub_);
  this->publish_text_(this->state_text_sensor_, state);
}


void IBOIVR10Component::warn_unknown_frame_(const uint8_t *frame) {
  const uint32_t now = millis();
  if (this->last_unknown_frame_warn_ms_ == 0 || now - this->last_unknown_frame_warn_ms_ >= WARN_THROTTLE_MS) {
    this->last_unknown_frame_warn_ms_ = now;
    ESP_LOGW(TAG, "Unknown frame type 0x%02X: raw=%s", frame[0], this->hex_(frame, FRAME_LEN).c_str());
  } else {
    ESP_LOGV(TAG, "Unknown frame type 0x%02X: raw=%s", frame[0], this->hex_(frame, FRAME_LEN).c_str());
  }
}

void IBOIVR10Component::warn_unsupported_01_(const uint8_t *frame, const char *reason) {
  const uint32_t now = millis();
  if (this->last_unsupported_01_warn_ms_ == 0 || now - this->last_unsupported_01_warn_ms_ >= WARN_THROTTLE_MS) {
    this->last_unsupported_01_warn_ms_ = now;
    ESP_LOGW(TAG, "Unsupported 0x01 frame (%s); not taking control/ACK: raw=%s", reason,
             this->hex_(frame, FRAME_LEN).c_str());
  } else {
    ESP_LOGV(TAG, "Unsupported 0x01 frame (%s): raw=%s", reason, this->hex_(frame, FRAME_LEN).c_str());
  }
}

void IBOIVR10Component::warn_unexpected_a0_(const uint8_t *frame, const char *reason) {
  const uint32_t now = millis();
  if (this->last_unexpected_a0_warn_ms_ == 0 || now - this->last_unexpected_a0_warn_ms_ >= WARN_THROTTLE_MS) {
    this->last_unexpected_a0_warn_ms_ = now;
    ESP_LOGW(TAG, "Unexpected A0 frame (%s): raw=%s subtype=0x%02X", reason,
             this->hex_(frame, FRAME_LEN).c_str(), frame[2]);
  } else {
    ESP_LOGV(TAG, "Unexpected A0 frame (%s): raw=%s subtype=0x%02X", reason,
             this->hex_(frame, FRAME_LEN).c_str(), frame[2]);
  }
}

}  // namespace ibo_ivr10
}  // namespace esphome
