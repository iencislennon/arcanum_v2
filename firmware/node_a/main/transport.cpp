#include "transport.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "arcanum/net/crc32.hpp"
#include "esp_log.h"
#include "sdkconfig.h"

#if CONFIG_ARCANUM_TRANSPORT_SERIAL
#include "driver/uart.h"
#else
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "ranging.hpp"
#include "wifi.hpp"
#endif

namespace arcanum {
namespace transport {
namespace {

constexpr char kTag[] = "arcanum-tx";
std::uint32_t g_errors = 0;

#if CONFIG_ARCANUM_TRANSPORT_SERIAL

constexpr uart_port_t kUart = UART_NUM_0;
constexpr std::size_t kMaxFrame = 28 + 256 * 2 * 2 + 4;  // заголовок + стерео PCM16 + CRC

// Логи идут через тот же драйвер UART, что и кадры: каждая строка и каждый кадр
// пишутся одним вызовом uart_write_bytes, поэтому не разрываются друг другом.
int log_vprintf(const char* fmt, va_list args) {
  char line[256];
  int n = std::vsnprintf(line, sizeof(line), fmt, args);
  if (n < 0) return n;
  if (n >= static_cast<int>(sizeof(line))) n = sizeof(line) - 1;
  uart_write_bytes(kUart, line, static_cast<std::size_t>(n));
  return n;
}

#else

int g_sock = -1;
sockaddr_in g_dest = {};

#endif

}  // namespace

void init() {
#if CONFIG_ARCANUM_TRANSPORT_SERIAL
  // Большой буфер передачи: если компьютер кратко не читает порт, звук не теряется.
  ESP_LOGI(kTag, "Переключаю порт на %d бод для звука. Дальше смотрите вывод через arcanum_serial.",
           CONFIG_ARCANUM_SERIAL_BAUD);
  ESP_ERROR_CHECK(uart_driver_install(kUart, 1024, 32 * 1024, 0, nullptr, 0));
  uart_wait_tx_done(kUart, pdMS_TO_TICKS(100));  // дописать текст на старой скорости
  ESP_ERROR_CHECK(uart_set_baudrate(kUart, CONFIG_ARCANUM_SERIAL_BAUD));
  esp_log_set_vprintf(&log_vprintf);
  ESP_LOGI(kTag, "Передача звука: USB-Serial, %d бод", CONFIG_ARCANUM_SERIAL_BAUD);
#else
  if (arcanum::wifi_connect_blocking(20000)) {
    g_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    g_dest.sin_family = AF_INET;
    g_dest.sin_port = htons(CONFIG_ARCANUM_HOST_PORT);
    inet_pton(AF_INET, CONFIG_ARCANUM_HOST_IP, &g_dest.sin_addr);
    ESP_LOGI(kTag, "Стрим на %s:%d", CONFIG_ARCANUM_HOST_IP, CONFIG_ARCANUM_HOST_PORT);
    arcanum::ranging::start_service();
  } else {
    ESP_LOGE(kTag, "Нет Wi-Fi: проверьте idf.py menuconfig -> Arcanum. Работаю без стрима.");
  }
#endif
}

const char* name() {
#if CONFIG_ARCANUM_TRANSPORT_SERIAL
  return "serial";
#else
  return "wifi";
#endif
}

bool send(const void* packet, std::size_t len) {
#if CONFIG_ARCANUM_TRANSPORT_SERIAL
  static std::uint8_t frame[kMaxFrame];
  if (len + 4 > sizeof(frame)) {
    ++g_errors;
    return false;
  }
  std::memcpy(frame, packet, len);
  const std::uint32_t crc = net::crc32(packet, len);
  std::memcpy(frame + len, &crc, sizeof(crc));
  if (uart_write_bytes(kUart, frame, len + 4) != static_cast<int>(len + 4)) {
    ++g_errors;
    return false;
  }
  return true;
#else
  if (g_sock < 0) return false;
  if (sendto(g_sock, packet, len, 0, reinterpret_cast<const sockaddr*>(&g_dest), sizeof(g_dest)) < 0) {
    ++g_errors;
    return false;
  }
  return true;
#endif
}

std::uint32_t errors() { return g_errors; }

}  // namespace transport
}  // namespace arcanum
