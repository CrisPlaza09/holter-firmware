# Mediciones con la placa — guía para el lunes

Todo lo de esta guía ya está **compilado y enlazado** para ESP32 con el core
Arduino-ESP32 2.0.17 y NimBLE-Arduino 2.5.1 (el que instala `^2.1.0`). El firmware de medición
además se ejecutó en el emulador QEMU de Espressif (variante sintética): arranca, no se reinicia,
responde a los comandos y `tools/medir.py` lo captura y resume. Lo que **no** se pudo probar sin la
placa: tiempos reales, ADC, BLE y WiFi.

Puerto de la portátil: COM4. Cambiar `COM5` por el puerto real del nodo cuidador.

---

## 0. Antes de conectar nada (5 min)

```
pio test -e native                          # 7 suites, deben pasar todas
pio run -e medicion -e medicion_80 -e ble_tx -e ble_rx -e ble_rx_wifi -e prueba_qrs
```

Es la primera compilación con PlatformIO de estos entornos. Anotar la RAM y flash que informa
`pio run` al final de cada uno y compararla con lo que dio aquí:

| Entorno | Flash | RAM estática |
|---|---|---|
| prueba_qrs | 267 KiB | 23,1 KiB |
| medicion / medicion_80 | 274 KiB | 24,7 KiB |
| ble_tx | 583 KiB | 35,8 KiB |
| ble_rx | 589 KiB | 35,6 KiB |
| ble_rx_wifi | 990 KiB | 52,4 KiB |

Si `pio pkg list -e medicion` muestra un `framework-arduinoespressif32` distinto de 2.0.17, anotarlo:
los números pueden variar un poco, pero el código debería compilar igual.

## 1. Tiempos de cómputo y memoria a 240 MHz (≈ 5 min)

Electrodos puestos, persona quieta.

```
pio run -e medicion -t upload
python tools/medir.py --puerto COM4 --carpeta mediciones/cpu_240 --segundos 180 --comandos "60:r,120:r,175:p"
```

- `r` reinicia el detector y mide `cebar()` (queda una línea `#cebar … us`).
- `p` imprime los percentiles de `qrs_step()` (p50, p99, p99,9 y máximo).
- El resumen se imprime al final y queda en `mediciones/cpu_240/resumen.txt`.

**Qué mirar:** `qrs_step()` promedio y máximo; la peor muestra contra los 4000 µs de presupuesto;
la carga de CPU; `cebar` (si pasa de ~2 ms, conviene la solución en forma cerrada del traspaso);
`bloque ECG` (el CRC); `heap_min` y `stack_loop_libre` en la última línea `#mem`.

## 2. Lo mismo a 80 MHz (≈ 5 min)

```
pio run -e medicion_80 -t upload
python tools/medir.py --puerto COM4 --carpeta mediciones/cpu_80 --segundos 180 --comandos "60:r,175:p"
```

Confirma o refuta el supuesto de ARQUITECTURA §11 (80 MHz alcanza). Criterio razonable: la peor
muestra bajo ~25 % del presupuesto, porque en el firmware final se suman BLE, SD y presión.

> La frecuencia se fija al compilar y no en marcha: en el emulador, cambiarla con el programa
> corriendo provocó un reinicio por watchdog. Si en la placa `medicion_80` también se reinicia,
> anotarlo: es un hallazgo en sí.

## 3. Frecuencia de muestreo real y deriva (15 min, se puede dejar corriendo)

```
pio run -e medicion -t upload
python tools/medir.py --puerto COM4 --carpeta mediciones/deriva --segundos 900
```

El resumen calcula la fs real por regresión contra la hora del PC, en ppm y s/día. Referencia:
ARQUITECTURA §5 estima ~20 ppm (~1,7 s/día). El cero del promedio móvil en 50 Hz depende de
fs = 250,00 Hz: con 20 ppm el corrimiento es de 0,001 Hz, despreciable; con 1 % sería 0,5 Hz.

## 4. Capturas de calidad (con `prueba_qrs`, ≈ 20 min)

```
pio run -e prueba_qrs -t upload
python tools/guardar_qrs.py --puerto COM4 --carpeta capturas/movimiento_02 --segundos 40
```

| Captura | Qué hacer | Para qué |
|---|---|---|
| `reposo_02` | quieto 40 s | referencia |
| `movimiento_02` | quieto 10 s, moverse 10 s, **quieto 20 s** | recuperación de calidad |
| `electrodo_suelto_01` | soltar un electrodo 10 s y volver a ponerlo | alarma de electrodo, reinicio |
| `respiracion_profunda_01` | respirar lento y hondo | arritmia sinusal respiratoria |
| `caminar_01` | caminar en el lugar 30 s | umbrales de calidad y artefactos (el caso difícil) |

Después, cada una por el arnés (en el PC, cuando se quiera):

```
g++ -std=c++17 -O2 -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas -Ilib/contratos tools/arnes/arnes.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp lib/alarmas/alarmas.cpp -o arnes.exe
.\arnes.exe capturas\movimiento_02
```

## 5. Throughput BLE (≈ 20 min) — el mayor riesgo del proyecto

```
pio run -e ble_tx -t upload --upload-port COM4        # portátil
pio run -e ble_rx -t upload --upload-port COM5        # cuidador
python tools/medir.py --puerto COM5 --baudios 115200 --carpeta mediciones/ble_1m --segundos 60
```

Repetir cambiando la carpeta: `ble_5m`, `ble_10m`, `ble_pared`. Para la coexistencia con WiFi:
subir `ble_rx_wifi` al cuidador, conectar un celular a la red `Holter-Cuidador`
(clave `holter1234`) y medir `ble_1m_wifi`.

El resumen da kB/s de bloques **verificados** (CRC correcto), bloques con CRC malo, bloques
perdidos (saltos de `seq`), RSSI, MTU e intervalo de conexión, y cuánto tardaría la descarga de
50 MB. Supuesto sin medir hasta ahora: ~30 kB/s → ~28 min/día.

**Si no conecta:** el monitor serie del receptor muestra `#encontrado`, `#conectado mtu=…` o el
motivo. Si el MTU queda en 23, el throughput será muy bajo y hay que revisarlo antes de seguir.

## 5b. Flujo completo: portátil → cuidador → página (≈ 15 min)

```
pio run -e prueba_portatil -t upload --upload-port COM4
pio run -e prueba_cuidador -t uploadfs --upload-port COM5      # una vez: sube data/
pio run -e prueba_cuidador -t upload --upload-port COM5
```

Conectar el celular a la red `Holter-Cuidador` (clave `holter-g11`) y abrir `http://192.168.4.1`.
Con `-D PRUEBA_SINTETICA` en `prueba_portatil` se prueba sin electrodos.

| Qué hacer | Qué debería verse |
|---|---|
| Abrir la página | Traza de ECG, FC, "Señal válida", hora del equipo = hora del celular |
| Soltar un electrodo 10 s | "Electrodo desconectado"; a los ~5 s, alarma de electrodo, estado **ALARMA**, aviso rojo "ALARMA: Electrodo desconectado (sin confirmar)" y el LED **parpadea** (GPIO27 y el LED azul de la DevKit) |
| Tocar "Confirmar" | La alarma pasa a "confirmada", el aviso dice "(confirmada)" y el LED queda **fijo**; el monitor de la portátil muestra `confirmada la alarma N` |
| Reconectar el electrodo | Calidad "Calibrando detector" unos segundos y luego válida; ~5 s después la alarma pasa a "finalizada", el estado vuelve a "adquisición de ECG", el aviso desaparece y el LED se **apaga** |
| Recargar la página | Las alarmas siguen en la lista (historial del cuidador) |
| Alejarse hasta perder el enlace | "Buscando el dispositivo portátil…"; al volver se reconecta solo |
| Abrir "Reporte de la sesión" | Duración, cobertura (baja si hubo cortes), FC media/mín/máx, calidad, tendencia por minuto y la tabla de alarmas con el tiempo hasta la confirmación |
| "Descargar CSV por minuto" | Un archivo con una fila por minuto (sirve para el informe) |

Anotar los descartes (monitor de la portátil) y "perdidos"/"con error" de la página. La prueba
equivalente sin placas es `tools/probar_pagina` (`npm install` y `npm test`: prueba el dashboard y el reporte).

## 6. Energía (multímetro o medidor USB)

Consumo con `medicion` (solo adquisición), con `ble_tx` transmitiendo y en reposo con el enlace
abierto; repetir `medicion` contra `medicion_80`. Referencia: 55 mA del informe.

---

## Tabla para el informe

Cada resultado va asociado al requisito que respalda (recomendación de los profesores).

| Requisito | Magnitud | Valor medido | Método | Criterio | ¿Cumple? |
|---|---|---|---|---|---|
| ECG-1, EMB-1 | fs real y deriva del reloj | | medicion, 15 min contra el PC | ~20 ppm | |
| ECG-1 | Jitter (desviación del intervalo entre muestras) | | medicion | — | |
| ECG-3, ECG-4 | `qrs_step()` promedio / máximo (240 MHz) | | medicion, 180 s | ≪ 4000 µs | |
| ECG-4 | Peor muestra (ADC + QRS) | | medicion | < 25 % del período | |
| PWR-7 | Carga de CPU a 240 / 80 MHz | | medicion / medicion_80 | — | |
| ECG-4 | `cebar()` | | comando `r` | < 2 ms | |
| EMB-1 | CRC de un bloque ECG | | medicion (`bloque_us`) | — | |
| EMB-2 | RAM estática / heap mínimo | | `pio run` / `#mem` | — | |
| ECG-4 | Error de FC | | sintético / simulador | ±2 lpm | |
| ECG-5, OFF-4 | Falsos positivos por minuto al caminar | | caminar_01 + arnés | — | |
| ALM-2 | Tiempo hasta la alarma (FC alta / baja / pausa) | 7 s / 10 s / 3,6 s (sintético y reposo_01) | tiempo_alarma, arnés | < 10 s (referencia industrial) | |
| MON-3, MON-5 | Throughput BLE (1 m) | | ble_rx, 60 s | ≥ 30 kB/s | |
| MON-1, MON-3 | Throughput BLE con WiFi | | ble_rx_wifi | ≥ 0,7 kB/s en vivo (ECG + DETECTOR) | |
| MON-3, MON-4 | Alcance (5 m, 10 m, pared) y reconexión | | ble_rx, prueba_cuidador | sin pérdidas | |
| ALM-4, ALM-5 | Confirmación de alarma de ida y vuelta | | prueba_portatil + prueba_cuidador | llega el EV_ACK_ALARMA | |
| PWR-7 | Consumo y autonomía | | multímetro | 24 h | |
