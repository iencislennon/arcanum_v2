#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "arcanum/audio/serial_frames.hpp"
#include "arcanum/localization/clap_localizer.hpp"
#include "arcanum/net/crc32.hpp"
#include "arcanum/net/packet.hpp"

using namespace arcanum;

namespace {

audio::AudioPacket stereo_packet(std::uint32_t seq, std::int16_t base) {
  audio::AudioPacket p;
  p.header.magic = net::kMagic;
  p.header.protocol_version = net::kProtocolVersion;
  p.header.node_id = 1;
  p.header.channel_count = 2;
  p.header.sequence = seq;
  p.header.first_sample_index = static_cast<std::uint64_t>(seq) * 256;
  p.header.sample_count = 256;
  p.samples.resize(512);
  for (std::size_t i = 0; i < p.samples.size(); ++i) p.samples[i] = static_cast<std::int16_t>(base + i);
  return p;
}

void append(std::vector<std::uint8_t>& out, const std::string& s) { out.insert(out.end(), s.begin(), s.end()); }

}  // namespace

TEST(Crc32, KnownVector) {
  const char* s = "123456789";
  EXPECT_EQ(net::crc32(s, 9), 0xCBF43926u);  // стандартная контрольная строка CRC-32
}

TEST(SerialFrames, FramesAndTextAreSeparated) {
  std::vector<std::uint8_t> stream;
  append(stream, "\x1b[0;32mI (100) arcanum-a: ARCANUM NODE A READY\x1b[0m\r\n");
  for (std::uint32_t s = 0; s < 3; ++s) {
    const auto f = audio::encode_serial_frame(stereo_packet(s, static_cast<std::int16_t>(100 * s)));
    stream.insert(stream.end(), f.begin(), f.end());
  }
  append(stream, "I (200) arcanum-a: M1 -60 dBFS\n");

  std::vector<audio::AudioPacket> got;
  std::vector<std::string> lines;
  audio::SerialFrameParser parser([&](const audio::AudioPacket& p) { got.push_back(p); },
                                  [&](const std::string& l) { lines.push_back(l); });
  // кормим маленькими кусками, как приходит из порта
  for (std::size_t i = 0; i < stream.size(); i += 37) {
    parser.feed(stream.data() + i, std::min<std::size_t>(37, stream.size() - i));
  }
  ASSERT_EQ(got.size(), 3u);
  EXPECT_EQ(got[2].header.sequence, 2u);
  EXPECT_EQ(got[1].samples[0], 100);
  EXPECT_EQ(got[1].samples[511], 100 + 511);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], "I (100) arcanum-a: ARCANUM NODE A READY");  // ANSI-цвета убраны
  EXPECT_EQ(lines[1], "I (200) arcanum-a: M1 -60 dBFS");
  EXPECT_EQ(parser.crc_errors(), 0u);
}

TEST(SerialFrames, CorruptedFrameIsSkippedAndStreamResyncs) {
  std::vector<std::uint8_t> stream;
  auto bad = audio::encode_serial_frame(stereo_packet(0, 0));
  bad[100] ^= 0x55;  // испорченный байт в данных -> CRC не сойдётся
  stream.insert(stream.end(), bad.begin(), bad.end());
  append(stream, "garbage\xff\xfe");
  const auto good = audio::encode_serial_frame(stereo_packet(1, 7));
  stream.insert(stream.end(), good.begin(), good.end());

  std::vector<audio::AudioPacket> got;
  audio::SerialFrameParser parser([&](const audio::AudioPacket& p) { got.push_back(p); }, nullptr);
  parser.feed(stream.data(), stream.size());
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0].header.sequence, 1u);
  EXPECT_EQ(parser.crc_errors(), 1u);
}

TEST(SerialFrames, LooksLikeText) {
  EXPECT_TRUE(audio::looks_like_text("I (1334) arcanum-a: Шум M1: rms=1.0"));
  EXPECT_FALSE(audio::looks_like_text(std::string("\xc0\x00\xc0\xc0\x00\xc0", 6)));
}

namespace {

// Синтетика: шум + щелчок, во втором канале задержанный на delay отсчётов.
std::vector<std::int16_t> synth_clicks(const std::vector<int>& delays, std::uint32_t seed) {
  std::mt19937 rng(seed);
  std::normal_distribution<double> noise(0.0, 20.0);
  const std::size_t gap = 16000;  // 1 с между щелчками
  const std::size_t total = gap * (delays.size() + 1);
  std::vector<double> m1(total), m2(total);
  for (std::size_t i = 0; i < total; ++i) {
    m1[i] = noise(rng);
    m2[i] = noise(rng);
  }
  for (std::size_t k = 0; k < delays.size(); ++k) {
    const std::size_t at = gap * (k + 1);
    std::normal_distribution<double> burst(0.0, 6000.0);
    for (std::size_t i = 0; i < 400; ++i) {  // короткий затухающий «хлопок»
      const double v = burst(rng) * std::exp(-static_cast<double>(i) / 80.0);
      m1[at + i] += v;
      m2[at + i + static_cast<std::size_t>(delays[k] + 10) - 10] += v;
    }
  }
  std::vector<std::int16_t> out(2 * total);
  for (std::size_t i = 0; i < total; ++i) {
    out[2 * i] = static_cast<std::int16_t>(std::clamp(m1[i], -32768.0, 32767.0));
    out[2 * i + 1] = static_cast<std::int16_t>(std::clamp(m2[i], -32768.0, 32767.0));
  }
  return out;
}

}  // namespace

TEST(ClapLocalizer, FindsSideOfEachClap) {
  // M2 позже на +4 (ближе к M1), одновременно (центр), M2 раньше на 4 (ближе к M2)
  const auto audio = synth_clicks({4, 0, -4}, 3);
  localization::ClapLocalizerParams p;
  p.mic_spacing_m = 0.10;  // макс. задержка ~4.66 отсчёта
  localization::ClapLocalizer loc(p);
  std::vector<localization::ClapDirection> ev;
  for (std::size_t i = 0; i < audio.size(); i += 512) {  // кусками по 256 кадров, как с платы
    const auto got = loc.feed(std::span<const std::int16_t>(audio).subspan(i, std::min<std::size_t>(512, audio.size() - i)));
    ev.insert(ev.end(), got.begin(), got.end());
  }
  ASSERT_EQ(ev.size(), 3u);
  EXPECT_NEAR(ev[0].lag_samples, 4.0, 0.3);
  EXPECT_EQ(ev[0].side, localization::ClapDirection::Side::kM1);
  EXPECT_GT(ev[0].angle_deg, 40.0);
  EXPECT_NEAR(ev[1].lag_samples, 0.0, 0.3);
  EXPECT_EQ(ev[1].side, localization::ClapDirection::Side::kCenter);
  EXPECT_NEAR(ev[2].lag_samples, -4.0, 0.3);
  EXPECT_EQ(ev[2].side, localization::ClapDirection::Side::kM2);
  EXPECT_LT(ev[2].angle_deg, -40.0);
  EXPECT_NEAR(static_cast<double>(ev[0].onset_sample), 16000.0, 300.0);
}

TEST(ClapLocalizer, SilenceGivesNoEvents) {
  const auto audio = synth_clicks({}, 5);
  localization::ClapLocalizer loc({});
  EXPECT_TRUE(loc.feed(audio).empty());
}
