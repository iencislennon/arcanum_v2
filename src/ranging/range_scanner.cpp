#include "arcanum/ranging/range_scanner.hpp"

#include <chrono>
#include <thread>

namespace arcanum::ranging {

namespace {
std::int64_t steady_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

SystemClock::SystemClock() : start_ns_(steady_ns()) {}

double SystemClock::now_s() const { return static_cast<double>(steady_ns() - start_ns_) * 1e-9; }

void SystemClock::sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

RangeScanner::RangeScanner(std::vector<config::SensorConfig> sensors, IRangeSource& source,
                           IClock& clock, int between_sensors_ms)
    : sensors_(std::move(sensors)),
      source_(source),
      clock_(clock),
      between_sensors_ms_(between_sensors_ms) {}

RangeScan RangeScanner::scan(std::uint64_t scan_id) {
  RangeScan s;
  s.scan_id = scan_id;
  s.started_at = clock_.now_s();
  for (std::size_t i = 0; i < sensors_.size(); ++i) {
    const auto d = source_.measure(sensors_[i]);  // ждём результат, только потом следующий
    RangeMeasurement m;
    m.sensor_id = sensors_[i].id;
    m.timestamp_s = clock_.now_s();
    m.valid = d.has_value();
    m.distance_m = d.value_or(0.0);
    s.measurements.push_back(m);
    if (i + 1 < sensors_.size()) clock_.sleep_ms(between_sensors_ms_);
  }
  s.finished_at = clock_.now_s();
  return s;
}

}  // namespace arcanum::ranging
