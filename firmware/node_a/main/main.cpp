// Node A: проверка микрофона INMP441 (шаги 5-8 плана).
// Пины: SCK=GPIO26, WS=GPIO25, SD=GPIO33, L/R -> GND (левый слот).
// Печатает min / max / mean|x| / RMS примерно 5 раз в секунду.

#include <cmath>
#include <cstdint>

#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr char kTag[] = "arcanum-a";

constexpr gpio_num_t kPinBclk = GPIO_NUM_26;
constexpr gpio_num_t kPinWs = GPIO_NUM_25;
constexpr gpio_num_t kPinDin = GPIO_NUM_33;

constexpr std::uint32_t kSampleRateHz = 16000;
constexpr std::size_t kFramesPerBlock = 256;
constexpr int kBlocksPerReport = 12;  // 12 * 256 / 16000 = ~0.19 s

// INMP441 отдаёт 24 значащих бита в старших разрядах 32-битного слова.
std::int16_t convert_i2s_sample(std::int32_t raw) {
  return static_cast<std::int16_t>(raw >> 16);
}

}  // namespace

extern "C" void app_main() {
  ESP_LOGI(kTag, "ARCANUM NODE A READY");

  i2s_chan_handle_t rx = nullptr;
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, nullptr, &rx));

  i2s_std_config_t std_cfg = {};
  std_cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRateHz);
  std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                         I2S_SLOT_MODE_STEREO);
  std_cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std_cfg.gpio_cfg.bclk = kPinBclk;
  std_cfg.gpio_cfg.ws = kPinWs;
  std_cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  std_cfg.gpio_cfg.din = kPinDin;

  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx, &std_cfg));
  ESP_ERROR_CHECK(i2s_channel_enable(rx));

  static std::int32_t buffer[kFramesPerBlock * 2];  // стерео: L, R, L, R...

  std::int16_t min_v = INT16_MAX;
  std::int16_t max_v = INT16_MIN;
  double sum_abs = 0.0;
  double sum_sq = 0.0;
  std::size_t count = 0;
  int blocks = 0;

  while (true) {
    std::size_t bytes_read = 0;
    if (i2s_channel_read(rx, buffer, sizeof(buffer), &bytes_read, portMAX_DELAY) != ESP_OK) {
      continue;
    }
    const std::size_t words = bytes_read / sizeof(std::int32_t);
    for (std::size_t i = 0; i + 1 < words; i += 2) {
      // L/R на GND -> микрофон в левом слоте (чётные слова).
      const std::int16_t s = convert_i2s_sample(buffer[i]);
      if (s < min_v) min_v = s;
      if (s > max_v) max_v = s;
      sum_abs += std::abs(static_cast<int>(s));
      sum_sq += static_cast<double>(s) * static_cast<double>(s);
      ++count;
    }

    if (++blocks >= kBlocksPerReport && count > 0) {
      const double mean_abs = sum_abs / static_cast<double>(count);
      const double rms = std::sqrt(sum_sq / static_cast<double>(count));
      ESP_LOGI(kTag, "min=%6d max=%6d mean|x|=%7.1f rms=%7.1f", min_v, max_v, mean_abs, rms);
      min_v = INT16_MAX;
      max_v = INT16_MIN;
      sum_abs = 0.0;
      sum_sq = 0.0;
      count = 0;
      blocks = 0;
    }
  }
}
