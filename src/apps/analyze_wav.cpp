// Разбор стерео-записи без платы: ищет хлопки и считает направление (шаги 14-16).
// Запуск: analyze_wav <файл.wav> [расстояние_M1_M2_м=0.10]

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>

#include "arcanum/audio/wav.hpp"
#include "arcanum/localization/clap_localizer.hpp"

using namespace arcanum;

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "Использование: analyze_wav <файл.wav> [расстояние_M1_M2_м=0.10]\n");
    return 1;
  }
  const auto wav = audio::read_wav_pcm16(argv[1]);
  if (!wav) {
    std::fprintf(stderr, "Не удалось прочитать %s (нужен PCM16 WAV)\n", argv[1]);
    return 1;
  }
  if (wav->channels != 2) {
    std::fprintf(stderr, "Нужна стерео-запись (M1, M2), а в файле каналов: %u\n", wav->channels);
    return 1;
  }
  localization::ClapLocalizerParams p;
  p.sample_rate_hz = wav->sample_rate_hz;
  p.mic_spacing_m = argc > 2 ? std::atof(argv[2]) : 0.10;
  localization::ClapLocalizer loc(p);

  std::printf("%s: %.2f с, %u Гц, расстояние M1-M2 %.3f м (макс. задержка %.2f отсч.)\n", argv[1],
              static_cast<double>(wav->frames()) / wav->sample_rate_hz, wav->sample_rate_hz,
              p.mic_spacing_m, loc.max_lag_samples());
  int n = 0;
  const std::span<const std::int16_t> all(wav->samples);
  for (std::size_t i = 0; i < all.size(); i += 512) {
    const std::size_t len = std::min<std::size_t>(512, all.size() - i);
    for (const auto& d : loc.feed(all.subspan(i, len))) {
      const char* side = d.side == localization::ClapDirection::Side::kM1   ? "ближе к M1"
                         : d.side == localization::ClapDirection::Side::kM2 ? "ближе к M2"
                                                                            : "по центру";
      std::printf("t=%7.3f с  задержка %+.2f отсч. (%+.3f мс)  угол %+5.1f°  %s  [уверенность %.1f]\n",
                  static_cast<double>(d.onset_sample) / wav->sample_rate_hz, d.lag_samples,
                  d.tau_s * 1000.0, d.angle_deg, side, d.confidence);
      ++n;
    }
  }
  std::printf("Событий: %d\n", n);
  return 0;
}
