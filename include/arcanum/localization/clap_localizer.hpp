#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace arcanum::localization {

// Шаги 14-16: хлопок -> задержка между M1 и M2 (GCC-PHAT) -> направление.
//
// Соглашение: lag_samples > 0 значит M2 услышал звук ПОЗЖЕ M1, то есть источник
// ближе к M1. angle_deg — угол от перпендикуляра к линии M1-M2, «+» в сторону M1.
struct ClapDirection {
  enum class Side { kCenter, kM1, kM2 };

  std::uint64_t onset_sample = 0;  // номер кадра начала события (по счёту с начала потока)
  double lag_samples = 0.0;
  double tau_s = 0.0;
  double angle_deg = 0.0;
  double confidence = 0.0;         // пик GCC-PHAT / средний уровень (чем больше, тем увереннее)
  double peak_rms = 0.0;           // громкость события (RMS блока)
  Side side = Side::kCenter;
};

struct ClapLocalizerParams {
  double sample_rate_hz = 16000.0;
  double mic_spacing_m = 0.10;      // расстояние M1-M2
  double speed_of_sound_mps = 343.0;
  double onset_ratio = 6.0;         // событие: RMS блока > шум * ratio
  double onset_min_rms = 200.0;     // и не меньше этого
  std::size_t block = 256;          // кадров в блоке детектора
  std::size_t window = 2048;        // окно GCC-PHAT
  std::size_t pre_samples = 512;    // сколько взять до начала события
  int calibration_blocks = 31;      // ~0.5 с на оценку шума в начале
  int refractory_blocks = 19;       // ~0.3 с без новых событий
  double center_tolerance_samples = 0.5;
};

// Потоковый детектор: принимает стерео (M1, M2, M1, M2...) кусками любой длины.
class ClapLocalizer {
 public:
  explicit ClapLocalizer(ClapLocalizerParams params);

  // Возвращает события, для которых в этом вызове набралось полное окно.
  std::vector<ClapDirection> feed(std::span<const std::int16_t> interleaved_stereo);

  // Максимальная физически возможная задержка в отсчётах (spacing / c * fs).
  double max_lag_samples() const;

 private:
  void process_block(std::size_t block_start);
  ClapDirection estimate(std::uint64_t onset);

  ClapLocalizerParams p_;
  std::vector<float> m1_, m2_;    // история (последние ~8 окон)
  std::uint64_t base_ = 0;        // абсолютный номер кадра m1_[0]
  std::uint64_t total_ = 0;       // сколько кадров принято
  std::uint64_t next_block_ = 0;  // начало следующего необработанного блока
  int blocks_seen_ = 0;
  double calib_sum_[2] = {0.0, 0.0};
  double noise_[2] = {1.0, 1.0};
  int refractory_ = 0;
  std::vector<std::pair<std::uint64_t, double>> pending_;  // (начало события, RMS)
};

}  // namespace arcanum::localization
