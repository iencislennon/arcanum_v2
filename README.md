# arcanum_v2

Прошивка узла A (ESP32 + микрофон INMP441), проверка микрофона.

Пины: SCK=GPIO26, WS=GPIO25, SD=GPIO33, L/R=GND, VDD=3V3, GND=GND.

## Windows: загрузить прошивку

Терминал ESP-IDF 5.3 (в VS Code: Ctrl+Shift+P → «ESP-IDF: Open ESP-IDF Terminal»).
`COM3` замените на свой порт из Диспетчера устройств.

```powershell
git clone https://github.com/iencislennon/arcanum_v2.git C:\esp\arcanum_v2
cd C:\esp\arcanum_v2\firmware\node_a
idf.py set-target esp32
idf.py -p COM3 flash monitor
```

Если зависает на `Connecting......`, зажмите BOOT на плате. Выход из монитора: Ctrl+].
В мониторе должны идти строки `min=... max=... rms=...`, при хлопке `rms` растёт.
