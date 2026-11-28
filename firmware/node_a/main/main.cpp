// Node A: два INMP441 на одной шине I2S (шаги 5-13 плана).
// Пины: SCK=GPIO26, WS=GPIO25, SD=GPIO33 (общий для обоих микрофонов).
// M1: L/R -> GND (левый слот, чётные слова). M2: L/R -> 3V3 (правый слот, нечётные слова).
//
// Что делает:
//   1. ~1 с после старта меряет шум комнаты (молчите!) отдельно для каждого микрофона.
//   2. Каждые ~0.5 с печатает уровень M1 и M2 в dBFS.
//   3. Резкий скачок громкости над шумом = хлопок: печатает CLAP с пиком каждого канала.
//   4. Шлёт «сырой» PCM16 на компьютер: стерео чередованием M1, M2, M1, M2...
//      Канал (USB-Serial или Wi-Fi) выбирается в menuconfig -> Arcanum.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "arcanum/net/packet.hpp"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "transport.hpp"

namespace {

constexpr char kTag[] = "arcanum-a";

constexpr gpio_num_t kPinBclk = GPIO_NUM_26;
constexpr gpio_num_t kPinWs = GPIO_NUM_25;
constexpr gpio_num_t kPinDin = GPIO_NUM_33;

constexpr std::uint32_t kSampleRateHz = 16000;
constexpr std::size_t kFramesPerBlock = 256;  // 16 мс
constexpr int kChannels = CONFIG_ARCANUM_MIC_COUNT;
constexpr int kCalibrationBlocks = 62;        // ~1 с
constexpr int kBlocksPerReport = 31;          // ~0.5 с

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

struct AudioPacket {
  arcanum::net::PacketHeader header;
  std::int16_t samples[kFramesPerBlock * kChannels];  // M1, M2, M1, M2...
};

struct ChannelState {
  DcBlocker dc;
  float block_sq = 0.0f;   // сумма квадратов в текущем блоке
  float block_peak = 0.0f;
  float calib_sum = 0.0f;
  float noise_floor = 1.0f;
  float report_sq = 0.0f;
  float report_peak = 0.0f;
};

// Самопроверка проводки до запуска I2S (тактов ещё нет, микрофоны молчат, SD у них отключён).
// Пин читается дважды: с подтяжкой к земле и с подтяжкой к питанию.
//   0 и 1  -> пин свободен (так и должно быть);
//   1 и 1  -> пин замкнут на +3.3 В (провод не в тот ряд?);
//   0 и 0  -> пин замкнут на GND.
void check_pin(gpio_num_t pin, const char* name) {
  gpio_reset_pin(pin);
  gpio_set_direction(pin, GPIO_MODE_INPUT);
  gpio_set_pull_mode(pin, GPIO_PULLDOWN_ONLY);
  vTaskDelay(pdMS_TO_TICKS(5));
  const int low = gpio_get_level(pin);
  gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
  vTaskDelay(pdMS_TO_TICKS(5));
  const int high = gpio_get_level(pin);
  gpio_set_pull_mode(pin, GPIO_FLOATING);
  const char* verdict = (low == 0 && high == 1) ? "свободен, ок"
                        : (low == 1 && high == 1) ? "ЗАМКНУТ НА +3.3 В"
                        : (low == 0 && high == 0) ? "ЗАМКНУТ НА GND"
                                                  : "странно (тянется против подтяжек)";
  if (low == 0 && high == 1) {
    ESP_LOGI(kTag, "проводка %s: вниз=%d вверх=%d -> %s", name, low, high, verdict);
  } else {
    ESP_LOGE(kTag, "проводка %s: вниз=%d вверх=%d -> %s", name, low, high, verdict);
  }
}

}  // namespace

extern "C" void app_main() {
  arcanum::transport::init();
  ESP_LOGI(kTag, "ARCANUM NODE A READY (микрофонов: %d, канал: %s)", kChannels,
           arcanum::transport::name());

  check_pin(kPinBclk, "SCK/GPIO26");
  check_pin(kPinWs, "WS/GPIO25");
  check_pin(kPinDin, "SD/GPIO33");

  i2s_chan_handle_t rx = nullptr;
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.dma_desc_num = 8;      // 8 x 256 кадров = 128 мс запаса, если передача задержится
  chan_cfg.dma_frame_num = 256;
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
  // Даташит INMP441: в «чужом» слоте SD в высокоимпедансном состоянии, нужна подтяжка
  // к земле (~100 кОм). Внутренняя подтяжка ESP32 (~45 кОм) делает линию предсказуемой:
  // если микрофон не отвечает, читаются нули, а не случайные единицы.
  gpio_pulldown_en(kPinDin);
  ESP_ERROR_CHECK(i2s_channel_enable(rx));

  static AudioPacket packet;
  packet.header.magic = arcanum::net::kMagic;
  packet.header.protocol_version = arcanum::net::kProtocolVersion;
  packet.header.node_id = CONFIG_ARCANUM_NODE_ID;
  packet.header.channel_count = kChannels;
  packet.header.session_id = CONFIG_ARCANUM_SESSION_ID;
  packet.header.sample_count = kFramesPerBlock;
  std::uint32_t sequence = 0;
  std::uint64_t sample_index = 0;

  static std::int32_t buffer[kFramesPerBlock * 2];  // I2S всегда стерео: L, R, L, R...
  ChannelState ch[kChannels];

  ESP_LOGI(kTag, "Калибровка шума ~1 с: молчите...");

  int calib_blocks = 0;
  int refractory = 0;
  int clap_count = 0;
  int report_blocks = 0;

  while (true) {
    std::size_t bytes_read = 0;
    if (i2s_channel_read(rx, buffer, sizeof(buffer), &bytes_read, portMAX_DELAY) != ESP_OK) {
      continue;
    }
    const std::size_t frames = bytes_read / (2 * sizeof(std::int32_t));
    if (frames == 0) continue;

    for (auto& c : ch) {
      c.block_sq = 0.0f;
      c.block_peak = 0.0f;
    }
    for (std::size_t f = 0; f < frames; ++f) {
      for (int k = 0; k < kChannels; ++k) {
        const std::int16_t s = convert_i2s_sample(buffer[2 * f + k]);  // k=0 левый, k=1 правый
        if (f < kFramesPerBlock) packet.samples[f * kChannels + k] = s;  // на компьютер «сырой» PCM16
        const float y = ch[k].dc.process(static_cast<float>(s));
        ch[k].block_sq += y * y;
        ch[k].block_peak = std::max(ch[k].block_peak, std::fabs(y));
      }
    }

    // Отправка блока: sequence +1 на пакет, first_sample_index +frames на пакет.
    if (frames == kFramesPerBlock) {
      packet.header.sequence = sequence++;
      packet.header.first_sample_index = sample_index;
      arcanum::transport::send(&packet, sizeof(packet));
    }
    sample_index += frames;

    float block_rms[kChannels];
    for (int k = 0; k < kChannels; ++k) {
      block_rms[k] = std::sqrt(ch[k].block_sq / static_cast<float>(frames));
    }

    // Шаг 8 плана: раз в ~5 с показать сырые 32-битные слова. У живого INMP441 младшие
    // 8 бит нулевые, а старшие 24 меняются; 0xFFFFFFFF или 0x00000000 везде = нет данных.
    if (sequence % 312 == 1) {
      ESP_LOGI(kTag, "raw L(M1): %08lx %08lx %08lx %08lx | R(M2): %08lx %08lx %08lx %08lx",
               (unsigned long)buffer[0], (unsigned long)buffer[2], (unsigned long)buffer[4],
               (unsigned long)buffer[6], (unsigned long)buffer[1], (unsigned long)buffer[3],
               (unsigned long)buffer[5], (unsigned long)buffer[7]);
    }

    // --- фаза 1: калибровка шума ---
    if (calib_blocks < kCalibrationBlocks) {
      for (int k = 0; k < kChannels; ++k) ch[k].calib_sum += block_rms[k];
      if (++calib_blocks == kCalibrationBlocks) {
        for (int k = 0; k < kChannels; ++k) {
          ch[k].noise_floor =
              std::max(ch[k].calib_sum / static_cast<float>(kCalibrationBlocks), 1.0f);
          ESP_LOGI(kTag, "Шум M%d: rms=%.1f (%.1f dBFS)", k + 1, ch[k].noise_floor,
                   to_dbfs(ch[k].noise_floor));
        }
        ESP_LOGI(kTag, "Готово. Хлопните!");
      }
      continue;
    }

    // --- фаза 2: детектор хлопков (по любому каналу) ---
    if (refractory > 0) {
      --refractory;
    } else {
      bool onset = false;
      for (int k = 0; k < kChannels; ++k) {
        if (block_rms[k] > std::max(ch[k].noise_floor * kOnsetRatio, kOnsetMinRms)) onset = true;
      }
      if (onset) {
        ++clap_count;
        const std::uint32_t t_ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
        if (kChannels == 2) {
          ESP_LOGW(kTag, ">>> CLAP #%d t=%u ms  M1 peak=%.0f (%.1f dBFS)  M2 peak=%.0f (%.1f dBFS)",
                   clap_count, static_cast<unsigned>(t_ms), ch[0].block_peak,
                   to_dbfs(ch[0].block_peak), ch[kChannels - 1].block_peak,
                   to_dbfs(ch[kChannels - 1].block_peak));
        } else {
          ESP_LOGW(kTag, ">>> CLAP #%d t=%u ms  peak=%.0f (%.1f dBFS)", clap_count,
                   static_cast<unsigned>(t_ms), ch[0].block_peak, to_dbfs(ch[0].block_peak));
        }
        refractory = kRefractoryBlocks;
      }
    }

    // --- периодический вывод уровня ---
    for (int k = 0; k < kChannels; ++k) {
      ch[k].report_sq += block_rms[k] * block_rms[k];
      ch[k].report_peak = std::max(ch[k].report_peak, ch[k].block_peak);
    }
    if (++report_blocks >= kBlocksPerReport) {
      const float rms1 = std::sqrt(ch[0].report_sq / static_cast<float>(report_blocks));
      if (kChannels == 2) {
        const float rms2 = std::sqrt(ch[kChannels - 1].report_sq / static_cast<float>(report_blocks));
        ESP_LOGI(kTag, "M1 %6.1f dBFS rms=%6.1f peak=%5.0f | M2 %6.1f dBFS rms=%6.1f peak=%5.0f | pkts=%u err=%u",
                 to_dbfs(rms1), rms1, ch[0].report_peak, to_dbfs(rms2), rms2,
                 ch[kChannels - 1].report_peak, static_cast<unsigned>(sequence),
                 static_cast<unsigned>(arcanum::transport::errors()));
      } else {
        ESP_LOGI(kTag, "M1 %6.1f dBFS rms=%6.1f peak=%5.0f | pkts=%u err=%u", to_dbfs(rms1), rms1,
                 ch[0].report_peak, static_cast<unsigned>(sequence),
                 static_cast<unsigned>(arcanum::transport::errors()));
      }
      for (auto& c : ch) {
        c.report_sq = 0.0f;
        c.report_peak = 0.0f;
      }
      report_blocks = 0;
    }
  }
}
