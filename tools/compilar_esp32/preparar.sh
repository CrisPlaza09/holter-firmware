#!/bin/bash
# preparar.sh — Instala, desde GitHub, lo necesario para compilar el firmware para ESP32 SIN
# PlatformIO (para entornos donde el registro de PlatformIO no es accesible, p. ej. el
# computador de un chat). Mismas versiones que instala `platform = espressif32`:
#   core Arduino-ESP32 2.0.17, compilador xtensa-esp32 esp-2021r2-patch5 (gcc 8.4),
#   NimBLE-Arduino 2.5.1, AsyncTCP 3.5.0, ESPAsyncWebServer 3.12.1,
#   Adafruit_SSD1306 2.5.13, Adafruit GFX 1.11.11 y Adafruit BusIO 1.16.2 (V5, OLED).
# Uso: bash tools/compilar_esp32/preparar.sh      (≈ 350 MB; tarda unos minutos)
# Después:
#   python3 tools/compilar_esp32/construir.py prueba_portatil --src src/prueba_portatil/main.cpp \
#       lib/cadena/cadena.cpp lib/estado/estado.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp \
#       lib/alarmas/alarmas.cpp lib/bloques/bloques.cpp lib/fragmentos/fragmentos.cpp lib/contratos/crc32.cpp \
#       lib/ecg_sintetico/ecg_sintetico.cpp \
#       --inc lib/cadena lib/estado lib/qrs lib/fc lib/calidad lib/alarmas lib/bloques lib/fragmentos \
#             lib/contratos lib/ecg_sintetico --lib /tmp/esp/NimBLE-Arduino
#   (para el cuidador agregar --lib con WiFi, FS y LittleFS del core, AsyncTCP y ESPAsyncWebServer;
#    FCPU=80000000L antes del comando compila a 80 MHz; -D X agrega definiciones)
# construir.py compila el core, enlaza un .elf real e informa flash y RAM estática. No sube a la placa.
set -e
mkdir -p /tmp/esp && cd /tmp/esp
echo "Descargando el compilador y el core (en segundo plano, puede tardar)…"
curl -sL -o gcc.tgz https://github.com/espressif/crosstool-NG/releases/download/esp-2021r2-patch5/xtensa-esp32-elf-gcc8_4_0-esp-2021r2-patch5-linux-amd64.tar.gz &
curl -sL -o core.zip https://github.com/espressif/arduino-esp32/releases/download/2.0.17/esp32-2.0.17.zip &
wait
tar xzf gcc.tgz
unzip -q -o core.zip "esp32-2.0.17/cores/*" "esp32-2.0.17/libraries/*" "esp32-2.0.17/variants/esp32/*" \
      "esp32-2.0.17/tools/sdk/esp32/*" "esp32-2.0.17/tools/partitions/*" "esp32-2.0.17/tools/gen_esp32part.py" \
      "esp32-2.0.17/platform.txt" "esp32-2.0.17/boards.txt"
git clone -q --depth 1 --branch 2.5.1 https://github.com/h2zero/NimBLE-Arduino.git
git clone -q --depth 1 --branch v3.5.0 https://github.com/ESP32Async/AsyncTCP.git
git clone -q --depth 1 --branch v3.12.1 https://github.com/ESP32Async/ESPAsyncWebServer.git
# V5: OLED SSD1306 (Adafruit_SSD1306 + Adafruit GFX + Adafruit BusIO)
git clone -q --depth 1 --branch 2.5.13 https://github.com/adafruit/Adafruit_SSD1306.git
git clone -q --depth 1 --branch 1.11.11 https://github.com/adafruit/Adafruit-GFX-Library.git
git clone -q --depth 1 --branch 1.16.2 https://github.com/adafruit/Adafruit_BusIO.git
./xtensa-esp32-elf/bin/xtensa-esp32-elf-g++ --version | head -1
echo "Listo. Probar con: python3 tools/compilar_esp32/construir.py prueba_qrs --src src/prueba_qrs/main.cpp lib/qrs/qrs.cpp lib/ecg_sintetico/ecg_sintetico.cpp --inc lib/qrs lib/ecg_sintetico"
