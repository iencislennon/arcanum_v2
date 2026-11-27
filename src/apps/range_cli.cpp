// Дальномеры с компьютера (шаги 41-50).
//
//   range_cli ping <U1|1> [count=20]     один датчик, count замеров + медиана (шаги 41-43, 45)
//   range_cli scan [scans=1] [pause_s=1] последовательные сканы U1..U6, история, range_changed, SVG
//
// Опции: --room config/room.json --system config/system.json --out recordings

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

#include "arcanum/config/config.hpp"
#include "arcanum/ranging/change_detector.hpp"
#include "arcanum/ranging/plan_svg.hpp"
#include "arcanum/ranging/range_client.hpp"
#include "arcanum/ranging/range_scanner.hpp"
#include "arcanum/ranging/scan_io.hpp"

using namespace arcanum;

namespace {

struct Args {
  std::vector<std::string> positional;
  std::string room = "config/room.json";
  std::string system = "config/system.json";
  std::string out = "recordings";
};

Args parse_args(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    const std::string s = argv[i];
    if (s == "--room" && i + 1 < argc) a.room = argv[++i];
    else if (s == "--system" && i + 1 < argc) a.system = argv[++i];
    else if (s == "--out" && i + 1 < argc) a.out = argv[++i];
    else a.positional.push_back(s);
  }
  return a;
}

const config::SensorConfig* find_sensor(const config::RoomConfig& room, const std::string& key) {
  for (const auto& s : room.sensors) {
    if (s.id == key || std::to_string(s.index) == key) return &s;
  }
  return nullptr;
}

int usage() {
  std::fprintf(stderr,
               "Использование:\n"
               "  range_cli ping <U1|1> [count=20]\n"
               "  range_cli scan [scans=1] [pause_s=1]\n"
               "Опции: --room <room.json> --system <system.json> --out <папка>\n");
  return 1;
}

int cmd_ping(const Args& a, const config::RoomConfig& room, const config::SystemConfig& sys) {
  if (a.positional.size() < 2) return usage();
  const auto* sensor = find_sensor(room, a.positional[1]);
  if (!sensor) {
    std::fprintf(stderr, "Датчик %s не найден в %s\n", a.positional[1].c_str(), a.room.c_str());
    return 1;
  }
  const int count = a.positional.size() > 2 ? std::atoi(a.positional[2].c_str()) : 20;

  ranging::NetworkRangeSource source(sys, sys.ranging.sensor_timeout_ms);
  ranging::SystemClock clock;
  std::vector<double> valid_values;
  for (int i = 1; i <= count; ++i) {
    const auto d = source.measure(*sensor);
    ranging::RangeMeasurement m{sensor->id, clock.now_s(), d.value_or(0.0), d.has_value()};
    ranging::append_measurement(a.out + "/range_measurements.jsonl", m);
    if (d) {
      valid_values.push_back(*d);
      std::printf("#%2d %s %.3f m\n", i, sensor->id.c_str(), *d);
    } else {
      std::printf("#%2d %s invalid\n", i, sensor->id.c_str());
    }
    clock.sleep_ms(std::max(60, sys.ranging.between_sensors_ms));  // HC-SR04: не чаще раза в 60 мс
  }
  if (valid_values.empty()) {
    std::printf("Итог %s: ни одного валидного замера из %d\n", sensor->id.c_str(), count);
    return 2;
  }
  const auto [mn, mx] = std::minmax_element(valid_values.begin(), valid_values.end());
  std::printf("Итог %s: медиана %.3f m, min %.3f, max %.3f, валидных %zu из %d\n",
              sensor->id.c_str(), ranging::median(valid_values), *mn, *mx, valid_values.size(),
              count);
  return 0;
}

int cmd_scan(const Args& a, const config::RoomConfig& room, const config::SystemConfig& sys) {
  const int scans = a.positional.size() > 1 ? std::atoi(a.positional[1].c_str()) : 1;
  const double pause_s = a.positional.size() > 2 ? std::atof(a.positional[2].c_str()) : 1.0;
  if (room.sensors.empty()) {
    std::fprintf(stderr, "В %s нет range_sensors\n", a.room.c_str());
    return 1;
  }

  ranging::NetworkRangeSource source(sys, sys.ranging.sensor_timeout_ms);
  ranging::SystemClock clock;
  ranging::RangeScanner scanner(room.sensors, source, clock, sys.ranging.between_sensors_ms);
  ranging::ScanHistory history(a.out + "/range_scans.jsonl");
  ranging::RangeChangeDetector detector({sys.ranging.change_threshold_m,
                                         sys.ranging.change_confirm_count,
                                         sys.ranging.baseline_window});

  for (int i = 0; i < scans; ++i) {
    const auto scan = scanner.scan(history.scans().size() + 1);
    history.add(scan);
    for (const auto& m : scan.measurements) ranging::append_measurement(a.out + "/range_measurements.jsonl", m);

    std::printf("scan %llu (%.2f с):", static_cast<unsigned long long>(scan.scan_id),
                scan.finished_at - scan.started_at);
    for (const auto& m : scan.measurements) {
      if (m.valid) std::printf("  %s=%.2f", m.sensor_id.c_str(), m.distance_m);
      else std::printf("  %s=invalid", m.sensor_id.c_str());
    }
    std::printf("\n");

    for (const auto& e : detector.update(scan)) {
      std::printf("  >>> range_changed %s: %.2f -> %.2f m (t=%.1f с)\n", e.sensor_id.c_str(),
                  e.old_distance_m, e.new_distance_m, e.timestamp_s);
    }
    ranging::write_plan_svg(a.out + "/range_plan.svg", room, &scan);
    if (i + 1 < scans) clock.sleep_ms(static_cast<int>(pause_s * 1000));
  }
  std::printf("История: %s/range_scans.jsonl, план: %s/range_plan.svg\n", a.out.c_str(), a.out.c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const Args a = parse_args(argc, argv);
  if (a.positional.empty()) return usage();
  try {
    const auto room = config::load_room_config(a.room);
    const auto sys = config::load_system_config(a.system);
    if (a.positional[0] == "ping") return cmd_ping(a, room, sys);
    if (a.positional[0] == "scan") return cmd_scan(a, room, sys);
    return usage();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "Ошибка: %s\n", e.what());
    return 1;
  }
}
