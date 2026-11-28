#include "arcanum/audio/serial_frames.hpp"

#include <cstring>

#include "arcanum/net/crc32.hpp"
#include "arcanum/net/packet.hpp"

namespace arcanum::audio {
namespace {

constexpr std::uint8_t kMagicBytes[4] = {'A', 'R', 'C', 'N'};
constexpr std::size_t kCrcBytes = 4;
constexpr std::size_t kMaxLine = 512;

// Убирает ANSI-коды цвета (ESC [ ... m), которыми ESP-IDF раскрашивает логи.
std::string strip_ansi(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
      std::size_t j = i + 2;
      while (j < s.size() && s[j] != 'm') ++j;
      i = j;
      continue;
    }
    out.push_back(s[i]);
  }
  return out;
}

}  // namespace

SerialFrameParser::SerialFrameParser(PacketFn on_packet, TextFn on_text)
    : on_packet_(std::move(on_packet)), on_text_(std::move(on_text)) {}

void SerialFrameParser::text_byte(std::uint8_t b) {
  if (b == '\n' || line_.size() >= kMaxLine) {
    if (!line_.empty() && on_text_) on_text_(strip_ansi(line_));
    line_.clear();
    return;
  }
  if (b == '\r') return;
  line_.push_back(static_cast<char>(b));
}

void SerialFrameParser::feed(const std::uint8_t* data, std::size_t len) {
  buf_.insert(buf_.end(), data, data + len);
  const std::size_t n = buf_.size();
  std::size_t i = 0;
  while (i < n) {
    if (n - i < sizeof(kMagicBytes)) {
      // Хвост короче magic: ждём данных, только если он похож на начало magic.
      if (std::memcmp(&buf_[i], kMagicBytes, n - i) == 0) break;
      text_byte(buf_[i]);
      ++i;
      continue;
    }
    if (std::memcmp(&buf_[i], kMagicBytes, sizeof(kMagicBytes)) != 0) {
      text_byte(buf_[i]);
      ++i;
      continue;
    }
    if (n - i < sizeof(net::PacketHeader)) break;  // ждём весь заголовок

    net::PacketHeader h;
    std::memcpy(&h, &buf_[i], sizeof(h));
    const bool header_ok = h.protocol_version == net::kProtocolVersion && h.channel_count >= 1 &&
                           h.channel_count <= 8 && h.sample_count >= 1 && h.sample_count <= 2048;
    if (!header_ok) {
      ++bad_headers_;
      text_byte(buf_[i]);
      ++i;
      continue;
    }
    const std::size_t body = sizeof(h) + net::payload_bytes(h);
    if (n - i < body + kCrcBytes) break;  // ждём остаток кадра

    std::uint32_t crc = 0;
    std::memcpy(&crc, &buf_[i + body], kCrcBytes);
    if (net::crc32(&buf_[i], body) != crc) {
      ++crc_errors_;
      text_byte(buf_[i]);
      ++i;
      continue;
    }
    if (auto p = parse_packet(&buf_[i], body)) {
      ++packets_;
      if (on_packet_) on_packet_(*p);
    }
    i += body + kCrcBytes;
  }
  buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(i));
}

std::vector<std::uint8_t> encode_serial_frame(const AudioPacket& p) {
  const std::size_t body = sizeof(p.header) + p.samples.size() * sizeof(std::int16_t);
  std::vector<std::uint8_t> out(body + kCrcBytes);
  std::memcpy(out.data(), &p.header, sizeof(p.header));
  std::memcpy(out.data() + sizeof(p.header), p.samples.data(),
              p.samples.size() * sizeof(std::int16_t));
  const std::uint32_t crc = net::crc32(out.data(), body);
  std::memcpy(out.data() + body, &crc, kCrcBytes);
  return out;
}

bool looks_like_text(const std::string& line) {
  if (line.empty()) return false;
  std::size_t good = 0;
  std::size_t i = 0;
  while (i < line.size()) {
    const auto c = static_cast<unsigned char>(line[i]);
    std::size_t len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
    if (len == 0 || i + len > line.size()) {
      ++i;
      continue;
    }
    bool valid = true;
    for (std::size_t k = 1; k < len; ++k) {
      if ((static_cast<unsigned char>(line[i + k]) & 0xC0) != 0x80) valid = false;
    }
    if (valid && (len > 1 || c >= 0x20 || c == '\t')) good += len;
    i += valid ? len : 1;
  }
  return good * 10 >= line.size() * 9;  // >= 90% печатных символов
}

}  // namespace arcanum::audio
