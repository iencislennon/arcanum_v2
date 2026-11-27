#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "arcanum/net/packet.hpp"

namespace arcanum::audio {

struct AudioPacket {
  net::PacketHeader header{};
  std::vector<std::int16_t> samples;  // sample_count * channel_count, interleaved
};

// Парсит и проверяет датаграмму. nullopt, если magic/версия/длина не совпали.
std::optional<AudioPacket> parse_packet(const std::uint8_t* data, std::size_t size);

// UDP-приёмник (кроссплатформенный: POSIX и Winsock).
class UdpReceiver {
 public:
  explicit UdpReceiver(std::uint16_t port);  // бросает std::runtime_error, если порт занят
  ~UdpReceiver();
  UdpReceiver(const UdpReceiver&) = delete;
  UdpReceiver& operator=(const UdpReceiver&) = delete;

  // Ждёт пакет до timeout_ms. nullopt: таймаут или невалидный пакет (он учтён в invalid_packets()).
  std::optional<AudioPacket> receive(int timeout_ms);

  std::uint64_t invalid_packets() const { return invalid_; }

 private:
  std::intptr_t sock_ = -1;
  std::uint64_t invalid_ = 0;
};

// Складывает пакеты одного потока на общую шкалу сэмплов.
// Пропуски заполняются нулями и записываются как data_gap, последующие данные не сдвигаются.
class StreamRecorder {
 public:
  struct Gap {
    std::uint64_t first_sample_index;
    std::uint64_t frame_count;
  };

  StreamRecorder(std::uint16_t channels, std::uint64_t target_frames);

  // false: пакет отвергнут (другой формат канала, дубликат или опоздавший).
  bool add(const AudioPacket& p);

  bool done() const { return frames_ >= target_frames_; }
  std::uint64_t frames() const { return frames_; }
  std::uint64_t packets() const { return packets_; }
  std::uint64_t rejected() const { return rejected_; }
  const std::vector<Gap>& gaps() const { return gaps_; }
  const std::vector<std::int16_t>& samples() const { return samples_; }

 private:
  std::uint16_t channels_;
  std::uint64_t target_frames_;
  std::uint64_t base_index_ = 0;
  std::uint64_t frames_ = 0;
  std::uint64_t packets_ = 0;
  std::uint64_t rejected_ = 0;
  bool started_ = false;
  std::vector<std::int16_t> samples_;
  std::vector<Gap> gaps_;
};

}  // namespace arcanum::audio
