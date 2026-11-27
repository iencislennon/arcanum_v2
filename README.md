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

## Шаг 9: стрим на компьютер по UDP

Wi-Fi 2.4 ГГц, плата и компьютер в одной сети. Настройки (в локальный `sdkconfig`, в git не попадают):

```powershell
idf.py menuconfig      # раздел «Arcanum»: SSID, пароль, IP компьютера, порт 5005
idf.py -p COM3 flash monitor
```

IP компьютера: `ipconfig` (Windows) или `ifconfig` (macOS). Брандмауэр должен пускать UDP 5005.

Проверка приёма (любой компьютер в сети, нужен C++-компилятор):

```bash
g++ -std=c++17 -I include tools/udp_check.cpp -o udp_check && ./udp_check 5005
```
```
node=1 session=1 seq=812 idx=207872 | пакетов/с=62 потеряно=0 скачков_idx=0 битых=0 | rms=14.2
```

62 пакета/с, потеряно 0, скачков_idx 0, rms растёт на хлопке: шаг 9 пройден.
Формат пакета: `include/arcanum/net/packet.hpp` (28 байт заголовок + 256 × PCM16).

## Шаг 10: запись WAV и тесты на компьютере

Без внешних библиотек (свои FFT, WAV, сокеты). Нужны только CMake и компилятор C++20.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/core_tests                      # 12 тестов: FFT, WAV, GCC-PHAT (сдвиги -8..8), пакеты
./build/record_wav 5005 10 recordings/capture.wav   # 10 с с платы A
```

## Шаги 40-50: ультразвук (HC-SR04)

**Подключение U1 к плате A** (питание датчика 5 В от VIN/USB, GND общий):

| HC-SR04 | ESP32 |
|---|---|
| TRIG | GPIO18 |
| ECHO | GPIO19 **через делитель** до 3,3 В (например 1 кОм от ECHO к GPIO19 и 2 кОм от GPIO19 к GND) |

Второй датчик платы по умолчанию: TRIG GPIO21, ECHO GPIO22 (тоже через делитель).
Раскладка по платам: A = U1, U2; B = U3, U4; C = U5, U6.

**Прошивка** (`idf.py menuconfig` → «Arcanum ranging»): порт 5006, индекс первого датчика
(A=1, B=3, C=5), число датчиков, пины. Для шагов 41-42 без компьютера включите
«Стендовый режим»: плата сама печатает `U1 1.423 m` или `U1 invalid` каждые 0,5 с.
В рабочей системе стендовый режим выключить.

**Компьютер.** В `config/system.json` впишите IP плат, в `config/room.json` положение и угол датчиков (шаг 46).

```bash
./build/range_cli ping U1 20     # шаги 42-43: 20 замеров, медиана; пишет recordings/range_measurements.jsonl
./build/range_cli scan 10 1      # шаги 48-50: 10 сканов U1..U6 раз в секунду
```

`scan` печатает строку на скан, событие `range_changed` (опора меняется после 3 сканов подряд
за порогом 0,15 м), дописывает `recordings/range_scans.jsonl` (история, ничего не затирается)
и перерисовывает `recordings/range_plan.svg` (план комнаты с лучами, шаг 47; открыть в браузере).

## Что должно быть в мониторе

```
ARCANUM NODE A READY
Калибровка шума ~1 с: молчите...
Шум комнаты: rms=12.3 (-68.5 dBFS). Хлопните!
 -66.0 dBFS [##########..................] rms=   15.1 peak=    60
>>> CLAP #1  t=5230 ms  peak=9800 (-10.5 dBFS)  rms=3100
```

Первую секунду после старта молчите: идёт калибровка шума. Хлопок = RMS блока
выше шума в 6 раз (и не меньше 200). Пороги: `kOnsetRatio`, `kOnsetMinRms` в `main.cpp`.
