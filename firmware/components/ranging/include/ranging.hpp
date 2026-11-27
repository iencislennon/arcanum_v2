#pragma once

namespace arcanum {
namespace ranging {

// Настраивает пины HC-SR04 из menuconfig и запускает задачу, которая слушает
// UDP RangeCommand и отвечает RangeResult. Вызывать после получения IP.
void start_service();

}  // namespace ranging
}  // namespace arcanum
