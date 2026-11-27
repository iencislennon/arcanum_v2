// Протокол дальномеров (шаги 41-48). Компьютер шлёт RangeCommand на UDP-порт платы,
// плата отвечает RangeResult на адрес отправителя. Порядок байт little-endian.
// Расстояние считается одной формулой на обеих сторонах: distance = echo * 343 / 2.
#pragma once

#include <cstdint>

namespace arcanum {
namespace net {

constexpr std::uint32_t kRangeMagic = 0x52435241;  // байты 'A','R','C','R'
constexpr std::uint8_t kRangeProtocolVersion = 1;
constexpr std::uint8_t kRangeCommandType = 1;  // компьютер -> плата
constexpr std::uint8_t kRangeResultType = 2;   // плата -> компьютер

constexpr std::uint8_t kRangeFlagValid = 0x01;
constexpr std::uint8_t kRangeFlagUnknownSensor = 0x02;

#pragma pack(push, 1)
struct RangeCommand {
  std::uint32_t magic;       // kRangeMagic
  std::uint8_t version;      // kRangeProtocolVersion
  std::uint8_t type;         // kRangeCommandType
  std::uint8_t sensor_index; // 1..6 = U1..U6
  std::uint8_t reserved;
  std::uint32_t request_id;  // эхом возвращается в ответе
};

struct RangeResult {
  std::uint32_t magic;
  std::uint8_t version;
  std::uint8_t type;          // kRangeResultType
  std::uint8_t sensor_index;
  std::uint8_t flags;         // kRangeFlag*
  std::uint32_t request_id;
  std::uint32_t node_uptime_ms;  // время платы; часы плат с компьютером не синхронизированы
  std::uint32_t echo_us;         // длительность ECHO, 0 = эха не было (timeout)
};
#pragma pack(pop)

static_assert(sizeof(RangeCommand) == 12, "RangeCommand must be 12 bytes");
static_assert(sizeof(RangeResult) == 20, "RangeResult must be 20 bytes");

constexpr double kSpeedOfSoundMps = 343.0;
constexpr double kMinRangeM = 0.02;  // ближе HC-SR04 не видит
constexpr double kMaxRangeM = 4.0;   // дальше показания ненадёжны

constexpr double distance_m_from_echo_us(std::uint32_t echo_us) {
  return static_cast<double>(echo_us) * 1e-6 * kSpeedOfSoundMps / 2.0;
}

constexpr bool echo_us_in_range(std::uint32_t echo_us) {
  const double d = distance_m_from_echo_us(echo_us);
  return echo_us != 0 && d >= kMinRangeM && d <= kMaxRangeM;
}

}  // namespace net
}  // namespace arcanum
