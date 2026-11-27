#include "arcanum/audio/udp_receiver.hpp"

#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace arcanum::audio {

std::optional<AudioPacket> parse_packet(const std::uint8_t* data, std::size_t size) {
  if (size < sizeof(net::PacketHeader)) return std::nullopt;
  AudioPacket p;
  std::memcpy(&p.header, data, sizeof(p.header));
  const auto& h = p.header;
  if (h.magic != net::kMagic || h.protocol_version != net::kProtocolVersion ||
      h.channel_count == 0 || h.sample_count == 0)
    return std::nullopt;
  if (size != sizeof(h) + net::payload_bytes(h)) return std::nullopt;

  p.samples.resize(static_cast<std::size_t>(h.sample_count) * h.channel_count);
  std::memcpy(p.samples.data(), data + sizeof(h), net::payload_bytes(h));
  return p;
}

UdpReceiver::UdpReceiver(std::uint16_t port) {
#ifdef _WIN32
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) throw std::runtime_error("WSAStartup failed");
#endif
  const auto s = socket(AF_INET, SOCK_DGRAM, 0);
  sock_ = static_cast<std::intptr_t>(s);

  int rcvbuf = 1 << 20;  // запас на случай, если программа не успевает читать
  setsockopt(s, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&rcvbuf), sizeof(rcvbuf));

  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(port);
  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    throw std::runtime_error("cannot bind UDP port " + std::to_string(port));
  }
}

UdpReceiver::~UdpReceiver() {
#ifdef _WIN32
  closesocket(static_cast<SOCKET>(sock_));
  WSACleanup();
#else
  close(static_cast<int>(sock_));
#endif
}

std::optional<AudioPacket> UdpReceiver::receive(int timeout_ms) {
#ifdef _WIN32
  const SOCKET s = static_cast<SOCKET>(sock_);
#else
  const int s = static_cast<int>(sock_);
#endif
  fd_set set;
  FD_ZERO(&set);
  FD_SET(s, &set);
  timeval tv{};
  tv.tv_sec = timeout_ms / 1000;
  tv.tv_usec = (timeout_ms % 1000) * 1000;
  if (select(static_cast<int>(s) + 1, &set, nullptr, nullptr, &tv) <= 0) return std::nullopt;

  std::uint8_t buf[2048];
  const int len = static_cast<int>(recvfrom(s, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                                            nullptr, nullptr));
  if (len <= 0) return std::nullopt;
  auto p = parse_packet(buf, static_cast<std::size_t>(len));
  if (!p) ++invalid_;
  return p;
}

StreamRecorder::StreamRecorder(std::uint16_t channels, std::uint64_t target_frames)
    : channels_(channels), target_frames_(target_frames) {
  samples_.reserve(static_cast<std::size_t>(target_frames) * channels);
}

bool StreamRecorder::add(const AudioPacket& p) {
  if (p.header.channel_count != channels_) {
    ++rejected_;
    return false;
  }
  const std::uint64_t idx = p.header.first_sample_index;
  if (!started_) {
    started_ = true;
    base_index_ = idx;  // WAV начинается с первого принятого пакета
  }
  if (idx < base_index_) {
    ++rejected_;
    return false;
  }
  const std::uint64_t rel = idx - base_index_;
  if (rel < frames_) {  // дубликат или опоздавший пакет: место уже занято
    ++rejected_;
    return false;
  }
  if (rel > frames_) {  // пропуск: нули + запись о разрыве
    gaps_.push_back({base_index_ + frames_, rel - frames_});
    samples_.insert(samples_.end(), static_cast<std::size_t>(rel - frames_) * channels_, 0);
    frames_ = rel;
  }
  samples_.insert(samples_.end(), p.samples.begin(), p.samples.end());
  frames_ += p.header.sample_count;
  ++packets_;
  return true;
}

}  // namespace arcanum::audio
