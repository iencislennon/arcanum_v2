#include "arcanum/config/config.hpp"

#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace arcanum::config {
namespace {

nlohmann::json read_json(const std::string& path) {
  std::ifstream f(path);
  if (!f) throw std::runtime_error("не удалось открыть " + path);
  try {
    return nlohmann::json::parse(f);
  } catch (const nlohmann::json::exception& e) {
    throw std::runtime_error(path + ": некорректный JSON: " + e.what());
  }
}

}  // namespace

RoomConfig load_room_config(const std::string& path) {
  const auto j = read_json(path);
  RoomConfig room;
  try {
    room.width_m = j.value("width_m", 0.0);
    room.height_m = j.value("height_m", 0.0);
    for (const auto& s : j.value("range_sensors", nlohmann::json::array())) {
      SensorConfig c;
      c.id = s.at("id").get<std::string>();
      c.index = s.at("sensor_index").get<std::uint8_t>();
      c.node = s.at("node").get<std::string>();
      const auto& p = s.at("position");
      if (!p.is_array() || p.size() != 3) throw std::runtime_error("position должен быть [x, y, z]");
      c.x = p[0].get<double>();
      c.y = p[1].get<double>();
      c.z = p[2].get<double>();
      c.angle_deg = s.at("angle_deg").get<double>();
      room.sensors.push_back(c);
    }
  } catch (const nlohmann::json::exception& e) {
    throw std::runtime_error(path + ": " + e.what());
  }
  return room;
}

SystemConfig load_system_config(const std::string& path) {
  const auto j = read_json(path);
  SystemConfig sys;
  try {
    if (j.contains("nodes")) {
      for (const auto& [name, n] : j.at("nodes").items()) {
        NodeEndpoint e;
        e.ip = n.at("ip").get<std::string>();
        e.range_port = n.value("range_port", std::uint16_t{5006});
        sys.nodes[name] = e;
      }
    }
    if (j.contains("ranging")) {
      const auto& r = j.at("ranging");
      sys.ranging.between_sensors_ms = r.value("between_sensors_ms", sys.ranging.between_sensors_ms);
      sys.ranging.sensor_timeout_ms = r.value("sensor_timeout_ms", sys.ranging.sensor_timeout_ms);
      sys.ranging.change_threshold_m = r.value("change_threshold_m", sys.ranging.change_threshold_m);
      sys.ranging.change_confirm_count =
          r.value("change_confirm_count", sys.ranging.change_confirm_count);
      sys.ranging.baseline_window = r.value("baseline_window", sys.ranging.baseline_window);
    }
  } catch (const nlohmann::json::exception& e) {
    throw std::runtime_error(path + ": " + e.what());
  }
  return sys;
}

}  // namespace arcanum::config
