#include "arcanum/ranging/range_client.hpp"

#include <chrono>
#include <cstring>
#include <stdexcept>

#include "arcanum/net/range_packet.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace arcanum::ranging {

RangeClient::RangeClient() {
#ifdef _WIN32
  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) throw std::runtime_error("WSAStartup failed");
#endif
  sock_ = static_cast<std::intptr_t>(socket(AF_INET, SOCK_DGRAM, 0));
}

RangeClient::~RangeClient() {
#ifdef _WIN32
  closesocket(static_cast<SOCKET>(sock_));
  WSACleanup();
#else
  close(static_cast<int>(sock_));
#endif
}

std::optional<RangeReply> RangeClient::measure(const std::string& ip, std::uint16_t port,
                                               std::uint8_t sensor_index, int timeout_ms) {
#ifdef _WIN32
  const SOCKET s = static_cast<SOCKET>(sock_);
#else
  const int s = static_cast<int>(sock_);
#endif
  sockaddr_in to = {};
  to.sin_family = AF_INET;
  to.sin_port = htons(port);
  if (inet_pton(AF_INET, ip.c_str(), &to.sin_addr) != 1) return std::nullopt;

  net::RangeCommand cmd = {};
  cmd.magic = net::kRangeMagic;
  cmd.version = net::kRangeProtocolVersion;
  cmd.type = net::kRangeCommandType;
  cmd.sensor_index = sensor_index;
  cmd.request_id = next_request_id_++;
  if (sendto(s, reinterpret_cast<const char*>(&cmd), sizeof(cmd), 0,
             reinterpret_cast<const sockaddr*>(&to), sizeof(to)) < 0) {
    return std::nullopt;
  }

  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (true) {
    const auto left = std::chrono::duration_cast<std::chrono::microseconds>(
                          deadline - std::chrono::steady_clock::now())
                          .count();
    if (left <= 0) return std::nullopt;

    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval tv{};
    tv.tv_sec = static_cast<long>(left / 1000000);
    tv.tv_usec = static_cast<long>(left % 1000000);
    if (select(static_cast<int>(s) + 1, &set, nullptr, nullptr, &tv) <= 0) return std::nullopt;

    net::RangeResult res;
    const int len = static_cast<int>(recv(s, reinterpret_cast<char*>(&res), sizeof(res), 0));
    // чужие и устаревшие ответы (другой request_id) пропускаем и ждём дальше
    if (len != static_cast<int>(sizeof(res)) || res.magic != net::kRangeMagic ||
        res.version != net::kRangeProtocolVersion || res.type != net::kRangeResultType ||
        res.request_id != cmd.request_id) {
      continue;
    }
    RangeReply r;
    r.unknown_sensor = (res.flags & net::kRangeFlagUnknownSensor) != 0;
    r.valid = (res.flags & net::kRangeFlagValid) != 0;
    r.echo_us = res.echo_us;
    r.distance_m = r.valid ? net::distance_m_from_echo_us(res.echo_us) : 0.0;
    r.node_uptime_ms = res.node_uptime_ms;
    return r;
  }
}

std::optional<double> NetworkRangeSource::measure(const config::SensorConfig& sensor) {
  const auto it = system_.nodes.find(sensor.node);
  if (it == system_.nodes.end()) return std::nullopt;
  const auto reply =
      client_.measure(it->second.ip, it->second.range_port, sensor.index, timeout_ms_);
  if (!reply || !reply->valid) return std::nullopt;
  return reply->distance_m;
}

}  // namespace arcanum::ranging
