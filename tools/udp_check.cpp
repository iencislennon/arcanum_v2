// Временная проверка шага 9: слушает UDP-порт и показывает, что нумерованные
// блоки от платы A приходят без пропусков. Полноценный UdpReceiver + WAV — шаг 10.
//
// Сборка (macOS/Linux):
//   g++ -std=c++17 -I include tools/udp_check.cpp -o udp_check
// Сборка (Windows, MSVC):
//   cl /EHsc /std:c++17 /I include tools\udp_check.cpp ws2_32.lib
// Запуск:  ./udp_check [порт]     (по умолчанию 5005)

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "arcanum/net/packet.hpp"

#ifdef _WIN32
#include <winsock2.h>
using socklen_t = int;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

int main(int argc, char** argv) {
  const int port = argc > 1 ? std::atoi(argv[1]) : 5005;

#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif

  const int sock = static_cast<int>(socket(AF_INET, SOCK_DGRAM, 0));
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(static_cast<std::uint16_t>(port));
  if (bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    std::fprintf(stderr, "Не удалось занять UDP-порт %d\n", port);
    return 1;
  }
  std::printf("Слушаю UDP :%d  (Ctrl+C для выхода)\n", port);

  using Clock = std::chrono::steady_clock;
  auto window_start = Clock::now();

  bool have_prev = false;
  std::uint32_t prev_seq = 0;
  std::uint64_t expected_index = 0;
  std::uint64_t packets = 0, lost = 0, bad = 0, index_jumps = 0;
  double sum_sq = 0.0;
  std::uint64_t sum_n = 0;

  static char buf[2048];
  while (true) {
    sockaddr_in from = {};
    socklen_t from_len = sizeof(from);
    const int len = static_cast<int>(recvfrom(sock, buf, sizeof(buf), 0,
                                              reinterpret_cast<sockaddr*>(&from), &from_len));
    if (len < static_cast<int>(sizeof(arcanum::net::PacketHeader))) {
      ++bad;
      continue;
    }
    arcanum::net::PacketHeader h;
    std::memcpy(&h, buf, sizeof(h));
    if (h.magic != arcanum::net::kMagic || h.protocol_version != arcanum::net::kProtocolVersion ||
        static_cast<std::size_t>(len) != sizeof(h) + arcanum::net::payload_bytes(h)) {
      ++bad;
      continue;
    }

    if (have_prev) {
      if (h.sequence > prev_seq + 1) lost += h.sequence - prev_seq - 1;
      if (h.first_sample_index != expected_index) ++index_jumps;
    }
    have_prev = true;
    prev_seq = h.sequence;
    expected_index = h.first_sample_index + h.sample_count;
    ++packets;

    const auto* pcm = reinterpret_cast<const std::int16_t*>(buf + sizeof(h));
    const std::size_t count = static_cast<std::size_t>(h.sample_count) * h.channel_count;
    for (std::size_t i = 0; i < count; ++i) {
      std::int16_t s;
      std::memcpy(&s, pcm + i, sizeof(s));
      sum_sq += static_cast<double>(s) * s;
    }
    sum_n += count;

    const auto now = Clock::now();
    if (now - window_start >= std::chrono::seconds(1)) {
      std::printf(
          "node=%u session=%u seq=%u idx=%llu | пакетов/с=%llu потеряно=%llu скачков_idx=%llu "
          "битых=%llu | rms=%.1f\n",
          h.node_id, h.session_id, h.sequence,
          static_cast<unsigned long long>(h.first_sample_index),
          static_cast<unsigned long long>(packets), static_cast<unsigned long long>(lost),
          static_cast<unsigned long long>(index_jumps), static_cast<unsigned long long>(bad),
          sum_n ? std::sqrt(sum_sq / static_cast<double>(sum_n)) : 0.0);
      std::fflush(stdout);
      packets = 0;
      sum_sq = 0.0;
      sum_n = 0;
      window_start = now;
    }
  }
}
