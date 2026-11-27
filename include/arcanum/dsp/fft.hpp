#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace arcanum::dsp {

bool is_power_of_two(std::size_t n);
std::size_t next_power_of_two(std::size_t n);

// Радикс-2 FFT на месте. Размер вектора обязан быть степенью двойки.
// inverse=true делает обратное преобразование с делением на N.
void fft(std::vector<std::complex<double>>& x, bool inverse = false);

}  // namespace arcanum::dsp
