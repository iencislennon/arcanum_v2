#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace arcanum::config {

struct SensorConfig {
  std::string id;          // "U1"
  std::uint8_t index = 0;  // 1..6, совпадает с индексом в прошивке платы
  std::string node;        // "A", "B", "C" - управляющая ESP32
  double x = 0, y = 0, z = 0;  // метры, система координат комнаты
  double angle_deg = 0;    // направление луча в плоскости комнаты (0 = вдоль +X)
};

struct RoomConfig {
  double width_m = 0;
  double height_m = 0;
  std::vector<SensorConfig> sensors;
};

struct NodeEndpoint {
  std::string ip;
  std::uint16_t range_port = 5006;
};

struct RangingParams {
  int between_sensors_ms = 100;   // пауза между датчиками скана
  int sensor_timeout_ms = 80;     // сколько ждать ответ платы
  double change_threshold_m = 0.15;
  int change_confirm_count = 3;   // сколько сканов подряд подтверждают изменение
  int baseline_window = 5;        // сколько последних спокойных значений даёт опорную медиану
};

struct SystemConfig {
  std::map<std::string, NodeEndpoint> nodes;  // "A" -> адрес платы
  RangingParams ranging;
};

// Бросают std::runtime_error с понятным текстом (нет файла, битый JSON, нет обязательного поля).
RoomConfig load_room_config(const std::string& path);
SystemConfig load_system_config(const std::string& path);

}  // namespace arcanum::config
