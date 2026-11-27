#pragma once

#include <string>
#include <utility>

#include "arcanum/config/config.hpp"
#include "arcanum/ranging/range_types.hpp"

namespace arcanum::ranging {

// Шаг 47: конец луча. ex = sx + d*cos(a), ey = sy + d*sin(a).
std::pair<double, double> range_endpoint(const config::SensorConfig& sensor, double distance_m);

// SVG-план комнаты: стены, датчики, лучи до измеренной точки. scan может быть nullptr.
// Ось Y рисуется вверх, как в системе координат комнаты.
std::string render_plan_svg(const config::RoomConfig& room, const RangeScan* scan);

bool write_plan_svg(const std::string& path, const config::RoomConfig& room, const RangeScan* scan);

}  // namespace arcanum::ranging
