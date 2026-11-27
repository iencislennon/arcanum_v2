#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace arcanum::audio {

struct WavData {
  std::uint32_t sample_rate_hz = 0;
  std::uint16_t channels = 0;
  std::vector<std::int16_t> samples;  // interleaved: ch0, ch1, ch0, ch1, ...
  std::size_t frames() const { return channels ? samples.size() / channels : 0; }
};

// PCM16 WAV (little-endian хост). true при успехе.
bool write_wav_pcm16(const std::string& path, std::uint32_t sample_rate_hz, std::uint16_t channels,
                     std::span<const std::int16_t> interleaved);

std::optional<WavData> read_wav_pcm16(const std::string& path);

}  // namespace arcanum::audio
