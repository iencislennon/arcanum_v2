#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "arcanum/audio/udp_receiver.hpp"

namespace arcanum::audio {

// Кадр USB-Serial = PacketHeader (magic 'ARCN') + PCM16 + CRC-32 (little-endian) по
// заголовку и данным. Между кадрами идут обычные текстовые строки логов платы.
//
// Парсер ищет magic, проверяет заголовок и CRC; при любой ошибке сдвигается на 1 байт
// и продолжает поиск (ресинхронизация). Всё, что не кадр, отдаётся как текст по строкам.
class SerialFrameParser {
 public:
  using PacketFn = std::function<void(const AudioPacket&)>;
  using TextFn = std::function<void(const std::string&)>;

  SerialFrameParser(PacketFn on_packet, TextFn on_text);

  void feed(const std::uint8_t* data, std::size_t len);

  std::uint64_t packets() const { return packets_; }
  std::uint64_t crc_errors() const { return crc_errors_; }
  std::uint64_t bad_headers() const { return bad_headers_; }

 private:
  void text_byte(std::uint8_t b);

  PacketFn on_packet_;
  TextFn on_text_;
  std::vector<std::uint8_t> buf_;
  std::string line_;
  std::uint64_t packets_ = 0;
  std::uint64_t crc_errors_ = 0;
  std::uint64_t bad_headers_ = 0;
};

// Кадр в том виде, в каком его шлёт прошивка (для тестов и эмуляторов).
std::vector<std::uint8_t> encode_serial_frame(const AudioPacket& p);

// true, если строка похожа на текст лога, а не на мусор (например, вывод загрузчика,
// прочитанный не на той скорости).
bool looks_like_text(const std::string& line);

}  // namespace arcanum::audio
