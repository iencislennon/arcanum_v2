#include "arcanum/localization/clap_localizer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "arcanum/localization/gcc_phat.hpp"

namespace arcanum::localization {

ClapLocalizer::ClapLocalizer(ClapLocalizerParams params) : p_(params) {}

double ClapLocalizer::max_lag_samples() const {
  return p_.mic_spacing_m / p_.speed_of_sound_mps * p_.sample_rate_hz;
}

std::vector<ClapDirection> ClapLocalizer::feed(std::span<const std::int16_t> interleaved) {
  const std::size_t frames = interleaved.size() / 2;
  for (std::size_t f = 0; f < frames; ++f) {
    m1_.push_back(static_cast<float>(interleaved[2 * f]));
    m2_.push_back(static_cast<float>(interleaved[2 * f + 1]));
  }
  total_ += frames;

  while (next_block_ + p_.block <= total_) {
    process_block(static_cast<std::size_t>(next_block_ - base_));
    next_block_ += p_.block;
  }

  std::vector<ClapDirection> out;
  for (auto it = pending_.begin(); it != pending_.end();) {
    const std::uint64_t start = it->first > p_.pre_samples ? it->first - p_.pre_samples : 0;
    if (start + p_.window <= total_) {
      ClapDirection d = estimate(it->first);
      d.peak_rms = it->second;
      out.push_back(d);
      it = pending_.erase(it);
    } else {
      ++it;
    }
  }

  // Храним историю с запасом на окно до события; остальное отбрасываем.
  const std::size_t keep = p_.window + p_.pre_samples + 2 * p_.block;
  std::uint64_t oldest_needed = total_ > keep ? total_ - keep : 0;
  for (const auto& e : pending_) {
    const std::uint64_t s = e.first > p_.pre_samples ? e.first - p_.pre_samples : 0;
    oldest_needed = std::min(oldest_needed, s);
  }
  oldest_needed = std::min(oldest_needed, next_block_);
  if (oldest_needed > base_ + 4 * keep) {
    const auto drop = static_cast<std::ptrdiff_t>(oldest_needed - base_);
    m1_.erase(m1_.begin(), m1_.begin() + drop);
    m2_.erase(m2_.begin(), m2_.begin() + drop);
    base_ = oldest_needed;
  }
  return out;
}

void ClapLocalizer::process_block(std::size_t off) {
  double rms[2];
  const std::vector<float>* ch[2] = {&m1_, &m2_};
  for (int k = 0; k < 2; ++k) {
    double mean = 0.0;
    for (std::size_t i = 0; i < p_.block; ++i) mean += (*ch[k])[off + i];
    mean /= static_cast<double>(p_.block);
    double sq = 0.0;
    for (std::size_t i = 0; i < p_.block; ++i) {
      const double v = (*ch[k])[off + i] - mean;
      sq += v * v;
    }
    rms[k] = std::sqrt(sq / static_cast<double>(p_.block));
  }

  if (blocks_seen_ < p_.calibration_blocks) {
    calib_sum_[0] += rms[0];
    calib_sum_[1] += rms[1];
    if (++blocks_seen_ == p_.calibration_blocks) {
      for (int k = 0; k < 2; ++k) noise_[k] = std::max(calib_sum_[k] / p_.calibration_blocks, 1.0);
    }
    return;
  }
  if (refractory_ > 0) {
    --refractory_;
    return;
  }
  const double thr0 = std::max(noise_[0] * p_.onset_ratio, p_.onset_min_rms);
  const double thr1 = std::max(noise_[1] * p_.onset_ratio, p_.onset_min_rms);
  if (rms[0] > thr0 || rms[1] > thr1) {
    pending_.emplace_back(base_ + off, std::max(rms[0], rms[1]));
    refractory_ = p_.refractory_blocks;
  }
}

ClapDirection ClapLocalizer::estimate(std::uint64_t onset) {
  const std::uint64_t start = onset > p_.pre_samples ? onset - p_.pre_samples : 0;
  const auto off = static_cast<std::ptrdiff_t>(start - base_);
  std::vector<float> a(m1_.begin() + off, m1_.begin() + off + static_cast<std::ptrdiff_t>(p_.window));
  std::vector<float> b(m2_.begin() + off, m2_.begin() + off + static_cast<std::ptrdiff_t>(p_.window));
  for (auto* v : {&a, &b}) {  // убрать постоянную составляющую
    double mean = 0.0;
    for (float x : *v) mean += x;
    mean /= static_cast<double>(v->size());
    for (float& x : *v) x = static_cast<float>(x - mean);
  }

  // Ищем чуть шире физического предела: на случай неточно измеренного расстояния.
  const double max_tau = (max_lag_samples() + 1.5) / p_.sample_rate_hz;
  GccPhat gcc(p_.sample_rate_hz, max_tau);

  ClapDirection d;
  d.onset_sample = onset;
  if (const auto r = gcc.estimate(a, b)) {
    d.lag_samples = r->lag_samples;
    d.tau_s = r->tau_s;
    d.confidence = r->confidence;
    const double s = std::clamp(d.tau_s * p_.speed_of_sound_mps / p_.mic_spacing_m, -1.0, 1.0);
    d.angle_deg = std::asin(s) * 180.0 / std::numbers::pi;
    if (std::abs(d.lag_samples) <= p_.center_tolerance_samples) d.side = ClapDirection::Side::kCenter;
    else d.side = d.lag_samples > 0 ? ClapDirection::Side::kM1 : ClapDirection::Side::kM2;
  }
  return d;
}

}  // namespace arcanum::localization
