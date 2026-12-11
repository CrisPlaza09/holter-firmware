#!/bin/bash
# compilar_pcb.sh — Compila para la ESP32 (sin PlatformIO) la portátil V7 y el programa de banco
# verif_pines con los DOS mapas de pines (protoboard y -D MAPA_PCB). Requiere preparar.sh.
# Uso (desde la raíz del repo):  bash tools/compilar_esp32/compilar_pcb.sh
set -e
cd "$(dirname "$0")/../.."
ESP=/tmp/esp; CORE=$ESP/esp32-2.0.17/libraries
C="python3 tools/compilar_esp32/construir.py"
for n in Adafruit_SSD1306 Adafruit-GFX-Library Adafruit_BusIO; do
  mkdir -p $ESP/libsrc/$n/src
  for f in $ESP/$n/*.cpp $ESP/$n/*.c $ESP/$n/*.h; do [ -e "$f" ] && ln -sf "$f" $ESP/libsrc/$n/src/; done
done
OLED="$CORE/Wire $ESP/libsrc/Adafruit_SSD1306 $ESP/libsrc/Adafruit-GFX-Library $ESP/libsrc/Adafruit_BusIO $CORE/SPI"
for mapa in protoboard pcb; do
  D=""; [ $mapa = pcb ] && D="-D MAPA_PCB"
  echo "== verif_pines ($mapa)"
  $C verif_pines_$mapa --src src/verif_pines_v5/main.cpp --inc lib/config --lib $OLED $D
  echo "== portatil_v7 ($mapa)"
  DEFS="$D" bash tools/compilar_esp32/compilar_v7.sh portatil
done
