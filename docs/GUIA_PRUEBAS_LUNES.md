# Holter v3 — Guía de pruebas con la placa (lunes)

Proyecto II, IEE2913 (PUC), Grupo 11 · Documento para el chat que guía las pruebas en vivo.

## 0. Para el chat que lea esto

**Contexto.** El firmware v3 (`holter_v3.zip`) está escrito y verificado en el PC: 97 tests
nativos con sanitizadores, pruebas de mutación, reinyección de una captura real (`reposo_01`),
páginas probadas con un navegador simulado, y **todo compilado para ESP32** (core Arduino-ESP32
2.0.17, NimBLE 2.5.1, AsyncWebServer 3.12.1) con un compilador instalado desde GitHub. Pero
**nada de v3 ha corrido en la placa**: esta sesión es la primera. Los tiempos, el ADC, el BLE, el
WiFi y el consumo solo se conocen después de hoy.

**Cómo trabajar hoy:**

1. Una prueba a la vez, en el orden de la sección 2 (va de mayor a menor riesgo).
2. Antes de cada prueba: decir en una línea qué se mide, para qué requisito, y dar los comandos exactos.
3. Cris corre los comandos y pega la salida (o el `resumen.txt`). El chat la interpreta con los
   **criterios de la prueba** (sección 3), dice si está bien, qué anotar en la tabla (sección 5)
   y qué sigue.
4. Si algo falla: primero diagnosticar con la salida (sección 4) antes de proponer cambios de
   código. Si hay que corregir código, **compilarlo para ESP32 antes de pedirle a Cris que lo
   suba** (sección 6) y entregar el cambio completo en el chat.
5. Ser honesto con lo que no se puede concluir: si un número no alcanza para decidir, decirlo.
6. Al final: completar la tabla de resultados y resumir las decisiones que salen de las mediciones.

**Archivos de referencia:** `holter_v3.zip` (código completo; `MEDICIONES_LUNES.md` en la raíz),
`docs/GUIA_CODIGO.md` (qué hace cada módulo), y en el conocimiento del proyecto `contratos.h` y
`ARQUITECTURA.md` (actualizados a v3).

**Datos fijos:** Windows, VSCode + PlatformIO, proyecto en `D:\u\semestre10\capstone\holter`.
Portátil en **COM4**, cuidador en **COM5** (confirmar con `pio device list`).
Velocidades: `prueba_qrs` y `medicion` a **921600**; `ble_*` y `prueba_*` a **115200**.

---

## 1. Antes de empezar

### 1.1 Preparación del PC

```
pio test -e native
pio run -e prueba_qrs -e medicion -e medicion_80 -e ble_tx -e ble_rx -e ble_rx_wifi -e prueba_portatil -e prueba_cuidador
pip install pyserial numpy matplotlib
```

Deben pasar las 10 suites de tests. Referencia de compilación (lo que dio el compilador desde
GitHub; PlatformIO puede diferir un poco):

| Entorno | Flash | RAM estática |
|---|---|---|
| prueba_qrs | ~267 KiB | ~23 KiB |
| medicion | ~274 KiB | ~25 KiB |
| ble_tx / ble_rx | ~583 / ~589 KiB | ~36 KiB |
| prueba_portatil | ~602 KiB | ~44 KiB |
| prueba_cuidador | ~1108 KiB | ~77 KiB |

Es la **primera compilación real con PlatformIO** de estos entornos. Si alguno falla, anotar el
error completo y seguir con los demás. Anotar también la versión instalada:
`pio pkg list -e prueba_cuidador` (framework-arduinoespressif32 debería ser 2.0.17; NimBLE 2.x).

### 1.2 Seguridad (obligatorio)

Mientras una persona tenga electrodos puestos, **el notebook debe estar desenchufado del
cargador** (funcionando con batería). El USB une la placa al PC; con el PC enchufado a la red,
queda un camino a tierra de red a través de la persona. Es lo que prohíbe PWR-4.

### 1.3 Materiales

Dos ESP32 con cables USB de datos, electrodos de repuesto, celular, multímetro o medidor USB,
huincha, hoja de notas. Opcional: LED + 330 Ω en GPIO27 (si no, sirve el LED azul de la DevKit).

---

## 2. Secuencia de pruebas (~2,5 h)

| # | Prueba | Requisitos | Tiempo |
|---|---|---|---|
| A | Throughput BLE | MON-3, MON-5 | 25 min |
| B | Flujo completo portátil → cuidador → página | MON-1…4, ALM-4, ALM-5, EMB-5 | 25 min |
| C | Tiempos de cómputo y memoria (240 y 80 MHz) | ECG-4, EMB-2, PWR-7 | 15 min |
| D | Capturas de señal | ECG-4, ECG-5, OFF-4 | 25 min |
| E | Deriva del reloj | ECG-1, EMB-1 | 15 min (desatendida) |
| F | Consumo | PWR-7 | 15 min |

---

## 3. Las pruebas

### A. Throughput BLE — el mayor riesgo del proyecto

```
pio run -e ble_tx -t upload --upload-port COM4
pio run -e ble_rx -t upload --upload-port COM5
python tools/medir.py --puerto COM5 --baudios 115200 --carpeta mediciones/ble_1m --segundos 60
```

Repetir con `ble_5m`, `ble_10m`, `ble_pared`. Coexistencia: subir `ble_rx_wifi` al cuidador,
conectar el celular a `Holter-Cuidador` (clave **`holter1234`**) y medir `ble_1m_wifi`.

**Qué pegar al chat:** el `resumen.txt` y las primeras líneas `#…` del receptor.

**Criterios:**

| Observación | Interpretación / acción |
|---|---|
| `#conectado mtu=247` | Correcto |
| `mtu=23` | La negociación falló: el throughput será > 10× menor. Revisar `setMTU` y el intercambio de MTU en `ble_rx` antes de seguir midiendo |
| `crc_mal` > 0 | Error de reensamblado o corrupción: investigar (no debería ocurrir) |
| `perdidos` > 0 a 1 m | Anormal; a 10 m o con pared, anotar como alcance |
| **kB/s ≥ 30** | La descarga de 24 h es viable (~28 min/día); solo ajustes de enlace |
| **10–30 kB/s** | Ajustes + compresión Rice (2,0:1 medido en `reposo_01`) + descarga selectiva |
| **< 10 kB/s** | Considerar WiFi para el histórico (BLE solo para vivo y alarmas) |
| Con WiFi | El vivo necesita ~0,6 kB/s (ECG + DETECTOR); cualquier valor muy superior basta |

Cálculo útil (para el informe): tiempo para ponerse al día tras una desconexión D con throughput
T y producción r ≈ 0,59 kB/s: t = r·D / (T − r). Descarga de un día: 51 MB / T.

### B. Flujo completo: portátil → cuidador → página

**Primero con ECG sintético** (aísla BLE y página de los problemas de electrodos). En
`platformio.ini`, bajo `[env:prueba_portatil]`, quitar el `;` de `-D PRUEBA_SINTETICA`:

```
pio run -e prueba_portatil -t upload --upload-port COM4
pio run -e prueba_cuidador -t uploadfs --upload-port COM5
pio run -e prueba_cuidador -t upload --upload-port COM5
pio device monitor -p COM4 -b 115200
```

`uploadfs` sube la página (una vez, o cuando cambie `data/`). Celular a `Holter-Cuidador`, clave
**`holter-g11`** (distinta de la prueba A), abrir `http://192.168.4.1`. Si el celular dice "sin
internet", mantener la conexión.

Luego volver a poner el `;`, subir `prueba_portatil` de nuevo y poner los electrodos:

| Paso | Esperado |
|---|---|
| Abrir la página | Traza, FC ≈ pulso real, "Señal válida", hora = hora del celular |
| Soltar un electrodo 10 s | "Electrodo desconectado"; a los ~5 s: estado **ALARMA**, aviso rojo "(sin confirmar)", LED **parpadea** |
| "Confirmar" | Aviso "(confirmada)", LED **fijo**; monitor de la portátil: `confirmada la alarma N` |
| Reconectar el electrodo | "Calibrando detector" → válida; ~5 s después: alarma "finalizada", estado de adquisición, LED apagado |
| Recargar la página | Las alarmas siguen en la lista (historial del cuidador) |
| Reporte de la sesión + CSV | Duración, cobertura, FC, calidad, tendencia, tabla de alarmas; CSV por minuto |
| Alejarse y volver | "Buscando…" y reconexión automática |

**Qué pegar al chat:** 10–15 líneas del monitor de la portátil, y lo que no coincida con la tabla.

**Criterios:**

| Observación | Interpretación / acción |
|---|---|
| "descartes cola" > 0 | La cola hacia `t_comms` se llenó: el BLE no da abasto o se atasca |
| "descartes ble" > 0 | Notificaciones que no salieron tras ~200 ms de reintentos |
| "perdidos" o "con error" > 0 en la página | Pérdidas en el enlace o en el reensamblado |
| Hora incorrecta en la página | Revisar que la página envió `{"op":"hora"}` y que el cuidador lo reenvió |
| Página sin datos pero BLE conectado | Revisar el WebSocket (`/ws`) y la consola del navegador |
| Tiempo hasta la alarma de electrodo ≫ 5 s | Revisar la clase de calidad y la persistencia |

**Mirar especialmente cómo se ve el gráfico del reporte en el celular**: es lo único que el PC no
pudo probar. Sacar capturas de pantalla.

### C. Tiempos de cómputo y memoria

Electrodos puestos, persona quieta.

```
pio run -e medicion -t upload --upload-port COM4
python tools/medir.py --puerto COM4 --carpeta mediciones/cpu_240 --segundos 180 --comandos "60:r,120:r,175:p"
pio run -e medicion_80 -t upload --upload-port COM4
python tools/medir.py --puerto COM4 --carpeta mediciones/cpu_80 --segundos 180 --comandos "60:r,175:p"
```

`r` reinicia el detector (mide `cebar()`); `p` imprime percentiles de `qrs_step()`.

**Qué pegar al chat:** los dos `resumen.txt`.

**Criterios:**

| Observación | Interpretación / acción |
|---|---|
| Peor muestra (ADC + QRS) < 1000 µs (25 %) | Holgado; en el firmware final se suman BLE, SD y presión |
| Carga a 80 MHz < ~25 % | 80 MHz es viable (ahorro de energía, ARQUITECTURA §11) |
| `#cebar` > 2 ms | Reemplazar por la solución de régimen en forma cerrada (ya derivada) |
| `atrasos` > 0 | El lazo se atrasó más de un período: revisar la escritura por serie o el ADC |
| `heap_min` | Anotar; con BLE activo el heap baja (dato para el presupuesto de RAM) |
| `medicion_80` se reinicia solo | Hallazgo: en el emulador pasó al cambiar la frecuencia en marcha |
| Tiempos del ADC muy variables | `analogReadMilliVolts` puede tener picos; anotar el máximo |

### D. Capturas de señal

```
pio run -e prueba_qrs -t upload --upload-port COM4
python tools/guardar_qrs.py --puerto COM4 --carpeta capturas/NOMBRE --segundos 40
python tools/graficar_etapas.py capturas/NOMBRE
```

| Captura | Protocolo | Para qué |
|---|---|---|
| `reposo_02` | Quieto 40 s | Referencia |
| `movimiento_02` | Quieto 10 s, moverse 10 s, **quieto 20 s** | Recuperación de la calidad (faltó en `reposo_01`) |
| `electrodo_suelto_01` | Soltar un electrodo 10 s y reponerlo | Alarma de electrodo, reinicio del detector |
| `respiracion_profunda_01` | Respirar lento y hondo | Variación respiratoria de la FC |
| `caminar_01` | Caminar en el lugar 30 s | **Clave:** umbrales de artefacto (0,90 y 3×) y persistencia de la alarma de calidad (15 s) |

Graficar cada una en el momento; si salió mal, repetirla ahí. Misma posición de electrodos en
todas (anotarla). El análisis se hace después con el arnés:
`g++ -std=c++17 -O2 -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas -Ilib/contratos tools/arnes/arnes.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp lib/alarmas/alarmas.cpp -o arnes.exe`
y `.\arnes.exe capturas\caminar_01`.

**Criterios rápidos al graficar:** saturación sostenida (crudo pegado a 0 o a 3100 mV) → revisar
electrodos o ganancia; muchos candidatos "qrs" durante el movimiento → falsos positivos (dato
para ajustar); `info.txt` debe decir 0 muestras perdidas.

### E. Deriva del reloj (desatendida)

```
pio run -e medicion -t upload --upload-port COM4
python tools/medir.py --puerto COM4 --carpeta mediciones/deriva --segundos 900
```

Sin electrodos. El PC no debe suspenderse y el cable no debe moverse. El resumen da la fs real
(Hz), la deriva (ppm) y los s/día. Referencia: ~20 ppm (≈ 1,7 s/día). Con 20 ppm, el cero del
promedio móvil se corre 0,001 Hz de los 50 Hz: despreciable.

### F. Consumo

Medidor USB o multímetro en serie, con cada programa: `medicion`, `medicion_80`, `ble_tx`
transmitiendo, `prueba_portatil` conectada en reposo. **Anotar que es a 5 V del USB**: desde la
batería de 7,4 V será distinto por la eficiencia de los reguladores. Referencia del informe: 55 mA.

---

## 4. Problemas típicos

| Síntoma | Causa probable | Qué hacer |
|---|---|---|
| "Access denied" / puerto ocupado | Monitor serie abierto | Cerrarlo (solo un programa por puerto) |
| "Failed to connect to ESP32" | No entró en modo de carga | Mantener **BOOT** apretado mientras sube |
| Reinicio al arrancar BLE/WiFi ("Brownout") | El USB no entrega corriente suficiente | Otro cable u otro puerto; sin hubs |
| La página no carga | Falta `uploadfs` o el celular salió de la red | Repetir `uploadfs`; revisar la red |
| `medir.py` sin datos | Puerto o velocidad | `medicion` 921600; `ble_rx` con `--baudios 115200` |
| Error de compilación en PlatformIO | Versión distinta de librería o core | Pegar el error completo al chat; `pio pkg list` |
| Todo conecta pero no llegan datos | Suscripción o MTU | Mirar las líneas `#…` del receptor |

---

## 5. Tabla de resultados (se completa durante la sesión)

| Requisito | Magnitud | Valor medido | Método | Criterio | ¿Cumple? |
|---|---|---|---|---|---|
| MON-3, MON-5 | Throughput BLE a 1 m / 5 m / 10 m / pared | | A | ≥ 30 kB/s | |
| MON-1, MON-3 | Throughput BLE con WiFi | | A | ≥ 0,6 kB/s | |
| MON-3 | MTU negociado, intervalo de conexión, RSSI | | A | MTU 247 | |
| MON-1…4 | Flujo completo y reconexión | | B | sin pérdidas | |
| ALM-4, ALM-5 | Confirmación de ida y vuelta, LED | | B | EV_ACK_ALARMA recibido | |
| ALM-3 | Tiempo hasta la alarma de electrodo | | B | ~5 s | |
| ECG-4 | `qrs_step()` promedio / máximo (240 MHz) | | C | ≪ 4000 µs | |
| ECG-4 | Peor muestra (ADC + QRS) | | C | < 25 % del período | |
| PWR-7 | Carga de CPU a 240 / 80 MHz | | C | — | |
| ECG-4 | `cebar()` | | C | < 2 ms | |
| EMB-1 | CRC de un bloque (`bloque_us`) | | C | — | |
| EMB-2 | Heap mínimo / stack libre | | C | — | |
| ECG-4, ECG-5 | Falsos positivos al caminar | | D + arnés | — | |
| ECG-1, EMB-1 | fs real y deriva | | E | ~20 ppm | |
| PWR-7 | Consumo por modo | | F | 55 mA (estimado) | |
| ALM-2 | Tiempo hasta la alarma (FC alta / baja / pausa) | 7 s / 10 s / 3,6 s | sintético y reposo_01 | < 10 s | ya medido en el PC |

---

## 6. Si hay que corregir código durante la sesión

El chat puede compilar para ESP32 sin PlatformIO (el registro de PlatformIO no es accesible desde
el computador del chat):

```
bash tools/compilar_esp32/preparar.sh          # una vez, ~350 MB desde GitHub, unos minutos
python3 tools/compilar_esp32/construir.py NOMBRE --src ... --inc ... --lib ...   (ver el encabezado de preparar.sh)
```

`construir.py` compila el core, enlaza un `.elf` real e informa flash y RAM. `preparar.sh`
reproduce los pasos que funcionaron en la sesión anterior; no se ha probado de punta a punta en
un computador limpio. Para los módulos puros: `pio test -e native` en el PC de Cris, o g++ con
Unity en el chat (los tests están en `test/`). Toda corrección debe pasar los tests y compilar
para ESP32 antes de subirla, y se entrega completa en el chat (Cris la pega en VSCode).

---

## 7. Al terminar

1. Completar la tabla de la sección 5.
2. Decidir, según el throughput: ajustes, compresión, descarga selectiva o WiFi para el histórico.
3. Decidir, según la carga a 80 MHz: frecuencia de CPU del firmware final.
4. Anotar para la próxima sesión: capturas pendientes de análisis con el arnés (especialmente
   `caminar_01`), errores encontrados, y cualquier cambio de código hecho hoy.
5. Guardar `mediciones/` y `capturas/` completas, las notas, y las capturas de pantalla.
