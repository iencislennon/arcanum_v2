#include "arcanum/ranging/scan_io.hpp"

#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

namespace arcanum::ranging {
namespace {

nlohmann::json measurement_body(const RangeMeasurement& m) {
  return {{"sensor_id", m.sensor_id},
          {"timestamp", m.timestamp_s},
          {"distance_m", m.distance_m},
          {"valid", m.valid}};
}

void ensure_parent_dir(const std::string& path) {
  const auto parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent);
}

}  // namespace

std::string measurement_to_json_line(const RangeMeasurement& m) {
  auto j = measurement_body(m);
  j["type"] = "range_measurement";
  return j.dump();
}

std::string scan_to_json_line(const RangeScan& scan) {
  nlohmann::json ms = nlohmann::json::array();
  for (const auto& m : scan.measurements) ms.push_back(measurement_body(m));
  nlohmann::json j = {{"type", "range_scan"},
                      {"scan_id", scan.scan_id},
                      {"started_at", scan.started_at},
                      {"finished_at", scan.finished_at},
                      {"measurements", ms}};
  return j.dump();
}

std::optional<RangeScan> scan_from_json_line(const std::string& line) {
  try {
    const auto j = nlohmann::json::parse(line);
    RangeScan s;
    s.scan_id = j.at("scan_id").get<std::uint64_t>();
    s.started_at = j.at("started_at").get<double>();
    s.finished_at = j.at("finished_at").get<double>();
    for (const auto& m : j.at("measurements")) {
      RangeMeasurement r;
      r.sensor_id = m.at("sensor_id").get<std::string>();
      r.timestamp_s = m.at("timestamp").get<double>();
      r.distance_m = m.at("distance_m").get<double>();
      r.valid = m.at("valid").get<bool>();
      s.measurements.push_back(r);
    }
    return s;
  } catch (const nlohmann::json::exception&) {
    return std::nullopt;
  }
}

ScanHistory::ScanHistory(std::string path) : path_(std::move(path)) {
  if (!path_.empty()) ensure_parent_dir(path_);
}

void ScanHistory::add(const RangeScan& scan) {
  scans_.push_back(scan);
  if (path_.empty()) return;
  std::ofstream f(path_, std::ios::app);
  f << scan_to_json_line(scan) << '\n';
}

std::vector<RangeScan> ScanHistory::load(const std::string& path) {
  std::vector<RangeScan> out;
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty()) continue;
    if (auto s = scan_from_json_line(line)) out.push_back(std::move(*s));
  }
  return out;
}

void append_measurement(const std::string& path, const RangeMeasurement& m) {
  ensure_parent_dir(path);
  std::ofstream f(path, std::ios::app);
  f << measurement_to_json_line(m) << '\n';
}

}  // namespace arcanum::ranging
