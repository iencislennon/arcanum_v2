#pragma once

#include <cstddef>
#include <cstdint>

namespace arcanum {
namespace transport {

// Готовит канал передачи на компьютер (выбор в menuconfig -> Arcanum):
//   Serial: драйвер UART0 и перенаправление логов, чтобы текст и бинарные кадры
//           не перемешивались внутри одной записи;
//   Wi-Fi:  подключение к сети, UDP-сокет, сервис дальномеров.
void init();

const char* name();

// Отправляет один аудиопакет (заголовок + PCM16) целиком. Serial добавляет CRC-32.
bool send(const void* packet, std::size_t len);

std::uint32_t errors();

}  // namespace transport
}  // namespace arcanum
