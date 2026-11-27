// Формат UDP-пакета аудио (шаг 9). Один и тот же заголовок используют
// прошивка ESP32 и программа на компьютере. Порядок байт: little-endian
// (ESP32 и x86/ARM-компьютеры совпадают, преобразование не нужно).
#pragma once

#include <cstddef>
#include <cstdint>

namespace arcanum {
namespace net {

constexpr std::uint32_t kMagic = 0x4E435241;  // байты 'A','R','C','N'
constexpr std::uint8_t kProtocolVersion = 1;

#pragma pack(push, 1)
struct PacketHeader {
  std::uint32_t magic;               // kMagic
  std::uint8_t protocol_version;     // kProtocolVersion
  std::uint8_t node_id;              // 1=A, 2=B, 3=C
  std::uint8_t channel_count;        // 1 = M1, 2 = M1,M2 (чередование)
  std::uint8_t reserved0;
  std::uint32_t session_id;          // выдаёт компьютер (пока из конфигурации)
  std::uint32_t sequence;            // +1 на каждый пакет
  std::uint64_t first_sample_index;  // номер первого frame в пакете
  std::uint16_t sample_count;        // число frame (сэмплов на канал)
  std::uint16_t reserved1;
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 28, "PacketHeader must be 28 bytes");

// Сразу после заголовка идут PCM16: sample_count * channel_count значений int16.
constexpr std::size_t payload_bytes(const PacketHeader& h) {
  return static_cast<std::size_t>(h.sample_count) * h.channel_count * sizeof(std::int16_t);
}

}  // namespace net
}  // namespace arcanum
