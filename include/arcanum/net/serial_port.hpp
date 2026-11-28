#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace arcanum::net {

// Последовательный порт для приёма потока с ESP32 по USB (macOS, Linux, Windows).
// Линии DTR/RTS после открытия опускаются: на платах ESP32 они управляют сбросом и BOOT.
class SerialPort {
 public:
  SerialPort(const std::string& path, int baud);  // бросает std::runtime_error
  ~SerialPort();
  SerialPort(const SerialPort&) = delete;
  SerialPort& operator=(const SerialPort&) = delete;

  // Ждёт данные до timeout_ms. Возвращает число прочитанных байт (0 = таймаут).
  std::size_t read(std::uint8_t* buf, std::size_t max, int timeout_ms);

  // Перезагрузить плату ESP32 (импульс на EN через линию RTS), как кнопка RST.
  void reset_board();

 private:
  std::intptr_t handle_ = -1;
};

// Похожие на ESP32 порты: /dev/cu.usbserial*, /dev/ttyUSB*, ... (на Windows список COM-портов).
std::vector<std::string> list_serial_ports();

}  // namespace arcanum::net
