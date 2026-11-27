#pragma once

#include <deque>
#include <map>
#include <string>
#include <vector>

#include "arcanum/ranging/range_types.hpp"

namespace arcanum::ranging {

// Шаг 50: событие range_changed, если дальность датчика ушла от опорной медианы
// больше порога и осталась там confirm_count сканов подряд.
// Одиночный выброс события не даёт; invalid-измерения игнорируются.
class RangeChangeDetector {
 public:
  struct Params {
    double threshold_m = 0.15;
    int confirm_count = 3;
    int baseline_window = 5;
  };

  explicit RangeChangeDetector(Params params) : params_(params) {}

  std::vector<RangeChangedEvent> update(const RangeScan& scan);

 private:
  struct State {
    std::deque<double> stable;    // последние «спокойные» значения -> опорная медиана
    std::vector<double> pending;  // значения вне порога, ждущие подтверждения
  };
  Params params_;
  std::map<std::string, State> states_;
};

}  // namespace arcanum::ranging
