#pragma once

#include <optional>
#include <string>
#include <vector>

#include "arcanum/ranging/range_types.hpp"

namespace arcanum::ranging {

// Шаг 43: {"type":"range_measurement","sensor_id":"U1","timestamp":..,"distance_m":..,"valid":..}
std::string measurement_to_json_line(const RangeMeasurement& m);

// Шаг 49: одна строка JSONL на скан целиком.
std::string scan_to_json_line(const RangeScan& scan);
std::optional<RangeScan> scan_from_json_line(const std::string& line);

// История сканов: все сканы хранятся в памяти и дописываются в JSONL-файл.
// Новый скан не затирает предыдущие.
class ScanHistory {
 public:
  // path пустой: только память. Иначе файл создаётся/дописывается.
  explicit ScanHistory(std::string path = "");

  void add(const RangeScan& scan);
  const std::vector<RangeScan>& scans() const { return scans_; }

  // Читает файл JSONL; битые строки пропускает.
  static std::vector<RangeScan> load(const std::string& path);

 private:
  std::string path_;
  std::vector<RangeScan> scans_;
};

// Дописывает измерение строкой JSONL (шаг 43).
void append_measurement(const std::string& path, const RangeMeasurement& m);

}  // namespace arcanum::ranging
