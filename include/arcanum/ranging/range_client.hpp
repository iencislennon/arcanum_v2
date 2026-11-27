#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "arcanum/config/config.hpp"
#include "arcanum/ranging/range_scanner.hpp"

namespace arcanum::ranging {

struct RangeReply {
  bool valid = false;
  bool unknown_sensor = false;
  std::uint32_t echo_us = 0;
  double distance_m = 0.0;  // осмысленно только при valid
  std::uint32_t node_uptime_ms = 0;
};

// UDP-клиент: шлёт RangeCommand плате и ждёт RangeResult с тем же request_id.
class RangeClient {
 public:
  RangeClient();
  ~RangeClient();
  RangeClient(const RangeClient&) = delete;
  RangeClient& operator=(const RangeClient&) = delete;

  // nullopt: ответа нет за timeout_ms (плата выключена, не тот IP, брандмауэр).
  std::optional<RangeReply> measure(const std::string& ip, std::uint16_t port,
                                    std::uint8_t sensor_index, int timeout_ms);

 private:
  std::intptr_t sock_ = -1;
  std::uint32_t next_request_id_ = 1;
};

// IRangeSource поверх сети: находит плату датчика в system.json и опрашивает её.
class NetworkRangeSource : public IRangeSource {
 public:
  NetworkRangeSource(const config::SystemConfig& system, int timeout_ms)
      : system_(system), timeout_ms_(timeout_ms) {}

  std::optional<double> measure(const config::SensorConfig& sensor) override;

 private:
  const config::SystemConfig& system_;
  int timeout_ms_;
  RangeClient client_;
};

}  // namespace arcanum::ranging
