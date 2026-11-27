#include "arcanum/ranging/plan_svg.hpp"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <sstream>

namespace arcanum::ranging {
namespace {

constexpr double kPxPerM = 120.0;
constexpr double kMargin = 50.0;

std::string num(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.1f", v);
  return buf;
}

}  // namespace

std::pair<double, double> range_endpoint(const config::SensorConfig& sensor, double distance_m) {
  const double a = sensor.angle_deg * std::numbers::pi / 180.0;
  return {sensor.x + distance_m * std::cos(a), sensor.y + distance_m * std::sin(a)};
}

std::string render_plan_svg(const config::RoomConfig& room, const RangeScan* scan) {
  const double w = room.width_m * kPxPerM, h = room.height_m * kPxPerM;
  const auto px = [&](double x_m) { return kMargin + x_m * kPxPerM; };
  const auto py = [&](double y_m) { return kMargin + h - y_m * kPxPerM; };  // Y вверх

  std::ostringstream s;
  s << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << num(w + 2 * kMargin) << "\" height=\""
    << num(h + 2 * kMargin) << "\" font-family=\"sans-serif\" font-size=\"12\">\n";
  s << "<rect width=\"100%\" height=\"100%\" fill=\"#fafafa\"/>\n";
  s << "<rect x=\"" << num(kMargin) << "\" y=\"" << num(kMargin) << "\" width=\"" << num(w)
    << "\" height=\"" << num(h) << "\" fill=\"none\" stroke=\"#444\" stroke-width=\"2\"/>\n";

  for (const auto& sensor : room.sensors) {
    const RangeMeasurement* m = nullptr;
    if (scan) {
      for (const auto& cand : scan->measurements) {
        if (cand.sensor_id == sensor.id) m = &cand;
      }
    }
    if (m && m->valid) {
      const auto [ex, ey] = range_endpoint(sensor, m->distance_m);
      s << "<line x1=\"" << num(px(sensor.x)) << "\" y1=\"" << num(py(sensor.y)) << "\" x2=\""
        << num(px(ex)) << "\" y2=\"" << num(py(ey)) << "\" stroke=\"#1a7f64\" stroke-width=\"2\"/>\n";
      s << "<circle cx=\"" << num(px(ex)) << "\" cy=\"" << num(py(ey))
        << "\" r=\"5\" fill=\"#1a7f64\"/>\n";
      char label[32];
      std::snprintf(label, sizeof(label), "%.2f m", m->distance_m);
      s << "<text x=\"" << num(px(ex) + 8) << "\" y=\"" << num(py(ey) - 6) << "\" fill=\"#1a7f64\">"
        << label << "</text>\n";
    } else if (m) {  // invalid: короткий пунктир вдоль луча
      const auto [ex, ey] = range_endpoint(sensor, 0.3);
      s << "<line x1=\"" << num(px(sensor.x)) << "\" y1=\"" << num(py(sensor.y)) << "\" x2=\""
        << num(px(ex)) << "\" y2=\"" << num(py(ey))
        << "\" stroke=\"#b33\" stroke-width=\"2\" stroke-dasharray=\"4 3\"/>\n";
    }
    s << "<circle cx=\"" << num(px(sensor.x)) << "\" cy=\"" << num(py(sensor.y))
      << "\" r=\"6\" fill=\"#222\"/>\n";
    s << "<text x=\"" << num(px(sensor.x) + 9) << "\" y=\"" << num(py(sensor.y) + 4) << "\">"
      << sensor.id << "</text>\n";
  }
  s << "</svg>\n";
  return s.str();
}

bool write_plan_svg(const std::string& path, const config::RoomConfig& room, const RangeScan* scan) {
  const auto parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent);
  std::ofstream f(path);
  f << render_plan_svg(room, scan);
  return static_cast<bool>(f);
}

}  // namespace arcanum::ranging
