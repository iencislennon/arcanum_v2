#pragma once

namespace arcanum {

// Подключает ESP32 к Wi-Fi (SSID/пароль из menuconfig -> Arcanum).
// Блокирует до получения IP или до таймаута. true = IP получен.
bool wifi_connect_blocking(int timeout_ms);

}  // namespace arcanum
