// CRC-32 (IEEE 802.3, как в zip/PNG). Один и тот же код на ESP32 и на компьютере,
// чтобы кадры Serial проверялись одинаково. Побитовая версия без таблицы:
// ~66 КБ/с стерео-потока для ESP32 на 240 МГц это доли процента CPU.
#pragma once

#include <cstddef>
#include <cstdint>

namespace arcanum {
namespace net {

inline std::uint32_t crc32(const void* data, std::size_t len, std::uint32_t crc = 0) {
  const auto* p = static_cast<const std::uint8_t*>(data);
  crc = ~crc;
  for (std::size_t i = 0; i < len; ++i) {
    crc ^= p[i];
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

}  // namespace net
}  // namespace arcanum
