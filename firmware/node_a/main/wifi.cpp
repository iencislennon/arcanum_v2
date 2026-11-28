#include "wifi.hpp"

#include "sdkconfig.h"

#if CONFIG_ARCANUM_TRANSPORT_WIFI  // в режиме USB-Serial Wi-Fi не нужен

#include <cstdint>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

namespace arcanum {
namespace {

constexpr char kTag[] = "arcanum-wifi";
constexpr EventBits_t kGotIpBit = BIT0;

EventGroupHandle_t g_events = nullptr;

void on_event(void*, esp_event_base_t base, std::int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    ESP_LOGW(kTag, "Wi-Fi отключился, пробую снова");
    xEventGroupClearBits(g_events, kGotIpBit);
    esp_wifi_connect();
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const auto* ev = static_cast<ip_event_got_ip_t*>(data);
    ESP_LOGI(kTag, "IP получен: " IPSTR, IP2STR(&ev->ip_info.ip));
    xEventGroupSetBits(g_events, kGotIpBit);
  }
}

}  // namespace

bool wifi_connect_blocking(int timeout_ms) {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);

  g_events = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_create_default_wifi_sta();

  wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));
  ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_event, nullptr));
  ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_event, nullptr));

  wifi_config_t cfg = {};
  std::strncpy(reinterpret_cast<char*>(cfg.sta.ssid), CONFIG_ARCANUM_WIFI_SSID,
               sizeof(cfg.sta.ssid) - 1);
  std::strncpy(reinterpret_cast<char*>(cfg.sta.password), CONFIG_ARCANUM_WIFI_PASSWORD,
               sizeof(cfg.sta.password) - 1);
  cfg.sta.threshold.authmode =
      CONFIG_ARCANUM_WIFI_PASSWORD[0] != '\0' ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
  ESP_ERROR_CHECK(esp_wifi_start());
  esp_wifi_set_ps(WIFI_PS_NONE);  // без энергосбережения: меньше задержек и потерь

  ESP_LOGI(kTag, "Подключаюсь к \"%s\"...", CONFIG_ARCANUM_WIFI_SSID);
  const EventBits_t bits =
      xEventGroupWaitBits(g_events, kGotIpBit, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms));
  return (bits & kGotIpBit) != 0;
}

}  // namespace arcanum

#endif  // CONFIG_ARCANUM_TRANSPORT_WIFI
