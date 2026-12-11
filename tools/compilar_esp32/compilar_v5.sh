#!/bin/bash
# compilar_v5.sh — Compila los cuatro programas V5 para la ESP32 sin PlatformIO (para el
# computador de un chat; en el PC se usa `pio run -e <entorno>`). Requiere preparar.sh.
# Uso (desde la raíz del repo):  bash tools/compilar_esp32/compilar_v5.sh [verif|presion|portatil|cuidador]
set -e
cd "$(dirname "$0")/../.."
ESP=/tmp/esp; CORE=$ESP/esp32-2.0.17/libraries
C="python3 tools/compilar_esp32/construir.py"

# Las librerías de Adafruit no tienen carpeta src/: se arma una con enlaces a sus fuentes
for n in Adafruit_SSD1306 Adafruit-GFX-Library Adafruit_BusIO; do
  mkdir -p $ESP/libsrc/$n/src
  for f in $ESP/$n/*.cpp $ESP/$n/*.c $ESP/$n/*.h; do [ -e "$f" ] && ln -sf "$f" $ESP/libsrc/$n/src/; done
done
OLED="$CORE/Wire $ESP/libsrc/Adafruit_SSD1306 $ESP/libsrc/Adafruit-GFX-Library $ESP/libsrc/Adafruit_BusIO $CORE/SPI"

PUROS_ECG="lib/cadena/cadena.cpp lib/estado/estado.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp
           lib/alarmas/alarmas.cpp lib/bloques/bloques.cpp lib/fragmentos/fragmentos.cpp lib/contratos/crc32.cpp
           lib/ecg_sintetico/ecg_sintetico.cpp"
PUROS_PA="lib/medicion_pa/medicion_pa.cpp lib/fsm_presion/fsm_presion.cpp lib/osc/osc.cpp"
INC="lib/cadena lib/estado lib/qrs lib/fc lib/calidad lib/alarmas lib/bloques lib/fragmentos lib/contratos
     lib/ecg_sintetico lib/logger lib/almacen lib/pool_bloques lib/medicion_pa lib/fsm_presion lib/osc lib/bateria
     lib/vibrador lib/ui_alarma lib/resumen lib/config"

que=${1:-todo}
if [ $que = todo ] || [ $que = verif ]; then
  $C verif_pines_v5 --src src/verif_pines_v5/main.cpp --lib $OLED
fi
if [ $que = todo ] || [ $que = presion ]; then
  $C prueba_presion_v5 --src src/prueba_presion_v5/main.cpp $PUROS_PA lib/bloques/bloques.cpp lib/contratos/crc32.cpp \
     --inc lib/medicion_pa lib/fsm_presion lib/osc lib/contratos lib/bloques --lib $OLED
fi
if [ $que = todo ] || [ $que = portatil ]; then
  $C portatil_v5 --src src/portatil_v5/main.cpp $PUROS_ECG $PUROS_PA lib/bateria/bateria.cpp lib/vibrador/vibrador.cpp \
     lib/ui_alarma/ui_alarma.cpp lib/logger/logger.cpp lib/almacen/almacen.cpp lib/pool_bloques/pool_bloques.cpp \
     --inc $INC --lib $ESP/NimBLE-Arduino $CORE/SD $CORE/FS $OLED
fi
if [ $que = todo ] || [ $que = cuidador ]; then
  $C cuidador_v5 --src src/cuidador_v5/main.cpp lib/bloques/bloques.cpp lib/fragmentos/fragmentos.cpp \
     lib/contratos/crc32.cpp lib/resumen/resumen.cpp \
     --inc lib/bloques lib/fragmentos lib/contratos lib/resumen \
     --lib $ESP/NimBLE-Arduino $CORE/WiFi $CORE/FS $CORE/LittleFS $ESP/AsyncTCP $ESP/ESPAsyncWebServer
fi
