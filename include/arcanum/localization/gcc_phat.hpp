#pragma once

#include <optional>
#include <span>

namespace arcanum::localization {

struct GccPhatResult {
  double tau_s = 0.0;       // задержка в секундах; >0: сигнал b приходит ПОЗЖЕ a
  double lag_samples = 0.0; // то же в сэмплах (с субсэмпловой интерполяцией)
  double peak = 0.0;        // высота пика корреляции (0..1 для чистой задержки)
  double confidence = 0.0;  // пик / средний уровень корреляции в окне поиска
};

// Обобщённая взаимная корреляция с PHAT-весами.
// Соглашение: если b[n] = a[n - d], метод возвращает lag_samples ≈ d.
class GccPhat {
 public:
  // max_tau_s <= 0: искать по всей длине окна.
  GccPhat(double sample_rate_hz, double max_tau_s);

  // a и b одинаковой длины. nullopt при пустом входе, разной длине или тишине.
  std::optional<GccPhatResult> estimate(std::span<const float> a, std::span<const float> b) const;

 private:
  double sample_rate_hz_;
  double max_tau_s_;
};

}  // namespace arcanum::localization
