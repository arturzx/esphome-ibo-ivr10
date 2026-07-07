#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/preferences.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"

namespace esphome {
namespace ibo_ivr10 {

class IBOIVR10Component : public Component, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_connectivity_binary_sensor(binary_sensor::BinarySensor *sensor) { this->connectivity_binary_sensor_ = sensor; }
  void set_pressure_sensor(sensor::Sensor *sensor) { this->pressure_sensor_ = sensor; }
  void set_pressure_setpoint_sensor(sensor::Sensor *sensor) { this->pressure_setpoint_sensor_ = sensor; }
  void set_pressure_deviation_sensor(sensor::Sensor *sensor) { this->pressure_deviation_sensor_ = sensor; }
  void set_running_binary_sensor(binary_sensor::BinarySensor *sensor) { this->running_binary_sensor_ = sensor; }
  void set_saturated_binary_sensor(binary_sensor::BinarySensor *sensor) { this->saturated_binary_sensor_ = sensor; }
  void set_regulator_output_sensor(sensor::Sensor *sensor) { this->regulator_output_sensor_ = sensor; }
  void set_frequency_sensor(sensor::Sensor *sensor) { this->frequency_sensor_ = sensor; }
  void set_state_text_sensor(text_sensor::TextSensor *sensor) { this->state_text_sensor_ = sensor; }

 protected:
  static constexpr uint8_t FRAME_LEN = 10;
  static constexpr uint8_t MASTER_INDEX = 0x00;
  static constexpr uint8_t FAKE_SLAVE_INDEX = 0x01;
  static constexpr uint8_t REQUIRED_P023 = 0x00;
  static constexpr uint8_t REQUIRED_P024 = 0x02;
  static constexpr uint8_t A0_EXPECTED_SUBTYPE = 0x07;

  struct StoredSetpointPreference {
    uint32_t magic;
    uint8_t setpoint_x10;
    uint8_t reserved[3];
  };

  static constexpr uint32_t SETPOINT_PREF_MAGIC = 0x49565231UL;  // "IVR1"
  static constexpr uint32_t SETPOINT_PREF_KEY = 0x49565210UL;

  static constexpr uint32_t LISTEN_BEFORE_WAKE_MS = 1500;
  static constexpr uint32_t WAKE_INTERVAL_MS = 250;
  // After P1 ACKs our wake probe, stop transmitting for a while.
  // Repeating directed wake keeps the inverter in temporary slave/0/0 display state.
  static constexpr uint32_t WAKE_ACK_QUIET_MS = 6000;
  static constexpr uint32_t ALIVE_TIMEOUT_MS = 3000;
  static constexpr uint32_t WARN_THROTTLE_MS = 5000;
  // Real slave does not seem to answer immediately; Python emulator worked with ~7.5 ms.
  // Delay is applied after receiving a valid 01 00 01 poll and before TX ACK.
  static constexpr uint32_t ACK_DELAY_US = 7500;

  static constexpr std::array<uint8_t, FRAME_LEN> ACK_FRAME = {
      0x81, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x83};

  void read_uart_();
  void process_rx_buffer_();
  void handle_frame_(const uint8_t *frame);
  void handle_01_(const uint8_t *frame);
  void handle_81_(const uint8_t *frame);
  void handle_a0_(const uint8_t *frame);
  void handle_wake_();
  void handle_alive_timeout_();

  void send_ack_();
  void send_wake_();
  void build_wake_frame_(std::array<uint8_t, FRAME_LEN> &frame) const;
  void mark_master_alive_();
  void load_stored_setpoint_();
  void update_stored_setpoint_(uint8_t setpoint_x10);

  static uint8_t checksum_(const uint8_t *data, size_t len);
  static bool checksum_ok_(const uint8_t *frame);
  static std::string hex_(const uint8_t *data, size_t len);

  void publish_float_(sensor::Sensor *sensor, float value, float &last_value, float epsilon = 0.049f);
  void publish_bool_(binary_sensor::BinarySensor *sensor, bool value, bool &last_value, bool &has_last);
  void publish_text_(text_sensor::TextSensor *sensor, const std::string &value);
  void publish_derived_state_();

  void warn_unknown_frame_(const uint8_t *frame);
  void warn_unsupported_01_(const uint8_t *frame, const char *reason);
  void warn_unexpected_a0_(const uint8_t *frame, const char *reason);

  binary_sensor::BinarySensor *connectivity_binary_sensor_{nullptr};
  sensor::Sensor *pressure_sensor_{nullptr};
  sensor::Sensor *pressure_setpoint_sensor_{nullptr};
  sensor::Sensor *pressure_deviation_sensor_{nullptr};
  binary_sensor::BinarySensor *running_binary_sensor_{nullptr};
  binary_sensor::BinarySensor *saturated_binary_sensor_{nullptr};
  sensor::Sensor *regulator_output_sensor_{nullptr};
  sensor::Sensor *frequency_sensor_{nullptr};
  text_sensor::TextSensor *state_text_sensor_{nullptr};

  std::vector<uint8_t> rx_buffer_;

  ESPPreferenceObject setpoint_pref_;
  bool has_stored_setpoint_{false};
  uint8_t stored_setpoint_x10_{0};

  bool config_ok_seen_{false};
  bool follow_master_{false};
  uint32_t wake_start_ms_{0};
  uint32_t last_wake_ms_{0};
  uint32_t wake_quiet_until_ms_{0};
  uint32_t last_master_frame_ms_{0};

  uint8_t last_group_cmd_{0};
  bool last_tail_valid_{false};
  bool last_tail_zero_{true};
  float last_command_hz_{NAN};
  uint16_t last_regulator_output_raw_{0x00F0};
  float last_regulator_output_{24.0f};

  float last_pressure_pub_{NAN};
  float last_pressure_setpoint_pub_{NAN};
  float last_pressure_deviation_pub_{NAN};
  float last_regulator_output_pub_{NAN};
  float last_frequency_pub_{NAN};
  bool last_connectivity_pub_{false};
  bool has_last_connectivity_pub_{false};
  bool last_running_pub_{false};
  bool has_last_running_pub_{false};
  bool last_saturated_pub_{false};
  bool has_last_saturated_pub_{false};
  std::string last_state_pub_;

  uint32_t last_unknown_frame_warn_ms_{0};
  uint32_t last_unsupported_01_warn_ms_{0};
  uint32_t last_unexpected_a0_warn_ms_{0};
  uint32_t last_no_setpoint_warn_ms_{0};
};

}  // namespace ibo_ivr10
}  // namespace esphome
