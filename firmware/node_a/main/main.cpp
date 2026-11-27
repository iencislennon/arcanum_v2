// Node A, шаг 2: один микрофон INMP441 -> уровень в dBFS, калибровка шума,
// детектор хлопков с меткой времени.
// Пины: SCK=GPIO26, WS=GPIO25, SD=GPIO33, L/R -> GND (левый слот).
//
// Что делает:
//   1. ~1 с после старта меряет шум комнаты (молчите!) -> noise floor.
//   2. Убирает постоянную составляющую (DC blocker).
//   3. Каждые ~0.19 с печатает уровень: dBFS + полоску.
//   4. Резкий скачок громкости над шумом = хлопок: печатает CLAP с временем.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "arcanum/net/packet.hpp"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "ranging.hpp"
#include "wifi.hpp"

namespace {

// Пакет: заголовок + 256 сэмплов PCM16 (один канал, M1).
struct AudioPacket {
  arcanum::net::PacketHeader header;
  std::int16_t samples[256];
};

constexpr char kTag[] = "arcanum-a";

constexpr gpio_num_t kPinBclk = GPIO_NUM_26;
constexpr gpio_num_t kPinWs = GPIO_NUM_25;
constexpr gpio_num_t kPinDin = GPIO_NUM_33;

constexpr std::uint32_t kSampleRateHz = 16000;
constexpr std::size_t kFramesPerBlock = 256;  // 16 мс
constexpr int kCalibrationBlocks = 62;        // ~1 с
constexpr int kBlocksPerReport = 12;          // ~0.19 с

constexpr float kOnsetRatio = 6.0f;      // хлопок = RMS блока > шум * 6
constexpr float kOnsetMinRms = 200.0f;   // и не меньше этого порога
constexpr int kRefractoryBlocks = 19;    // ~0.3 с «глухоты» после хлопка
constexpr float kDcBlockerPole = 0.995f;

// INMP441 отдаёт 24 значащих бита в старших разрядах 32-битного слова.
std::int16_t convert_i2s_sample(std::int32_t raw) {
  return static_cast<std::int16_t>(raw >> 16);
}

float to_dbfs(float rms) {
  return 20.0f * std::log10(std::max(rms, 1.0f) / 32768.0f);
}

// Однополюсный фильтр, убирающий постоянное смещение сигнала.
class DcBlocker {
 public:
  float process(float x) {
    const float y = x - prev_x_ + kDcBlockerPole * prev_y_;
    prev_x_ = x;
    prev_y_ = y;
    return y;
  }

 private:
  float prev_x_ = 0.0f;
  float prev_y_ = 0.0f;
};

struct BlockStats {
  float rms = 0.0f;
  float peak = 0.0f;
};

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

  // --- Wi-Fi и UDP-сокет (шаг 9) ---
  int sock = -1;
  sockaddr_in dest = {};
  if (arcanum::wifi_connect_blocking(20000)) {
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    dest.sin_family = AF_INET;
    dest.sin_port = htons(CONFIG_ARCANUM_HOST_PORT);
    inet_pton(AF_INET, CONFIG_ARCANUM_HOST_IP, &dest.sin_addr);
    ESP_LOGI(kTag, "Стрим на %s:%d (node_id=%d, session_id=%d)", CONFIG_ARCANUM_HOST_IP,
             CONFIG_ARCANUM_HOST_PORT, CONFIG_ARCANUM_NODE_ID, CONFIG_ARCANUM_SESSION_ID);
    arcanum::ranging::start_service();  // дальномеры: слушает команды компьютера
  } else {
    ESP_LOGE(kTag, "Нет Wi-Fi: проверьте idf.py menuconfig -> Arcanum. Работаю без стрима.");
  }

  static AudioPacket packet;
  packet.header.magic = arcanum::net::kMagic;
  packet.header.protocol_version = arcanum::net::kProtocolVersion;
  packet.header.node_id = CONFIG_ARCANUM_NODE_ID;
  packet.header.channel_count = 1;
  packet.header.session_id = CONFIG_ARCANUM_SESSION_ID;
  packet.header.sample_count = kFramesPerBlock;
  std::uint32_t sequence = 0;
  std::uint64_t sample_index = 0;
  std::uint32_t send_errors = 0;

  static std::int32_t buffer[kFramesPerBlock * 2];  // стерео: L, R, L, R...
  DcBlocker dc;

  ESP_LOGI(kTag, "Калибровка шума ~1 с: молчите...");

  float calib_sum = 0.0f;
  int calib_blocks = 0;
  float noise_floor = 0.0f;
  int refractory = 0;
  int clap_count = 0;
  int report_blocks = 0;
  float report_peak = 0.0f;
  float report_sq = 0.0f;

  while (true) {
    std::size_t bytes_read = 0;
    if (i2s_channel_read(rx, buffer, sizeof(buffer), &bytes_read, portMAX_DELAY) != ESP_OK) {
      continue;
    }
    const std::size_t words = bytes_read / sizeof(std::int32_t);

    // L/R на GND -> микрофон в левом слоте (чётные слова).
    BlockStats block;
    double sum_sq = 0.0;
    std::size_t n = 0;
    for (std::size_t i = 0; i + 1 < words; i += 2) {
      const std::int16_t s = convert_i2s_sample(buffer[i]);
      if (n < kFramesPerBlock) packet.samples[n] = s;  // в сеть уходит «сырой» PCM16
      const float y = dc.process(static_cast<float>(s));
      sum_sq += static_cast<double>(y) * static_cast<double>(y);
      block.peak = std::max(block.peak, std::fabs(y));
      ++n;
    }
    if (n == 0) continue;
    block.rms = static_cast<float>(std::sqrt(sum_sq / static_cast<double>(n)));

    // Отправка блока: sequence +1 на пакет, first_sample_index +n на пакет.
    if (sock >= 0 && n == kFramesPerBlock) {
      packet.header.sequence = sequence++;
      packet.header.first_sample_index = sample_index;
      const int sent = sendto(sock, &packet, sizeof(packet), 0,
                              reinterpret_cast<const sockaddr*>(&dest), sizeof(dest));
      if (sent < 0) ++send_errors;
    }
    sample_index += n;

    // --- фаза 1: калибровка шума ---
    if (calib_blocks < kCalibrationBlocks) {
      calib_sum += block.rms;
      if (++calib_blocks == kCalibrationBlocks) {
        noise_floor = std::max(calib_sum / static_cast<float>(kCalibrationBlocks), 1.0f);
        ESP_LOGI(kTag, "Шум комнаты: rms=%.1f (%.1f dBFS). Хлопните!", noise_floor,
                 to_dbfs(noise_floor));
      }
      continue;
    }

    // --- фаза 2: детектор хлопков ---
    if (refractory > 0) {
      --refractory;
    } else if (block.rms > std::max(noise_floor * kOnsetRatio, kOnsetMinRms)) {
      ++clap_count;
      const std::uint32_t t_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
      ESP_LOGW(kTag, ">>> CLAP #%d  t=%u ms  peak=%.0f (%.1f dBFS)  rms=%.0f", clap_count,
               static_cast<unsigned>(t_ms), block.peak, to_dbfs(block.peak), block.rms);
      refractory = kRefractoryBlocks;
    }

    // --- периодический вывод уровня ---
    report_peak = std::max(report_peak, block.peak);
    report_sq += block.rms * block.rms;
    if (++report_blocks >= kBlocksPerReport) {
      const float rms = std::sqrt(report_sq / static_cast<float>(report_blocks));
      const float db = to_dbfs(rms);
      // шкала -90..0 dBFS -> 0..30 символов
      const int bar = std::clamp(static_cast<int>((db + 90.0f) / 3.0f), 0, 30);
      char bar_str[32];
      for (int i = 0; i < 30; ++i) bar_str[i] = i < bar ? '#' : '.';
      bar_str[30] = '\0';
      ESP_LOGI(kTag, "%6.1f dBFS [%s] rms=%7.1f peak=%6.0f pkts=%u err=%u", db, bar_str, rms,
               report_peak, static_cast<unsigned>(sequence), static_cast<unsigned>(send_errors));
      report_blocks = 0;
      report_peak = 0.0f;
      report_sq = 0.0f;
    }
  }
}
