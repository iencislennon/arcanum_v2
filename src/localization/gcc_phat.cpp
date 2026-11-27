#include "arcanum/localization/gcc_phat.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

#include "arcanum/dsp/fft.hpp"

namespace arcanum::localization {

GccPhat::GccPhat(double sample_rate_hz, double max_tau_s)
    : sample_rate_hz_(sample_rate_hz), max_tau_s_(max_tau_s) {}

std::optional<GccPhatResult> GccPhat::estimate(std::span<const float> a,
                                               std::span<const float> b) const {
  const std::size_t n = a.size();
  if (n < 2 || b.size() != n) return std::nullopt;

  const std::size_t nfft = dsp::next_power_of_two(2 * n);  // нулевое дополнение: нет круговой свёртки
  std::vector<std::complex<double>> fa(nfft), fb(nfft);
  for (std::size_t i = 0; i < n; ++i) {
    fa[i] = a[i];
    fb[i] = b[i];
  }
  dsp::fft(fa);
  dsp::fft(fb);

  // взаимный спектр conj(A) * B, нормированный по модулю (PHAT).
  // Для b[n] = a[n - d] это |A|^2 * e^{-jwd}: обратное FFT даёт пик ровно на лаге +d.
  bool any_energy = false;
  for (std::size_t k = 0; k < nfft; ++k) {
    const auto cross = std::conj(fa[k]) * fb[k];
    const double mag = std::abs(cross);
    if (mag > 1e-9) {
      fa[k] = cross / mag;
      any_energy = true;
    } else {
      fa[k] = 0.0;
    }
  }
  if (!any_energy) return std::nullopt;
  dsp::fft(fa, /*inverse=*/true);

  std::size_t max_lag = n - 1;
  if (max_tau_s_ > 0.0) {
    max_lag = std::min<std::size_t>(max_lag,
                                    static_cast<std::size_t>(std::ceil(max_tau_s_ * sample_rate_hz_)));
  }
  const auto at = [&](long lag) {
    return fa[static_cast<std::size_t>((lag + static_cast<long>(nfft)) % static_cast<long>(nfft))].real();
  };

  long best_lag = 0;
  double best = -1e300;
  double sum_abs = 0.0;
  const long ml = static_cast<long>(max_lag);
  for (long lag = -ml; lag <= ml; ++lag) {
    const double v = at(lag);
    sum_abs += std::abs(v);
    if (v > best) {
      best = v;
      best_lag = lag;
    }
  }

  // параболическая интерполяция пика -> доли сэмпла
  double frac = 0.0;
  if (best_lag > -ml && best_lag < ml) {
    const double y0 = at(best_lag - 1), y1 = best, y2 = at(best_lag + 1);
    const double denom = y0 - 2.0 * y1 + y2;
    if (std::abs(denom) > 1e-12) frac = std::clamp(0.5 * (y0 - y2) / denom, -0.5, 0.5);
  }

  GccPhatResult r;
  r.lag_samples = static_cast<double>(best_lag) + frac;
  r.tau_s = r.lag_samples / sample_rate_hz_;
  r.peak = best;
  const double mean_abs = sum_abs / static_cast<double>(2 * ml + 1);
  r.confidence = mean_abs > 0.0 ? best / mean_abs : 0.0;
  return r;
}

}  // namespace arcanum::localization
