#include "arcanum/audio/wav.hpp"

#include <cstring>
#include <fstream>

namespace arcanum::audio {
namespace {

template <typename T>
void put(std::ofstream& f, T v) {
  f.write(reinterpret_cast<const char*>(&v), sizeof(v));
}

template <typename T>
bool get(std::ifstream& f, T& v) {
  f.read(reinterpret_cast<char*>(&v), sizeof(v));
  return static_cast<bool>(f);
}

}  // namespace

bool write_wav_pcm16(const std::string& path, std::uint32_t sample_rate_hz, std::uint16_t channels,
                     std::span<const std::int16_t> interleaved) {
  if (channels == 0) return false;
  std::ofstream f(path, std::ios::binary);
  if (!f) return false;

  const std::uint32_t data_bytes = static_cast<std::uint32_t>(interleaved.size() * 2);
  const std::uint16_t block_align = static_cast<std::uint16_t>(channels * 2);

  f.write("RIFF", 4);
  put<std::uint32_t>(f, 36 + data_bytes);
  f.write("WAVEfmt ", 8);
  put<std::uint32_t>(f, 16);          // размер fmt
  put<std::uint16_t>(f, 1);           // PCM
  put<std::uint16_t>(f, channels);
  put<std::uint32_t>(f, sample_rate_hz);
  put<std::uint32_t>(f, sample_rate_hz * block_align);
  put<std::uint16_t>(f, block_align);
  put<std::uint16_t>(f, 16);          // бит на сэмпл
  f.write("data", 4);
  put<std::uint32_t>(f, data_bytes);
  f.write(reinterpret_cast<const char*>(interleaved.data()), data_bytes);
  return static_cast<bool>(f);
}

std::optional<WavData> read_wav_pcm16(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::nullopt;

  char tag[4];
  std::uint32_t riff_size = 0;
  if (!f.read(tag, 4) || std::memcmp(tag, "RIFF", 4) != 0) return std::nullopt;
  if (!get(f, riff_size)) return std::nullopt;
  if (!f.read(tag, 4) || std::memcmp(tag, "WAVE", 4) != 0) return std::nullopt;

  WavData out;
  bool have_fmt = false;
  while (f.read(tag, 4)) {
    std::uint32_t size = 0;
    if (!get(f, size)) return std::nullopt;
    if (std::memcmp(tag, "fmt ", 4) == 0) {
      std::uint16_t format = 0, channels = 0, block_align = 0, bits = 0;
      std::uint32_t rate = 0, byte_rate = 0;
      if (!get(f, format) || !get(f, channels) || !get(f, rate) || !get(f, byte_rate) ||
          !get(f, block_align) || !get(f, bits))
        return std::nullopt;
      if (format != 1 || bits != 16) return std::nullopt;
      f.seekg(static_cast<std::streamoff>(size) - 16, std::ios::cur);
      out.channels = channels;
      out.sample_rate_hz = rate;
      have_fmt = true;
    } else if (std::memcmp(tag, "data", 4) == 0) {
      if (!have_fmt) return std::nullopt;
      out.samples.resize(size / 2);
      f.read(reinterpret_cast<char*>(out.samples.data()), static_cast<std::streamsize>(size));
      if (!f) return std::nullopt;
      return out;
    } else {
      f.seekg(static_cast<std::streamoff>(size), std::ios::cur);
    }
  }
  return std::nullopt;
}

}  // namespace arcanum::audio
