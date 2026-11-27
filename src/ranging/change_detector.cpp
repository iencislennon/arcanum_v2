#include "arcanum/ranging/change_detector.hpp"

#include <cmath>

namespace arcanum::ranging {

std::vector<RangeChangedEvent> RangeChangeDetector::update(const RangeScan& scan) {
  std::vector<RangeChangedEvent> events;
  for (const auto& m : scan.measurements) {
    if (!m.valid) continue;
    State& st = states_[m.sensor_id];
    if (st.stable.empty()) {  // первое значение задаёт опору
      st.stable.push_back(m.distance_m);
      continue;
    }

    const double baseline = median({st.stable.begin(), st.stable.end()});
    if (std::abs(m.distance_m - baseline) > params_.threshold_m) {
      st.pending.push_back(m.distance_m);
      if (static_cast<int>(st.pending.size()) >= params_.confirm_count) {
        events.push_back({m.sensor_id, baseline, median(st.pending), m.timestamp_s});
        st.stable.assign(st.pending.begin(), st.pending.end());  // новая опора
        st.pending.clear();
      }
    } else {
      st.pending.clear();  // вернулось в норму: выброс не считается
      st.stable.push_back(m.distance_m);
      while (static_cast<int>(st.stable.size()) > params_.baseline_window) st.stable.pop_front();
    }
  }
  return events;
}

}  // namespace arcanum::ranging
