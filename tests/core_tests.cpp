#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <cstdio>
#include <filesystem>
#include <numbers>
#include <random>
#include <vector>

#include "arcanum/audio/udp_receiver.hpp"
#include "arcanum/audio/wav.hpp"
#include "arcanum/dsp/fft.hpp"
#include "arcanum/localization/gcc_phat.hpp"

using namespace arcanum;

TEST(Fft, MatchesNaiveDft) {
  std::mt19937 rng(1);
  std::normal_distribution<double> d;
  const std::size_t n = 64;
  std::vector<std::complex<double>> x(n);
  for (auto& v : x) v = {d(rng), d(rng)};
  auto fast = x;
  dsp::fft(fast);
  for (std::size_t k = 0; k < n; ++k) {
    std::complex<double> s = 0;
    for (std::size_t t = 0; t < n; ++t)
      s += x[t] * std::polar(1.0, -2.0 * std::numbers::pi * static_cast<double>(k * t) / n);
    EXPECT_NEAR(std::abs(fast[k] - s), 0.0, 1e-9);
  }
}

TEST(Fft, InverseRoundTrip) {
  std::mt19937 rng(2);
  std::normal_distribution<double> d;
  std::vector<std::complex<double>> x(256);
  for (auto& v : x) v = {d(rng), 0.0};
  auto y = x;
  dsp::fft(y);
  dsp::fft(y, true);
  for (std::size_t i = 0; i < x.size(); ++i) EXPECT_NEAR(std::abs(x[i] - y[i]), 0.0, 1e-10);
}

TEST(Wav, RoundTripStereo) {
  const auto path = (std::filesystem::temp_directory_path() / "arcanum_test.wav").string();
  std::vector<std::int16_t> pcm;
  for (int i = 0; i < 1000; ++i) {
    pcm.push_back(static_cast<std::int16_t>(i));
    pcm.push_back(static_cast<std::int16_t>(-i));
  }
  ASSERT_TRUE(audio::write_wav_pcm16(path, 16000, 2, pcm));
  const auto back = audio::read_wav_pcm16(path);
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(back->sample_rate_hz, 16000u);
  EXPECT_EQ(back->channels, 2);
  EXPECT_EQ(back->frames(), 1000u);
  EXPECT_EQ(back->samples, pcm);
  std::remove(path.c_str());
}

// Шаг 15: GCC-PHAT на искусственном сдвиге -8, -4, 0, 4, 8 сэмплов.
class GccPhatShift : public ::testing::TestWithParam<int> {};

TEST_P(GccPhatShift, FindsKnownDelay) {
  const int d = GetParam();
  std::mt19937 rng(42);
  std::normal_distribution<float> noise;
  const std::size_t n = 2048;
  std::vector<float> a(n), b(n, 0.0f);
  for (auto& v : a) v = noise(rng);
  for (std::size_t i = 0; i < n; ++i) {  // b[n] = a[n - d]
    const long src = static_cast<long>(i) - d;
    if (src >= 0 && src < static_cast<long>(n)) b[i] = a[static_cast<std::size_t>(src)];
  }
  localization::GccPhat gcc(16000.0, 0.01);
  const auto r = gcc.estimate(a, b);
  ASSERT_TRUE(r.has_value());
  EXPECT_NEAR(r->lag_samples, d, 0.1);
  EXPECT_NEAR(r->tau_s, d / 16000.0, 1e-5);
  EXPECT_GT(r->confidence, 5.0);
}

INSTANTIATE_TEST_SUITE_P(Shifts, GccPhatShift, ::testing::Values(-8, -4, 0, 4, 8));

TEST(GccPhat, RespectsMaxTauWindow) {
  std::mt19937 rng(7);
  std::normal_distribution<float> noise;
  std::vector<float> a(1024), b(1024, 0.0f);
  for (auto& v : a) v = noise(rng);
  for (std::size_t i = 50; i < 1024; ++i) b[i] = a[i - 50];
  localization::GccPhat gcc(16000.0, 10.0 / 16000.0);  // окно ±10 сэмплов
  const auto r = gcc.estimate(a, b);
  ASSERT_TRUE(r.has_value());
  EXPECT_LE(std::abs(r->lag_samples), 11.0);
}

TEST(GccPhat, SilenceAndBadInput) {
  localization::GccPhat gcc(16000.0, 0.01);
  std::vector<float> z(512, 0.0f), s(100, 1.0f);
  EXPECT_FALSE(gcc.estimate(z, z).has_value());
  EXPECT_FALSE(gcc.estimate(z, s).has_value());
}

namespace {
audio::AudioPacket make_packet(std::uint64_t first, std::uint16_t count, std::int16_t value) {
  audio::AudioPacket p;
  p.header.magic = net::kMagic;
  p.header.protocol_version = net::kProtocolVersion;
  p.header.channel_count = 1;
  p.header.first_sample_index = first;
  p.header.sample_count = count;
  p.samples.assign(count, value);
  return p;
}
}  // namespace

TEST(Packet, ParseRoundTripAndRejectGarbage) {
  const auto p = make_packet(512, 4, 7);
  std::vector<std::uint8_t> raw(sizeof(p.header) + 8);
  std::memcpy(raw.data(), &p.header, sizeof(p.header));
  std::memcpy(raw.data() + sizeof(p.header), p.samples.data(), 8);
  const auto back = audio::parse_packet(raw.data(), raw.size());
  ASSERT_TRUE(back.has_value());
  EXPECT_EQ(back->header.first_sample_index, 512u);
  EXPECT_EQ(back->samples, p.samples);

  EXPECT_FALSE(audio::parse_packet(raw.data(), raw.size() - 1).has_value());  // обрезанный
  raw[0] ^= 0xFF;                                                             // битый magic
  EXPECT_FALSE(audio::parse_packet(raw.data(), raw.size()).has_value());
}

TEST(StreamRecorder, ZeroFillsGapsWithoutShiftingData) {
  audio::StreamRecorder rec(1, 1000);
  EXPECT_TRUE(rec.add(make_packet(1000, 256, 1)));
  EXPECT_TRUE(rec.add(make_packet(1256, 256, 2)));
  EXPECT_TRUE(rec.add(make_packet(1768, 256, 3)));   // потерян блок 1512..1767
  EXPECT_FALSE(rec.add(make_packet(1256, 256, 9)));  // дубликат

  ASSERT_EQ(rec.gaps().size(), 1u);
  EXPECT_EQ(rec.gaps()[0].first_sample_index, 1512u);
  EXPECT_EQ(rec.gaps()[0].frame_count, 256u);
  EXPECT_EQ(rec.frames(), 768u + 256u);
  EXPECT_EQ(rec.samples()[0], 1);
  EXPECT_EQ(rec.samples()[256], 2);
  EXPECT_EQ(rec.samples()[512], 0);   // нули на месте пропуска
  EXPECT_EQ(rec.samples()[768], 3);   // следующие данные остались на своих индексах
  EXPECT_TRUE(rec.done());
  EXPECT_EQ(rec.rejected(), 1u);
}
