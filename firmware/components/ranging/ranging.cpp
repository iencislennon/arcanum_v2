#include "ranging.hpp"

#include <cstdint>
#include <cstring>

#include "arcanum/net/range_packet.hpp"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

namespace arcanum {
namespace ranging {
namespace {

constexpr char kTag[] = "arcanum-range";
constexpr int kMaxSensors = 2;
constexpr int kEchoTimeoutMs = 35;  // HC-SR04 без цели держит ECHO ~38 мс -> считаем invalid

struct Sensor {
  std::uint8_t index;
  gpio_num_t trig;
  gpio_num_t echo;
  volatile std::int64_t t_rise;
  volatile std::int64_t t_fall;
  volatile TaskHandle_t waiter;
};

Sensor g_sensors[kMaxSensors];
int g_count = 0;

// Фронты ECHO ловим прерыванием, чтобы Wi-Fi и I2S не портили измерение времени.
void IRAM_ATTR echo_isr(void* arg) {
  auto* s = static_cast<Sensor*>(arg);
  const std::int64_t now = esp_timer_get_time();
  if (gpio_get_level(s->echo)) {
    s->t_rise = now;
  } else {
    s->t_fall = now;
    BaseType_t woken = pdFALSE;
    if (s->waiter != nullptr) vTaskNotifyGiveFromISR(s->waiter, &woken);
    if (woken) portYIELD_FROM_ISR();
  }
}

void setup_sensor(Sensor& s, int index, int trig, int echo) {
  s.index = static_cast<std::uint8_t>(index);
  s.trig = static_cast<gpio_num_t>(trig);
  s.echo = static_cast<gpio_num_t>(echo);
  s.t_rise = 0;
  s.t_fall = 0;
  s.waiter = nullptr;

  gpio_config_t out = {};
  out.pin_bit_mask = 1ULL << trig;
  out.mode = GPIO_MODE_OUTPUT;
  ESP_ERROR_CHECK(gpio_config(&out));
  gpio_set_level(s.trig, 0);

  gpio_config_t in = {};
  in.pin_bit_mask = 1ULL << echo;
  in.mode = GPIO_MODE_INPUT;
  in.pull_down_en = GPIO_PULLDOWN_ENABLE;
  in.intr_type = GPIO_INTR_ANYEDGE;
  ESP_ERROR_CHECK(gpio_config(&in));
  ESP_ERROR_CHECK(gpio_isr_handler_add(s.echo, echo_isr, &s));
}

// Одно измерение: TRIG 10 мкс -> длительность ECHO. echo_us=0 при timeout.
std::uint32_t measure_echo_us(Sensor& s) {
  s.t_rise = 0;
  s.t_fall = 0;
  s.waiter = xTaskGetCurrentTaskHandle();
  ulTaskNotifyTake(pdTRUE, 0);  // сбросить старое уведомление

  gpio_set_level(s.trig, 0);
  esp_rom_delay_us(2);
  gpio_set_level(s.trig, 1);
  esp_rom_delay_us(10);
  gpio_set_level(s.trig, 0);

  const bool got = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kEchoTimeoutMs)) != 0;
  s.waiter = nullptr;
  if (!got || s.t_rise == 0 || s.t_fall <= s.t_rise) return 0;
  return static_cast<std::uint32_t>(s.t_fall - s.t_rise);
}

Sensor* find_sensor(std::uint8_t index) {
  for (int i = 0; i < g_count; ++i) {
    if (g_sensors[i].index == index) return &g_sensors[i];
  }
  return nullptr;
}

std::uint32_t uptime_ms() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }

void log_measurement(const Sensor& s, std::uint32_t echo_us) {
  if (net::echo_us_in_range(echo_us)) {
    ESP_LOGI(kTag, "U%d %.3f m (echo %u us)", s.index, net::distance_m_from_echo_us(echo_us),
             static_cast<unsigned>(echo_us));
  } else {
    ESP_LOGW(kTag, "U%d invalid (echo %u us)", s.index, static_cast<unsigned>(echo_us));
  }
}

void service_task(void*) {
  const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(CONFIG_ARCANUM_RANGE_PORT);
  if (sock < 0 || bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
    ESP_LOGE(kTag, "не удалось занять UDP-порт %d", CONFIG_ARCANUM_RANGE_PORT);
    vTaskDelete(nullptr);
    return;
  }
#if CONFIG_ARCANUM_RANGE_BENCH
  timeval tv = {};
  tv.tv_sec = 0;
  tv.tv_usec = 500 * 1000;
  setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  ESP_LOGW(kTag, "СТЕНДОВЫЙ РЕЖИМ: измеряю сам каждые 0.5 с");
#endif
  ESP_LOGI(kTag, "Дальномеры: %d шт., слушаю UDP :%d", g_count, CONFIG_ARCANUM_RANGE_PORT);

  while (true) {
    net::RangeCommand cmd;
    sockaddr_in from = {};
    socklen_t from_len = sizeof(from);
    const int len = recvfrom(sock, &cmd, sizeof(cmd), 0, reinterpret_cast<sockaddr*>(&from), &from_len);

#if CONFIG_ARCANUM_RANGE_BENCH
    if (len < 0) {  // таймаут приёма
      for (int i = 0; i < g_count; ++i) log_measurement(g_sensors[i], measure_echo_us(g_sensors[i]));
      continue;
    }
#endif
    if (len != static_cast<int>(sizeof(cmd)) || cmd.magic != net::kRangeMagic ||
        cmd.version != net::kRangeProtocolVersion || cmd.type != net::kRangeCommandType) {
      continue;
    }

    net::RangeResult res = {};
    res.magic = net::kRangeMagic;
    res.version = net::kRangeProtocolVersion;
    res.type = net::kRangeResultType;
    res.sensor_index = cmd.sensor_index;
    res.request_id = cmd.request_id;

    Sensor* s = find_sensor(cmd.sensor_index);
    if (s == nullptr) {
      res.flags = net::kRangeFlagUnknownSensor;
    } else {
      res.echo_us = measure_echo_us(*s);
      res.flags = net::echo_us_in_range(res.echo_us) ? net::kRangeFlagValid : 0;
      log_measurement(*s, res.echo_us);
    }
    res.node_uptime_ms = uptime_ms();
    sendto(sock, &res, sizeof(res), 0, reinterpret_cast<sockaddr*>(&from), from_len);
  }
}

}  // namespace

void start_service() {
  const esp_err_t isr = gpio_install_isr_service(0);
  if (isr != ESP_OK && isr != ESP_ERR_INVALID_STATE) ESP_ERROR_CHECK(isr);  // уже установлен: ок

  setup_sensor(g_sensors[0], CONFIG_ARCANUM_RANGE_FIRST_SENSOR_INDEX, CONFIG_ARCANUM_RANGE_TRIG1,
               CONFIG_ARCANUM_RANGE_ECHO1);
  g_count = 1;
#if CONFIG_ARCANUM_RANGE_SENSOR_COUNT >= 2
  setup_sensor(g_sensors[1], CONFIG_ARCANUM_RANGE_FIRST_SENSOR_INDEX + 1, CONFIG_ARCANUM_RANGE_TRIG2,
               CONFIG_ARCANUM_RANGE_ECHO2);
  g_count = 2;
#endif
  xTaskCreate(service_task, "range", 4096, nullptr, 6, nullptr);
}

}  // namespace ranging
}  // namespace arcanum
