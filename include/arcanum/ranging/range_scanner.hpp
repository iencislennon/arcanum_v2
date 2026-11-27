#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "arcanum/config/config.hpp"
#include "arcanum/ranging/range_types.hpp"

namespace arcanum::ranging {

// Источник одного измерения. nullopt = invalid (нет ответа или эха).
class IRangeSource {
 public:
  virtual ~IRangeSource() = default;
  virtual std::optional<double> measure(const config::SensorConfig& sensor) = 0;
};

class IClock {
 public:
  virtual ~IClock() = default;
  virtual double now_s() const = 0;  // секунды, монотонно
  virtual void sleep_ms(int ms) = 0;
};

// Реальные часы: секунды от создания объекта.
class SystemClock : public IClock {
 public:
  SystemClock();
  double now_s() const override;
  void sleep_ms(int ms) override;

 private:
  std::int64_t start_ns_;
};

// Шаг 48: строго последовательный скан. U1 -> результат -> пауза -> U2 -> ... -> U6.
// Параллельных измерений нет, поэтому датчики не слышат друг друга.
class RangeScanner {
 public:
  RangeScanner(std::vector<config::SensorConfig> sensors, IRangeSource& source, IClock& clock,
               int between_sensors_ms);

  RangeScan scan(std::uint64_t scan_id);

 private:
  std::vector<config::SensorConfig> sensors_;
  IRangeSource& source_;
  IClock& clock_;
  int between_sensors_ms_;
};

}  // namespace arcanum::ranging
