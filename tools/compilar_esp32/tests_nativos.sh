#!/bin/bash
# tests_nativos.sh — Corre los tests de test/ con g++ y Unity, SIN PlatformIO (para el computador
# de un chat, donde el registro de PlatformIO no responde). En el PC: `pio test -e native`.
# Uso (desde la raíz del repo):  bash tools/compilar_esp32/tests_nativos.sh [test_x ...]
# Requiere Unity en /tmp/unity:  git clone --depth 1 https://github.com/ThrowTheSwitch/Unity.git /tmp/unity
set -e
cd "$(dirname "$0")/../.."
UNITY=${UNITY:-/tmp/unity/src}
PUROS="config alarmas almacen bateria bloques bomba cadena calidad contratos ecg_sintetico fc fragmentos estado intervalos deposito cronologia hist_emisor sincro informe modo_cuidador
       fsm_presion medicion_pa osc qrs resumen ui_alarma vibrador inflado_pi neumatica brazalete_sim aviso agenda_pa"
SRC=""; INC="-I$UNITY"
for m in $PUROS; do
  [ -d lib/$m ] || continue
  INC="$INC -Ilib/$m"
  for f in lib/$m/*.cpp; do [ -e "$f" ] && SRC="$SRC $f"; done
done
mkdir -p /tmp/tests_nativos
gcc -c -O1 -DUNITY_INCLUDE_DOUBLE $UNITY/unity.c -o /tmp/tests_nativos/unity.o -I$UNITY
lista=${@:-$(ls test)}
total=0; fallas=0
for t in $lista; do
  exe=/tmp/tests_nativos/$t
  g++ -std=c++17 -O1 -Wall -DUNITY_INCLUDE_DOUBLE $INC test/$t/*.cpp $SRC /tmp/tests_nativos/unity.o -o $exe -lm
  if out=$($exe); then estado=ok; else estado=FALLA; fi
  linea=$(echo "$out" | grep -E "^[0-9]+ Tests" | tail -1)
  n=$(echo "$linea" | awk '{print $1}'); f=$(echo "$linea" | awk '{print $3}')
  total=$((total + ${n:-0})); fallas=$((fallas + ${f:-1}))
  printf "%-22s %-6s %s\n" "$t" "$estado" "$linea"
  [ $estado = ok ] || echo "$out" | grep -E "FAIL" | head -20
done
echo "Total: $total tests, $fallas fallas"
[ $fallas -eq 0 ]
