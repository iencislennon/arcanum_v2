#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>

#include "arcanum/config/config.hpp"
#include "arcanum/net/range_packet.hpp"
#include "arcanum/ranging/change_detector.hpp"
#include "arcanum/ranging/plan_svg.hpp"
#include "arcanum/ranging/range_client.hpp"
#include "arcanum/ranging/range_scanner.hpp"
#include "arcanum/ranging/scan_io.hpp"

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace arcanum;
using namespace arcanum::ranging;

namespace {

RangeScan make_scan(std::uint64_t id, double t, std::vector<std::pair<std::string, double>> vals) {
  RangeScan s;
  s.scan_id = id;
  s.started_at = t;
  s.finished_at = t + 0.5;
  for (const auto& [name, d] : vals) s.measurements.push_back({name, t, d > 0 ? d : 0.0, d > 0});
  return s;
}

std::vector<config::SensorConfig> six_sensors() {
  std::vector<config::SensorConfig> v;
  for (int i = 1; i <= 6; ++i) {
    config::SensorConfig c;
    c.id = "U" + std::to_string(i);
    c.index = static_cast<std::uint8_t>(i);
    c.node = "A";
    v.push_back(c);
  }
  return v;
}

struct FakeClock : IClock {
  double t = 100.0;
  std::vector<int> sleeps;
  double now_s() const override { return t; }
  void sleep_ms(int ms) override {
    sleeps.push_back(ms);
    t += ms / 1000.0;
  }
};

struct FakeSource : IRangeSource {
  FakeClock* clock;
  std::vector<std::string> order;
  std::optional<double> measure(const config::SensorConfig& s) override {
    order.push_back(s.id);
    clock->t += 0.02;  // измерение занимает время
    if (s.id == "U3") return std::nullopt;  // U3 не ответил
    return 1.0 + s.index * 0.1;
  }
};

}  // namespace

TEST(RangeProtocol, DistanceFormulaAndValidity) {
  // 1 м туда-обратно: 2 / 343 = 5831 мкс
  EXPECT_NEAR(net::distance_m_from_echo_us(5831), 1.0, 0.001);
  EXPECT_FALSE(net::echo_us_in_range(0));       // timeout -> invalid, не 0 м
  EXPECT_FALSE(net::echo_us_in_range(30));      // ближе 2 см
  EXPECT_TRUE(net::echo_us_in_range(5831));
  EXPECT_FALSE(net::echo_us_in_range(38000));   // «эха нет»: ~38 мс у HC-SR04
}

TEST(RangeScanner, SequentialScanOfSixSensors) {
  FakeClock clock;
  FakeSource src;
  src.clock = &clock;
  RangeScanner scanner(six_sensors(), src, clock, 100);
  const auto scan = scanner.scan(15);

  EXPECT_EQ(scan.scan_id, 15u);
  ASSERT_EQ(scan.measurements.size(), 6u);
  EXPECT_EQ(src.order, (std::vector<std::string>{"U1", "U2", "U3", "U4", "U5", "U6"}));
  EXPECT_EQ(clock.sleeps.size(), 5u);  // пауза между датчиками, но не после последнего
  EXPECT_FALSE(scan.measurements[2].valid);  // U3 invalid, а не 0
  EXPECT_TRUE(scan.measurements[0].valid);
  EXPECT_NEAR(scan.measurements[0].distance_m, 1.1, 1e-9);
  EXPECT_GT(scan.finished_at - scan.started_at, 0.5);
  // метки времени идут строго по возрастанию: измерения не перекрываются
  for (std::size_t i = 1; i < scan.measurements.size(); ++i)
    EXPECT_GT(scan.measurements[i].timestamp_s, scan.measurements[i - 1].timestamp_s);
}

TEST(ScanHistory, KeepsAllScansAndRoundTrips) {
  const auto path = (std::filesystem::temp_directory_path() / "arcanum_scans_test.jsonl").string();
  std::filesystem::remove(path);
  {
    ScanHistory h(path);
    h.add(make_scan(1, 10.0, {{"U1", 1.5}, {"U2", 0.0}}));
    h.add(make_scan(2, 11.0, {{"U1", 1.6}, {"U2", 2.0}}));
    h.add(make_scan(3, 12.0, {{"U1", 1.7}, {"U2", 2.1}}));
    EXPECT_EQ(h.scans().size(), 3u);  // предыдущие не теряются
  }
  const auto loaded = ScanHistory::load(path);
  ASSERT_EQ(loaded.size(), 3u);
  EXPECT_EQ(loaded[0].scan_id, 1u);
  EXPECT_FALSE(loaded[0].measurements[1].valid);
  EXPECT_NEAR(loaded[2].measurements[0].distance_m, 1.7, 1e-12);
  EXPECT_NEAR(loaded[1].started_at, 11.0, 1e-12);

  { ScanHistory again(path); again.add(make_scan(4, 13.0, {{"U1", 1.0}})); }  // дописывает
  EXPECT_EQ(ScanHistory::load(path).size(), 4u);
  std::filesystem::remove(path);
}

TEST(ScanIo, MeasurementLineMatchesPlanFormat) {
  const auto line = measurement_to_json_line({"U1", 12.5, 1.42, true});
  EXPECT_NE(line.find("\"type\":\"range_measurement\""), std::string::npos);
  EXPECT_NE(line.find("\"sensor_id\":\"U1\""), std::string::npos);
  EXPECT_NE(line.find("\"distance_m\":1.42"), std::string::npos);
  EXPECT_NE(line.find("\"valid\":true"), std::string::npos);
  EXPECT_FALSE(scan_from_json_line("not json").has_value());
}

TEST(ChangeDetector, ConfirmedMoveProducesOneEvent) {
  RangeChangeDetector det({0.15, 3, 5});
  double t = 0;
  std::vector<RangeChangedEvent> all;
  const auto feed = [&](double d) {
    for (auto& e : det.update(make_scan(1, t += 1.0, {{"U1", d}}))) all.push_back(e);
  };
  for (double d : {1.50, 1.51, 1.49, 1.50, 1.50}) feed(d);
  EXPECT_TRUE(all.empty());  // шум в пределах порога - не событие
  feed(0.80);
  feed(0.81);
  EXPECT_TRUE(all.empty());  // два скана - ещё не подтверждено
  feed(0.79);
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].sensor_id, "U1");
  EXPECT_NEAR(all[0].old_distance_m, 1.50, 0.02);
  EXPECT_NEAR(all[0].new_distance_m, 0.80, 0.02);
  for (double d : {0.80, 0.80, 0.81, 0.80}) feed(d);
  EXPECT_EQ(all.size(), 1u);  // на новом месте повторных событий нет
}

TEST(ChangeDetector, SingleOutlierAndInvalidAreIgnored) {
  RangeChangeDetector det({0.15, 3, 5});
  double t = 0;
  std::size_t events = 0;
  const auto feed = [&](double d) { events += det.update(make_scan(1, t += 1.0, {{"U1", d}})).size(); };
  for (double d : {2.0, 2.0, 2.0}) feed(d);
  feed(0.5);   // выброс
  feed(2.0);   // вернулось
  feed(0.0);   // invalid
  feed(0.0);
  feed(2.0);
  feed(0.5);
  feed(0.5);   // два подряд, затем возврат
  feed(2.0);
  EXPECT_EQ(events, 0u);
}

TEST(ChangeDetector, SensorsAreIndependent) {
  RangeChangeDetector det({0.15, 2, 5});
  std::vector<RangeChangedEvent> all;
  double t = 0;
  for (int i = 0; i < 4; ++i) {
    for (auto& e : det.update(make_scan(1, t += 1.0, {{"U1", 1.0}, {"U2", i < 2 ? 3.0 : 2.0}}))) all.push_back(e);
  }
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].sensor_id, "U2");
}

TEST(PlanSvg, EndpointMathAndRays) {
  config::SensorConfig s;
  s.id = "U1";
  s.x = 1.0;
  s.y = 2.0;
  s.angle_deg = 90;
  const auto [ex, ey] = range_endpoint(s, 1.5);
  EXPECT_NEAR(ex, 1.0, 1e-9);
  EXPECT_NEAR(ey, 3.5, 1e-9);
  s.angle_deg = 0;
  EXPECT_NEAR(range_endpoint(s, 2.0).first, 3.0, 1e-9);

  config::RoomConfig room;
  room.width_m = 5;
  room.height_m = 4;
  room.sensors = {s};
  const auto scan = make_scan(1, 0, {{"U1", 1.42}});
  const auto svg = render_plan_svg(room, &scan);
  EXPECT_NE(svg.find("<svg"), std::string::npos);
  EXPECT_NE(svg.find("1.42 m"), std::string::npos);
  EXPECT_NE(svg.find("<line"), std::string::npos);
}

TEST(Config, RepoConfigsLoad) {
  const std::string dir = std::string(ARCANUM_SOURCE_DIR) + "/config/";
  const auto room = config::load_room_config(dir + "room.json");
  ASSERT_EQ(room.sensors.size(), 6u);
  for (std::size_t i = 0; i < 6; ++i) {
    EXPECT_EQ(room.sensors[i].id, "U" + std::to_string(i + 1));
    EXPECT_EQ(room.sensors[i].index, i + 1);
  }
  const auto sys = config::load_system_config(dir + "system.json");
  EXPECT_EQ(sys.nodes.size(), 3u);
  EXPECT_EQ(sys.nodes.at("A").range_port, 5006);
  EXPECT_DOUBLE_EQ(sys.ranging.change_threshold_m, 0.15);
  EXPECT_THROW(config::load_room_config(dir + "missing.json"), std::runtime_error);
}

#ifndef _WIN32
// Сквозной тест: фальшивая плата на loopback отвечает как прошивка.
TEST(RangeClient, TalksToFakeNode) {
  const int srv = socket(AF_INET, SOCK_DGRAM, 0);
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  ASSERT_EQ(bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);
  socklen_t len = sizeof(addr);
  getsockname(srv, reinterpret_cast<sockaddr*>(&addr), &len);
  const std::uint16_t port = ntohs(addr.sin_port);

  std::thread node([&] {
    for (int i = 0; i < 3; ++i) {
      net::RangeCommand cmd;
      sockaddr_in from = {};
      socklen_t fl = sizeof(from);
      if (recvfrom(srv, &cmd, sizeof(cmd), 0, reinterpret_cast<sockaddr*>(&from), &fl) !=
          static_cast<ssize_t>(sizeof(cmd)))
        return;
      net::RangeResult r = {};
      r.magic = net::kRangeMagic;
      r.version = net::kRangeProtocolVersion;
      r.type = net::kRangeResultType;
      r.sensor_index = cmd.sensor_index;
      r.request_id = cmd.request_id;
      if (cmd.sensor_index == 1) {  // валидное измерение ~1 м
        r.echo_us = 5831;
        r.flags = net::kRangeFlagValid;
      } else if (cmd.sensor_index == 2) {  // timeout платы: эха нет
        r.echo_us = 0;
      } else {
        r.flags = net::kRangeFlagUnknownSensor;
      }
      sendto(srv, &r, sizeof(r), 0, reinterpret_cast<sockaddr*>(&from), fl);
    }
  });

  RangeClient client;
  const auto a = client.measure("127.0.0.1", port, 1, 500);
  ASSERT_TRUE(a.has_value());
  EXPECT_TRUE(a->valid);
  EXPECT_NEAR(a->distance_m, 1.0, 0.001);
  const auto b = client.measure("127.0.0.1", port, 2, 500);
  ASSERT_TRUE(b.has_value());
  EXPECT_FALSE(b->valid);  // invalid, а не 0 м
  const auto c = client.measure("127.0.0.1", port, 9, 500);
  ASSERT_TRUE(c.has_value());
  EXPECT_TRUE(c->unknown_sensor);
  node.join();
  close(srv);

  // плата молчит -> nullopt за timeout
  EXPECT_FALSE(client.measure("127.0.0.1", port, 1, 100).has_value());
}
#endif
