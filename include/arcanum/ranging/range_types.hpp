#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace arcanum::ranging {

struct RangeMeasurement {
  std::string sensor_id;     // "U1".."U6"
  double timestamp_s = 0.0;  // время компьютера, секунды от старта программы
  double distance_m = 0.0;   // при valid=false равно 0 и не используется
  bool valid = false;
};

struct RangeScan {
  std::uint64_t scan_id = 0;
  double started_at = 0.0;
  double finished_at = 0.0;
  std::vector<RangeMeasurement> measurements;
};

struct RangeChangedEvent {
  std::string sensor_id;
  double old_distance_m = 0.0;
  double new_distance_m = 0.0;
  double timestamp_s = 0.0;
};

// Медиана (для чётного числа - среднее двух центральных). Пустой вектор -> 0.
inline double median(std::vector<double> v) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

}  // namespace arcanum::ranging
