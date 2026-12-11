#!/bin/bash
# compilar_v12.sh — Compila la portátil V12 (firmware final) para la ESP32 sin PlatformIO, con el mapa
# de la PCB y la CPU a 240 MHz, como V11.9 (entorno portatil_final). Requiere preparar.sh.
# Uso (desde la raíz del repo):  bash tools/compilar_esp32/compilar_v12.sh
# Otras opciones: DEFS="-D PA_INTERVALO_MIN=10" ... ; FCPU=80000000L para probar 80 MHz.
set -e
cd "$(dirname "$0")/../.."
ESP=/tmp/esp; CORE=$ESP/esp32-2.0.17/libraries
C="python3 tools/compilar_esp32/construir.py"
for n in Adafruit_SSD1306 Adafruit-GFX-Library Adafruit_BusIO; do
  mkdir -p $ESP/libsrc/$n/src
  for f in $ESP/$n/*.cpp $ESP/$n/*.c $ESP/$n/*.h; do [ -e "$f" ] && ln -sf "$f" $ESP/libsrc/$n/src/; done
done
OLED="$CORE/Wire $ESP/libsrc/Adafruit_SSD1306 $ESP/libsrc/Adafruit-GFX-Library $ESP/libsrc/Adafruit_BusIO $CORE/SPI"
PUROS="lib/cadena/cadena.cpp lib/estado/estado.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp
       lib/alarmas/alarmas.cpp lib/bloques/bloques.cpp lib/fragmentos/fragmentos.cpp lib/contratos/crc32.cpp
       lib/ecg_sintetico/ecg_sintetico.cpp lib/medicion_pa/medicion_pa.cpp lib/fsm_presion/fsm_presion.cpp
       lib/osc/osc.cpp lib/neumatica/neumatica.cpp lib/inflado_pi/inflado_pi.cpp lib/bateria/bateria.cpp
       lib/aviso/aviso.cpp lib/agenda_pa/agenda_pa.cpp lib/ui_alarma/ui_alarma.cpp lib/logger/logger.cpp
       lib/almacen/almacen.cpp lib/pool_bloques/pool_bloques.cpp lib/hist_emisor/hist_emisor.cpp"
INC="lib/cadena lib/estado lib/qrs lib/fc lib/calidad lib/alarmas lib/bloques lib/fragmentos lib/contratos
     lib/ecg_sintetico lib/logger lib/almacen lib/pool_bloques lib/medicion_pa lib/fsm_presion lib/osc lib/bateria
     lib/aviso lib/agenda_pa lib/ui_alarma lib/resumen lib/config lib/neumatica lib/inflado_pi lib/hist_emisor"
D="-D MAPA_PCB"; for d in $DEFS; do D="$D $d"; done
FCPU=${FCPU:-240000000L} $C portatil_v12 --src src/portatil_v12/main.cpp $PUROS --inc $INC \
   --lib $ESP/NimBLE-Arduino $CORE/SD $CORE/FS $OLED $D
