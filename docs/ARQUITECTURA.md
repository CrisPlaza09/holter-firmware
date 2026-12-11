# Arquitectura del firmware — Holter cardiovascular y de presión arterial

Grupo 11 · IEE2913 Diseño Eléctrico · 2026-2
Versión de trabajo: 14 de octubre de 2026 (firmware v3 con microSD, formato de datos 1) · Responsable del firmware: Cristóbal Plaza

Este documento consolida las decisiones de arquitectura del firmware del **dispositivo portátil** y del **nodo cuidador**. Es la referencia para construir el código: cada módulo debe poder implementarse leyendo este documento y `lib/contratos/contratos.h`. La explicación detallada del código ya escrito está en `docs/GUIA_CODIGO.md`; los temas pendientes, en `docs/TEMAS_PENDIENTES.md`.

**Cambios del 14-10:** almacenamiento en microSD construido (`lib/almacen`, `lib/logger`, `lib/pool_bloques`), integrado en `prueba_portatil`, con banco de prueba `prueba_sd` y herramienta `tools/revisar_sesion.py` (§4). La cadena acepta seq e id iniciales para continuar una sesión.

**Cambios respecto de la versión del 18-09:** contrato con cuatro flujos (nuevo flujo DETECTOR) y formato 1; QRS v2 con rechazo de artefactos; rango de FC 20–240 lpm; módulo de calidad; conjunto de alarmas con pausa y persistencias medidas; FSM de demostración; módulo `cadena` como núcleo puro de `t_dsp`; diseño del envío dinámico vivo + histórico; reporte acumulado en el cuidador.

---

## 0. Estado del hardware disponible (sep 2026)

| Elemento | Estado | Consecuencia para el firmware |
|---|---|---|
| ESP32 DevKit + AD8232 | Armado y funcionando | Fuente de ECG para el 25 %: ADC interno, GPIO34; leads-off en GPIO4/16 |
| ADS1115 | No comprado aún | Driver como esqueleto; la abstracción de fuente permite cambiarlo después |
| DS3231 (RTC) | No armado | La hora se obtiene de un contador local + la hora que envía el navegador |
| Sensor de presión (MPS20N0040D + INA333) | Componentes disponibles, en armado (Luis y Thomas) | Presión simulada hasta tener el circuito |
| microSD (módulo mini de 6 pines, VSPI) | Disponible (oct 2026) | Registro local construido; falta medir latencia en la placa (`GUIA_PRUEBAS_SD.md`) |
| Segunda ESP32 (nodo cuidador) | Disponible | BLE central + punto de acceso WiFi + página web |

---

## 1. Alcance de la entrega del 25 %

Un **corte vertical** del sistema completo:

> señal ECG → Pan-Tompkins v2 → FC y calidad → alarmas → FSM de demostración (LED) → bloques ECG, DETECTOR y EVENTOS → BLE → nodo cuidador → página con traza, FC, estado, alarmas y su confirmación, y reporte acumulado de la sesión.

Hecho y verificado en el PC; compilado para ESP32; **pendiente de probar en la placa**. Queda en espera (interfaz lista, sin implementar): adquisición con timer de hardware, presión (real y simulada), SD, RTC, histórico por BLE, energía.

---

## 2. Principios de diseño

1. **`main` mínimo.** `setup()` llama a una función de arranque; el trabajo vive en módulos de `lib/`.
2. **Un módulo = una carpeta en `lib/`**, con su `.h` documentado y su `.cpp`.
3. **Módulos puros sin hardware.** El cálculo (`contratos`, `bloques`, `qrs`, `fc`, `calidad`, `alarmas`, `fsm_demo`, `cadena`, `fragmentos`, `resumen`) no incluye `Arduino.h`: se compila y prueba en el PC.
4. **Las tareas no comparten variables globales.** Se comunican por colas o notificaciones.
5. **Un solo contrato de datos** (`lib/contratos/contratos.h`) para ambas ESP32, la SD, el BLE y la página.
6. **Se guarda el crudo y las decisiones.** La señal filtrada no se guarda (es reproducible desde el crudo con el mismo código); sí se guarda todo lo que el procesamiento decidió (flujo DETECTOR y EVENTOS). Nunca se presenta una señal "limpia" sin trazabilidad.
7. **Todo acceso a datos binarios con `memcpy`.** El Xtensa lanza una excepción ante accesos desalineados; nunca se toma la dirección de un campo de un struct `packed`.
8. **Verificar en el PC antes de la placa:** tests unitarios con sanitizadores, pruebas de mutación, reinyección de capturas reales (arnés), página probada con un navegador simulado, y compilación contra el core real del ESP32.
9. **Nombres en español**, consistentes con el informe.

---

## 3. Estructura del repositorio (PlatformIO)

```
holter/
├── platformio.ini            # entornos: portatil, cuidador, native, prueba_qrs, medicion(_80),
│                             #           ble_tx, ble_rx(_wifi), prueba_portatil, prueba_cuidador
├── src/
│   ├── portatil/, cuidador/  # firmware final (esqueleto)
│   ├── prueba_qrs/           # banco: AD8232 → CSV por etapa
│   ├── medicion/             # instrumentación: tiempos, carga, jitter, memoria
│   ├── ble_tx/, ble_rx/      # prueba de throughput BLE
│   ├── prueba_portatil/      # flujo completo de la portátil (cadena + BLE + LED + microSD)
│   ├── prueba_sd/            # banco de la microSD: latencia, recuperación, integridad
│   └── prueba_cuidador/      # nodo cuidador de prueba (BLE + web + reporte)
├── lib/
│   ├── contratos/            # contratos.h, crc32                         [puro, compartido]
│   ├── bloques/              # armar, cerrar y verificar bloques          [puro]
│   ├── qrs/                  # Pan-Tompkins v2                            [puro]
│   ├── fc/                   # frecuencia cardíaca                        [puro]
│   ├── calidad/              # calidad de señal por segundo               [puro]
│   ├── alarmas/              # alarmas ALM-1…5                            [puro]
│   ├── fsm_demo/             # FSM de demostración                        [puro]
│   ├── cadena/               # núcleo de t_dsp: todo lo anterior + empaquetado [puro]
│   ├── fragmentos/           # fragmentación BLE y reensamblado           [puro]
│   ├── resumen/              # acumulado por minuto para el reporte       [puro]
│   ├── ecg_sintetico/        # generador de ECG de prueba                 [puro]
│   ├── almacen/              # registro en archivos (SD o carpeta del PC) [sin Arduino]
│   ├── logger/, pool_bloques/ # t_logger y buffers fijos                  [ESP32]
│   └── adquisicion/, dsp/, fsm/, sistema/, presion/, energia/,
│       seguridad/, reloj/, sesion/, eventos/, telemetria/, fuente_ecg/, ble_portatil/,
│       ble_cuidador/, web_cuidador/, cuidador/, config/          # arquitectura final: esqueleto
├── data/                     # página del cuidador: index.html, app.js, reporte.html, reporte.js, estilo.css
├── test/                     # 11 suites nativas (116 tests)
├── tools/                    # arnes/, probar_pagina/, simular_sd/, leer_bloques.py, revisar_sesion.py, guardar_qrs.py,
│                             # graficar_etapas.py, medir.py, modelo_qrs.py (desactualizado)
├── capturas/                 # capturas reales (reposo_01)
└── docs/                     # ARQUITECTURA.md, GUIA_CODIGO.md, TEMAS_PENDIENTES.md, GUIA_PRUEBAS_SD.md
```

Notas: cada entorno ESP32 compila solo su carpeta de `src/` (`build_src_filter`); `native` compila los módulos puros y los tests. Librerías: NimBLE-Arduino ^2.1.0 (compilado contra 2.5.1), ESP32Async/AsyncTCP y ESPAsyncWebServer (compilado contra 3.5.0 y 3.12.1), sobre el core Arduino-ESP32 2.0.17. La API de timers cambia entre el core 2.x y 3.x: aislarla en `adquisicion`.

---

## 4. Contrato de datos (resumen; el detalle está en `contratos.h`)

- **Todo dato viaja en bloques**: cabecera fija de 32 B (`magic`, versión, flujo, fs, `seq`, `t0_ms`, `n_items`, `bytes_item`, calidad, frontend, `cal_version`, sesión, `crc32`) + ítems iguales.
- **Formato 1.** Todo cambio de layout incrementa `FORMATO_VERSION`; `tools/leer_bloques.py` avisa si lee otra versión.
- **Cuatro flujos**, cada uno con su `seq` monótono:

| Flujo | Contenido | Cuándo se cierra | Tamaño fijo | Por día |
|---|---|---|---|---|
| ECG | 250 muestras crudas int16 | cada segundo | 532 B | ~46 MB |
| DETECTOR | resumen del segundo (FC, calidad, NPKI/SPKI, banderas) + hasta 11 candidatos (decisión, posición del R, correlación, motivo) | cada segundo, **mismo `seq` que el ECG** | 128 B | ~11 MB |
| EVENTOS | 15 × `evento_t`: alarmas, confirmaciones, transiciones, hora, presión, batería | al llenarse o si hubo un evento urgente | 512 B | ≈ 0 en operación normal |
| PRESION | 125 muestras int32 (1 s a 125 Hz) | cada segundo durante la medición | 532 B | ~3 MB |

- **Orden de envío y escritura en cada segundo:** EVENTOS (si se cerró) → ECG → DETECTOR. Un cambio de hora debe llegar antes que los bloques que ya usan el reloj nuevo.
- **Bloque incompleto:** `n_items` indica los ítems válidos; en la SD se rellena con ceros; por BLE solo viaja la parte usada.
- **Máscara de calidad del bloque:** `CAL_LEADS_OFF`, `CAL_SATURACION`, `CAL_RUIDO`, `CAL_HUECO` (muestras perdidas), `CAL_RTC_AJUSTADO` (el bloque cruza un cambio de hora).
- **`evento_t`** (32 B, registro que solo se agrega): id (desde 1), hora, tipo, estado del dispositivo (ALM-5) y 16 B según el tipo. Una confirmación **no modifica** la alarma: es un evento nuevo que referencia su `id`. `EV_SYNC_RTC.delta_ms` es de 64 bits. `EV_FC` ya no se emite.
- **`vivo_t`** (24 B, 1 Hz): hora, FC, presión del brazalete, batería, calidad, estado, bomba, válvula, `fallas` (bit i = alarma de índice `ALM_i`) y `seq` ECG actual.
- **`resultado_presion_t`** (16 B) y **`sesion_meta_t`** (48 B): sin cambios.

**Organización en la microSD (`lib/almacen`, `lib/logger`) — construido el 14-10:**

```
/S0007/              ← una carpeta por sesión (S0001…S9999)
   SESION.BIN        sesion_meta_t (48 B, con CRC)
   ECG00000.BIN      bloques ECG seq 0–3599 (1 h, ~1,9 MB), casillas de 532 B
   DET00000.BIN      bloques DETECTOR seq 0–3599 (~0,46 MB), casillas de 128 B
   EVT00000.BIN      eventos, casillas de 512 B
   PRE00000.BIN      presión, casillas de 532 B
```

- Archivos por `seq`: `archivo = seq / 3600`, `offset = (seq mod 3600) · casilla`. Nombres 8.3. Solo se agrega: un `seq` ya escrito se rechaza.
- **Huecos:** un `seq` adelantado (bloques perdidos) deja sus casillas escritas **en cero**. No se usa `fseek` más allá del final: en FatFs eso agranda el archivo con contenido indefinido.
- **Escritura:** cada flujo tiene su buffer (`setvbuf`: ECG 4 KB, DET 1 KB, EVT 0,5 KB, PRE 2 KB), así la tarjeta recibe trozos de 4 KB.
- **`f_sync`** (`fflush` + `fsync`): cada 10 bloques ECG (≈ 10 s) y de inmediato tras cada bloque de EVENTOS (que la cadena cierra antes de llenarse solo ante algo urgente). Pérdida máxima ante un corte ≈ 10 s.
- **Recuperación al abrir:** en el último archivo de cada flujo se busca hacia atrás la última casilla con `magic`, CRC, flujo, `seq` y sesión correctos (si no hay ninguna, el archivo anterior). ECG y DETECTOR se alinean al mayor.
- **Salto de reinicio:** se continúa en último + 1 + 60 (eventos + 8, id + 128). Los bloques que salieron por BLE sin alcanzar a sincronizarse se perdieron de la tarjeta; sin el salto se reusarían sus números con datos distintos. Al volver a montar la tarjeta sin reinicio el salto es 0 (la cadena siguió numerando).
- **Sesión:** al encender se continúa la última; una nueva por comando (`n` en el monitor serie de `prueba_portatil`). Sin tarjeta al arrancar: solo en vivo, sesión ≥ 10000.
- **Lectura** (`almacen_leer`, para el histórico): solo bloques ya sincronizados. El archivo en escritura se lee con el mismo `FILE` (FatFs guarda un buffer de sector por archivo abierto: un segundo `FILE` sobre el mismo archivo puede entregar datos viejos).
- **`t_logger`:** recibe copias desde el pool de 16 bloques (~8,5 KB) por una cola; quien cierra bloques nunca espera. Si la tarjeta falla, cierra, descarta y reintenta montar cada 5 s. El driver SD de Arduino espera a la tarjeta en un lazo sin ceder la CPU (hasta 500 ms): en `prueba_portatil` `t_logger` va en el **núcleo 0, prioridad 4**; en la arquitectura final, en el núcleo 1 bajo `t_acq`.
- ~60 MB/día → ~65 días en 4 GB. La tarjeta debe estar en **FAT32** (el FatFs del core no lee exFAT). Pendiente: medir la latencia real con `prueba_sd`.

---

## 5. Adquisición (`adquisicion`, `fuente_ecg`)

**Diseño final (con ADS1115):**

- Timer de hardware a 250 Hz → la ISR solo notifica a `t_acq` (la ISR nunca toca I²C).
- `t_acq` (núcleo 1): conversión ECG (A0–A1) en cada tick; presión (A2–A3) en ticks impares durante una medición (125 Hz); LO+/LO−; pedidos I²C de otras tareas en la holgura de ticks pares.
- ADS1115 en single-shot a 860 SPS; espera por ALERT/RDY en GPIO35 (pull-up de 10 kΩ). I²C a **400 kHz** (obligatorio por presupuesto).
- Presupuesto por conversión ≈ 1,163 ms + ≈ 0,2 ms de I²C ≈ 1,37 ms → tick con ECG + presión ≈ 2,75 ms de 4 ms.
- `t_acq` es el **único** usuario del bus I²C.
- Marca de tiempo anclada al pulso SQW del DS3231 (GPIO26): `t0 = t_RTC(último flanco) + (n − k)·4 ms`.
- Ticks perdidos (`ulTaskNotifyTake` > 1): se repite la última muestra y se marca `CAL_HUECO` (un bloque es siempre exactamente 1 s).
- Salidas: muestras a `t_dsp` y `t_bp`; pool de 16 bloques (~8,5 KB) hacia `t_logger`/`t_comms`.

**Etapa actual:** `prueba_portatil` y `medicion` muestrean con **espera activa** sobre `micros()` en `loop()` (GPIO34, `analogReadMilliVolts`, 11 dB). Funciona, pero ocupa el núcleo 1; la fase 4 lo reemplaza por el timer. La hora viene del navegador (`OP_SET_HORA`).

---

## 6. Detección de QRS, FC y calidad (`qrs`, `fc`, `calidad`, `cadena`)

**Cadena de detección (fs = 250 Hz):**

```
crudo → promedio móvil N=5 → pasa-banda 5–15 Hz → derivada → cuadrado → integración 150 ms → umbrales → candidato
                                     └──── ubicación del R: máx |pasa-banda| en la ventana previa ◄──────┘
                                     reglas v2: saturación · amplitud > 3× · correlación < 0,90 → artefacto
```

| Etapa | Decisión |
|---|---|
| Promedio móvil N = 5 | Cero exacto en 50 Hz (depende de fs = 250 Hz exacto) |
| Pasa-banda | Butterworth orden 2 por borde, 5–15 Hz (2 biquads) |
| Derivada | `y[n] = (2x[n] + x[n−1] − x[n−3] − 2x[n−4]) / 8` |
| Integración | 38 muestras (150 ms) |
| Umbrales | SPKI/NPKI (promedio exponencial 1/8); THR1 = NPKI + 0,25(SPKI − NPKI); refractario 200 ms; aprendizaje 2 s |
| Onda T | Candidato a 200–360 ms con pendiente < ½ de la del QRS previo → ruido |
| Reaprendizaje | 3 s sin latidos **+ el retardo de decisión** (100 ms), para que un RR de hasta 3 s se detecte; bloqueable por la calidad |
| **Artefactos (v2)** | Saturación **sostenida** del ADC (racha ≥ 8 muestras = 32 ms) a < 320 ms, pico > 3× la referencia, o correlación < 0,90 con la plantilla (8 latidos) → artefacto (no actualiza umbrales). El recorte breve de la punta de un QRS grande (≤ 4 muestras en `divisor_01`) no cuenta: con "cualquier muestra" se descartaban 39 de ~57 latidos |
| Búsqueda hacia atrás | No implementada (v2 del algoritmo original); el reaprendizaje la sustituye |

**Frecuencia cardíaca (ECG-4, ±2 lpm).** Últimos 24 R. Ventana de 10 s, extendida hasta 15 s si hay menos de 5 R (bradicardia). RR válido si está en **20–240 lpm** y a ≤ 20 % de la mediana; FC = promedio de los RR válidos; inválida con < 4 RR válidos o si el último R es de hace > 3 s. El límite de 20 lpm coincide con el umbral de pausa (3 s): antes, con 30 lpm, había un rango de 20–30 lpm sin ninguna alarma.

**Calidad de señal (ECG-5), una vez por segundo:**

| Evidencia (prioridad) | Criterio |
|---|---|
| Desconectado | LO+ o LO− en alguna muestra |
| Saturación | Racha sostenida (≥ 8 muestras) fuera de 200–3050 mV, con el mismo criterio del detector. La máscara `CAL_SATURACION` del bloque sigue registrando cualquier muestra en el borde (recorte) |
| Ruido | NPKI/SPKI > 0,5, o ≥ 2 artefactos por forma o amplitud en el segundo |

Degradación inmediata y recuperación tras 3 s limpios (con reaprendizaje de umbrales); **aprendiendo** tras el inicio o una recuperación. La validez de la FC **no** es evidencia de mala calidad (una pausa real deja la FC inválida con la señal limpia). Con SATURACION o DESCONECTADO se bloquea el reaprendizaje del QRS.

**`cadena`** reúne todo: una llamada por muestra; cada segundo entrega los bloques del §4, el `vivo_t` y los eventos urgentes. Es el núcleo de `t_dsp`.

**Validación:** tests nativos; reinyección de `reposo_01` (las decisiones del PC coinciden con las de la placa); ECG sintético con R conocidos; pendiente MIT-BIH (Se y P+) y más capturas (`caminar_01` decide los umbrales de artefacto).

---

## 7. Presión (`presion`) — en espera

- Camino cerrado: **MPS20N0040D + INA333 → ADS1115 (A2–A3)**, 125 Hz durante la medición, lectura de seguridad a ~1 Hz fuera de ella.
- Interfaz en `drv_presion.h`: `presion_init`, `presion_leer`, `presion_fs_hz`, `presion_frontend`, `presion_a_mmHg` (calibración lineal `(código − offset)·ganancia`, PRE-3).
- **Pendiente para el 25 % (E10):** `presion_sim` (rampa de desinflado con oscilaciones sintéticas) y un `t_bp` que produzca un `resultado_presion_t`.
- Por planificar: presión objetivo de inflado, control PI del desinflado (~2–3 mmHg/s), envolvente oscilométrica y razones características, condiciones de aborto y tiempos límite (`TEMAS_PENDIENTES.md` §3).

---

## 8. Estados, seguridad y alarmas (`fsm`, `fsm_demo`, `seguridad`, `alarmas`)

**Arquitectura final: dos máquinas de estado en paralelo** (el ECG no se detiene durante la presión):

```
FSM del sistema:  ARRANQUE ──► OPERACIÓN ──► FALLA ──► APAGADO SEGURO
                                 │  (el ECG corre siempre mientras se está en OPERACIÓN)
FSM de presión:                  └► REPOSO → INFLADO → DESINFLADO/MEDICIÓN → DESCARGA → REPOSO
                                                 └──── ABORTO ────┘
```

**En uso ahora: FSM de demostración (`fsm_demo`)**, dentro de `cadena`: REPOSO → ADQ_ECG ⇄ ALARMA. Se pasa a ALARMA con cualquier alarma activa y se vuelve cuando no queda ninguna; confirmar no saca de ALARMA. LED en GPIO27 (y en el LED de la DevKit en la prueba): apagado / parpadeando (sin confirmar) / fijo (confirmada). Cada transición es un `EV_TRANSICION_FSM` con su causa. Se reemplaza por la arquitectura final cuando exista la presión.

**Seguridad en tres capas:** (1) hardware: válvula normalmente abierta, pull-down en los gates; (2) `t_safety` (prioridad 24): sobrepresión (~280 mmHg), tiempos máximos, válvula trabada → bomba OFF + válvula abierta; (3) watchdog de tareas sobre `t_acq` y `t_safety`.

**Alarmas (ALM-1…5), conjunto del 25 %:**

| Alarma | Clase | Prioridad | Condición | Persistencia |
|---|---|---|---|---|
| Pausa | fisiológica | alta | > 3 s sin R (+ 400 ms de margen de decisión) con calidad válida | inmediata |
| FC alta | fisiológica | media | FC > 120 lpm | 3 s |
| FC baja | fisiológica | media | FC < 40 lpm | 3 s |
| Electrodo | técnica | media | calidad DESCONECTADO | 5 s |
| Calidad | técnica | baja | calidad RUIDO o SATURACION | 15 s (provisional) |

Cada segundo la condición es verdadera, falsa o **desconocida** (las fisiológicas son desconocidas con mala calidad: un artefacto no las activa ni apaga una activa). Histéresis de ±5 lpm y 5 s. Ciclo de vida: condición → persistencia → ACTIVA (`EV_ALARMA`, LED, indicación al cuidador) → confirmación (`EV_ACK_ALARMA`) → se desactiva sin la condición durante 5 s. Tiempo hasta la alarma medido: FC alta 7 s, FC baja 10 s (35 lpm), pausa 3,5–4,3 s. Referencias: IEC 60601-1-8, AAMI EC13, IEC 60601-2-27 (como referencia; excluye Holter), IEC 60601-2-47.

**Pendientes:** batería baja, presión, bomba, válvula y **pérdida prolongada de comunicación** (ALM-3).

---

## 9. Comunicación BLE (`ble_portatil`, `ble_cuidador`, `fragmentos`)

- **Roles:** portátil = periférico; nodo cuidador = central (escanea por el UUID del servicio, se conecta, negocia MTU 247 y extensión de largo de datos, se suscribe; si pierde la conexión vuelve a escanear).
- **Características GATT:** `CTRL` (write), `DATOS` (notify, bloques fragmentados), `ACK` (write), `VIVO` (notify, `vivo_t` a 1 Hz), `ALARMA` (indicate).
- **Fragmentación:** `frag_hdr_t` (4 B) + hasta 240 B; un bloque de 532 B son 3 fragmentos. El cuidador reensambla solo en orden y verifica con `bloque_verificar`.
- **Envío dinámico: vivo + histórico al mismo tiempo** (diseño; el vivo está implementado en las pruebas, el histórico no):
  - Cada bloque va **siempre a la SD**; mientras hay enlace, también a la cola de vivo.
  - `t_comms` reparte cada conexión: **alarmas > vivo > histórico** (lo que sobre).
  - **Marcas:** el cuidador calcula, por flujo, el último `seq` contiguo que tiene guardado y lo confirma con `ack_msg_t`; la portátil guarda esa marca en la NVS (cada ~60 bloques y al desconectarse) y nunca borra lo no confirmado. Al reconectar, el cuidador pide desde su marca (`OP_PEDIR_DESDE`).
  - El hueco a rellenar es [W+1, L₀−1] (W = marca, L₀ = primer `seq` recibido en vivo). Un bloque cortado a mitad se descarta y se vuelve a pedir; un duplicado cae en su misma casilla (escritura idempotente).
  - Tiempo para ponerse al día tras una desconexión D, con throughput T y producción r ≈ 0,59 kB/s: `t = r·D / (T − r)` (1 h desconectado a 30 kB/s → ~72 s).
- **Throughput:** sin medir (supuesto ~30 kB/s). Prueba `ble_tx`/`ble_rx` pendiente. Opciones si no alcanza: ajustar el enlace, comprimir el ECG sin pérdida (Rice sobre diferencias: 2,0:1 medido en `reposo_01`), descarga selectiva, o WiFi para el histórico (`TEMAS_PENDIENTES.md` §8).
- **Hora:** la página envía la hora del navegador; el cuidador la reenvía con `OP_SET_HORA` al conectar.

---

## 10. Nodo cuidador y dashboard (`web_cuidador`, `cuidador`, `resumen`)

- **WiFi en modo punto de acceso** ("Holter-Cuidador", clave `holter-g11`): no depende de la red de la universidad.
- **Página servida desde LittleFS** (`data/`), sin librerías externas. WebSocket en `/ws`:
  - al navegador, binario `[tipo][datos]`: 1 = bloque verificado, 2 = `vivo_t`, 3 = `evento_t`, 4 = reporte; texto `{"tipo":"enlace",…}` cada segundo;
  - del navegador: `{"op":"hora","t":…}`, `{"op":"ack","id":…}`, `{"op":"reporte"}`.
- **Dashboard (`index.html`):** traza de ECG (filtro solo de visualización sobre el crudo), FC, calidad, estado, aviso de ALARMA, batería, presión, lista de alarmas con "Confirmar".
- **Reporte (`reporte.html`):** el cuidador acumula un resumen por minuto de los bloques DETECTOR y EVENTOS (`lib/resumen`, 14 B/min, ~22 KB para 24 h): duración, **cobertura**, FC media/mín/máx, calidad, tendencia, alarmas con tiempo hasta la confirmación, CSV por minuto.
- **Historial de alarmas** en RAM: se reenvía a cada navegador que se conecta.
- **Almacenamiento del registro completo en el lado del cuidador (60 %):** el cuidador no tiene espacio para 60 MB. Propuesta: el cuidador reenvía cada bloque verificado por USB a un PC, que lo guarda con la organización de la SD (lo lee `leer_bloques.py`); alternativa: SD en el cuidador.
- Coexistencia BLE + WiFi en la misma radio: suficiente para el vivo (~0,6 kB/s); a medir con `ble_rx_wifi`.

---

## 11. Energía (`energia`) — nivel general

Perillas: frecuencia de CPU (80 MHz probablemente suficiente: `medicion_80` lo mide), intervalo de anuncio BLE sin conexión (~1 s), intervalo de conexión largo en vivo y corto durante el histórico, divisor de batería siempre conectado (módulo 30 k / 7,5 k en GPIO32, ~0,22 mA; sin habilitación desde el 26-10-2026). Medir el consumo con enlace activo contra la estimación de 55 mA. Light/deep sleep descartados (rompen la adquisición continua). Si el equipo va conectado a una fuente en las pruebas, la autonomía se estima con la medición y no limita el diseño del resto.

---

## 12. Tareas FreeRTOS

**Portátil (final)**

| Tarea | Núcleo | Prioridad | Función | Estado |
|---|---|---|---|---|
| `t_safety` | 1 | 24 | Seguridad de presión, batería crítica | Esqueleto |
| `t_acq` | 1 | 23 | Adquisición a 250 Hz | Pendiente (fase 4) |
| `t_bp` | 1 | 21 | Medición de presión | Pendiente (simulada: E10) |
| `t_dsp` | 1 | 20 | `cadena`: QRS, FC, calidad, alarmas, FSM, bloques | **Núcleo listo** (`lib/cadena`) |
| `t_logger` | 1 | 10 | SD (`lib/logger` + `lib/almacen`) | **Hecho**; en `prueba_portatil`: núcleo 0, prioridad 4 |
| `t_housekeeping` | 1 | 6 | Batería, mantenimiento | Esqueleto |
| `t_comms` | 0 | 5 | BLE: alarmas > vivo > histórico | Vivo en `prueba_portatil` |

**En `prueba_portatil`:** `loop()` (núcleo 1) muestrea y corre la cadena; `t_comms` (núcleo 0) envía desde una cola que nunca bloquea el muestreo.

**RAM conocida:** `almacen_t` ~10 KB (buffers de escritura), `cadena_t` 7,9 KB (incluye `qrs_estado_t` de 2 KB), cola hacia BLE 6,4 KB, pool de bloques ~8,5 KB, `resumen_t` 22,5 KB (cuidador). RAM estática: `prueba_portatil` 61 KiB con SD (44 KiB con `-D SIN_SD`), `prueba_sd` 31 KiB, `prueba_cuidador` 77 KiB. Heap con BLE y WiFi: a medir (`medicion`, `#mem`).

---

## 13. Etapas de la entrega del 25 %

| Etapa | Contenido | Estado |
|---|---|---|
| E0 · Esqueleto | Repositorio y entornos | Hecho; falta `pio test` y `pio run` en el PC del grupo |
| E1 · Adquisición | Timer 250 Hz + `t_acq` | **Pendiente** (hoy espera activa) |
| E2 · QRS en Python | Modelo de referencia | Hecho para v1; **desactualizado** respecto de v2 |
| E3 · QRS en C | `qrs_step()` puro | Hecho (v2), verificado por reinyección |
| E4 · FC y calidad | `fc`, `calidad` | Hecho en el PC |
| E5 · Bloques y eventos | Empaquetador, CRC, eventos | Hecho (formato 1, cuatro flujos) |
| E6 · BLE portátil | Periférico | Compilado (`prueba_portatil`); falta la placa |
| E7 · BLE cuidador | Central, reensamblado, CRC | Compilado (`prueba_cuidador`); falta la placa |
| E8 · Dashboard | Punto de acceso + WebSocket + página | Hecho; probado con navegador simulado |
| E9 · Alarmas y FSM | Alarmas del 25 %, confirmación, FSM | Alarmas hechas; FSM de demostración |
| E10 · Presión simulada | `presion_sim` + `t_bp` | **Pendiente** |
| E11 · Throughput | Prueba de envío masivo | Código listo; medir |
| E13 · microSD | `almacen`, `logger`, `pool_bloques`, banco `prueba_sd` | Hecho y probado en el PC; **falta la placa** (`GUIA_PRUEBAS_SD.md`) |
| E12 · Demo integrada | Guion de la demostración | Pendiente (`MEDICIONES_LUNES.md` §5b como base) |

---

## 14. Decisiones pendientes

- Umbrales de artefacto y de calidad con más capturas (`caminar_01`, `movimiento_02`); confirmar el umbral de saturación sostenida (8 muestras) con la captura sin divisor, donde el recorte es más largo.
- **Amplitud del ECG (hardware):** el QRS recorta el rango del ADC; el divisor redujo la amplitud pero bajó la línea base a ~0,8 V y la onda S sigue tocando el piso. Reducir la ganancia manteniendo la referencia en ~1,65 V (o referir el divisor a REFOUT).
- Throughput BLE real y, según el resultado, compresión, descarga selectiva o WiFi para el histórico.
- Dónde queda el registro completo en el lado del cuidador (PC por USB o SD).
- Latencia real de la SD (medir con `prueba_sd`) y, con ella, el tamaño definitivo del pool.
- Política de sesión al encender (hoy: continuar la última) y botón de nueva sesión en la página (`OP_NUEVA_SESION`).
- Histórico por BLE: que `t_logger` atienda `OP_PEDIR_DESDE` con `almacen_leer` y la marca de agua.
- Validación de ECG-4 con simulador o señal sintética por DAC; MIT-BIH (Se, P+).
- Verificar GPIO35 libre en el esquemático de la PCB.
- Presupuesto de RAM completo con BLE y WiFi activos.
- Planificación detallada de `t_bp`, calibración y energía.
- Informar a todo el equipo los cambios del contrato (formato 1).
