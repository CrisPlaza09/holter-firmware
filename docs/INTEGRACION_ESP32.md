# Holter G11 — Integración V5 (portátil en una ESP32 + nodo cuidador)

Proyecto II, IEE2913 (PUC), Grupo 11 · 25-10-2026 · Responsable del firmware: Cristóbal Plaza (Cris)

Este documento prepara la **versión V5**: integrar en **un solo firmware de la portátil** todo lo
que hoy funciona por separado, y actualizar el **nodo cuidador** (BLE → WebSocket → dashboard)
para la presión real. Sirve de contexto para un chat nuevo, al que se adjuntan los códigos de §2.

## Estado (25-10-2026, noche): V5 implementado, falta probar en la placa

Todo lo de §5 está escrito y verificado sin placa; las pruebas en la placa siguen `docs/GUIA_PRUEBAS_V5.md`
(una a la vez). Resumen de lo verificado:

- **181 tests nativos** (`pio test -e native`), 41 nuevos. `test_medicion_pa` pasa las capturas reales brazo1
  y brazo2 por el mismo camino que el firmware (crudo del HX711 → tara → filtro → FSM → buffer → osc): dan
  **123,2/70,8 (PAM 87,8)** y **126,3/82,6 (PAM 94,0)**, lo mismo que v4 en la ESP32 y Python.
- **Los cuatro programas V5 compilan y enlazan para la ESP32** (core 2.0.17, `tools/compilar_esp32`):
  `portatil_v5` 706 KiB de flash y 106,5 KiB de RAM estática; `cuidador_v5` 1109 KiB y 80 KiB. Los programas
  de v3 que siguen en el repo también compilan.
- **Dashboard**: 86 verificaciones con jsdom (las 56 de v3 y 30 nuevas de presión, con brazo1 reproducida por
  `lib/medicion_pa` dentro de la cadena real), y revisado en Chromium en escritorio y celular.
- **Hallazgo al integrar**: la fs de la presión se estimaba con la mediana de los intervalos (v4). En el lazo
  de 250 Hz el dato del HX711 se detecta en ticks de 4 ms, los intervalos llegan como 84 u 88 ms y la mediana
  daba 11,36 Hz en vez de 11,5 (PAS 123,5 en vez de 123,2). `lib/medicion_pa` usa ahora la media de los
  intervalos a ±25 % de la mediana: sin sesgo por la cuantización e igual de robusta a los huecos.
- La lógica de presión quedó en un módulo puro (`lib/medicion_pa`), usado por `portatil_v5`,
  `prueba_presion_v5` y el simulador de la página: `main` queda mínimo, como pide el prompt.

**Cambios respecto del borrador anterior (25-10-2026):**
- Sin ADS1115: decisión cerrada (§1.1).
- La OLED se enciende **solo cuando hay una alarma** y muestra cuál es (§5.4).
- Objetivo de inflado manual: **160 mmHg** (§5.1).
- Fase nueva para el cuidador: comunicación y dashboard con la presión (§5.5 y fase 6).

---

## Prompt sugerido para el chat nuevo

> Adjunto `INTEGRACION_ESP32.md`, `holter_v3_sd.zip`, `holter_v4_presion.zip`,
> `Estimador_SoC.ino` y `pantalla_oled_HelloWorld.zip`. Lee primero el documento completo.
> Quiero integrar todo en **Holter V5** (firmware de la portátil en una sola ESP32 y nodo
> cuidador actualizado), siguiendo las fases de §6, **una fase a la vez**. En cada fase:
> (1) explícame el problema que resuelve y las decisiones de diseño, con su justificación;
> (2) dame el código completo de los archivos que cambian, dentro de la estructura del repo
>     (módulos puros en `lib/` con tests nativos cuando sea cálculo, `main` mínimo);
> (3) dame la prueba de aceptación que tengo que hacer en la placa y qué número debo medir.
> No avances a la fase siguiente hasta que te pase el resultado de la prueba. No cambies el mapa
> de pines de §4 sin decírmelo explícitamente. Antes de afirmar un número (tiempos, memoria,
> corrientes), verifícalo o márcalo como estimación. Vamos en la fase N (la última aprobada es N−1).

---

## 1. Objetivo

| Función | Dónde | Requisitos |
|---|---|---|
| ECG a 250 Hz, QRS, FC, calidad, alarmas | portátil | ECG-1…5, ALM-1…5 |
| Registro en microSD y envío por BLE al cuidador | portátil | EMB, MON |
| Presión arterial oscilométrica, con inflado manual por ahora | portátil | PRE-1…5 |
| Batería: tensión, % de carga, alarma de batería baja | portátil | PWR |
| Pantalla OLED local **solo con alarma activa**: qué alarma es | portátil | interfaz local, ALM |
| Alarma física con **motor vibrador** (reemplaza al LED de GPIO27) | portátil | ALM |
| Dashboard del cuidador con la presión real (resultado, medición en vivo, historial, tara) | cuidador | MON, PRE |

Entornos nuevos: `portatil_v5` (portátil) y `cuidador_v5` (copia de `prueba_cuidador`).

### 1.1 Decisión cerrada: sin ADS1115

- **Presión:** el HX711 (24 bits, canal B, ganancia 32) ya está calibrado (k = −29 590
  cuentas/mmHg, no linealidad < ~2 mmHg, ruido ~0,01 mmHg) y el algoritmo coincide con Python.
  El camino MPS20N0040D + INA333 + ADS1115 (16 bits) no mejora esa medición.
- **ECG:** sigue en el ADC interno (`FUENTE_ECG_ADC_INTERNO`), que **pasa las pruebas**. La
  variante `FUENTE_ECG_ADS1115` queda como esqueleto, sin integrar.
- **Consecuencias:** el I2C queda solo para la OLED (sin mutex de bus); GPIO35 queda libre; el
  HX711 en el lazo de 250 Hz vigila la presión de forma continua, lo que reemplaza la "lectura de
  seguridad a ~1 Hz" que `ARQUITECTURA.md` le asignaba al ADS; la válvula normalmente abierta
  sigue siendo la protección independiente del firmware.
- **Restos a limpiar en el contrato** (fase 5): `FE_INA333_ADS` deja de usarse; `PRES_FS_HZ = 125`
  y `PRES_MUESTRAS_POR_BLOQUE = 125` ("ticks alternados del ADS1115") se redefinen para el HX711;
  `lib/presion/drv_presion.*` (camino ADS) se reemplaza por el driver del HX711.

## 2. Piezas que existen y de dónde salen

| Pieza | Fuente | Estado | Qué se reutiliza |
|---|---|---|---|
| Cadena de ECG: `qrs` v2.2, `fc`, `calidad`, `alarmas`, `fsm_demo`, `cadena`, `bloques`, `contratos` | holter v3 (`lib/`) | Funciona y tiene tests nativos | Todo, sin cambios |
| BLE (`fragmentos`, servicio CTRL/DATOS/ACK/VIVO/ALARMA) y microSD (`logger`, `almacen`, `pool_bloques`) | holter v3 | Funciona en `src/prueba_portatil` | Todo |
| **Programa base de la portátil**: `src/prueba_portatil/main.cpp` | holter v3 | Funciona: lazo de 250 Hz en el núcleo 1, `t_comms` y `t_logger` en el núcleo 0 | Se copia como punto de partida de `portatil_v5` |
| **Programa base del cuidador**: `src/prueba_cuidador/main.cpp` + `data/` (`index.html`, `app.js`, `reporte.*`) + `lib/resumen` | holter v3 | Funciona: BLE → WebSocket; el panel de presión ya decodifica `EV_PRESION` pero dice "Presión simulada" | Se copia como `cuidador_v5` (§5.5) |
| Módulos de "arquitectura final" (`sistema`, `adquisicion`, `dsp`, `presion`, `fsm`, `seguridad`, `energia`, …) | holter v3 | **Esqueletos vacíos (TODO)** | Solo las firmas |
| Algoritmo oscilométrico `lib/osc` + `test/test_osc` + `tools/generar_test_osc.py` | holter v4 presión | Funciona en la placa: 7,8 ms por medición; coincide con Python. **No está en el repo v3**: se copia desde v4 en la fase 5 | Todo |
| Lectura del HX711 (canal B, ganancia 32, calibración del 21-10-2026) | holter v4 `src/main.cpp` | Funciona, pero con **espera activa** (`hxLeer()`) | La trama de 26 pulsos y la calibración; la espera se rehace (§5.1) |
| Batería: `Estimador_SoC.ino` | compañero | Funciona solo | La tabla de % de Li-ion 2S; **no** el pin, la forma de leer ni el factor 1,097 (§5.3) |
| OLED SSD1306 128×64, I2C 0x3C, Adafruit_SSD1306 | `pantalla_oled_HelloWorld` | Hola mundo | La inicialización; **no** los pines (§4) |

## 3. Conflictos detectados en los códigos sueltos

| Conflicto | Dónde | Resolución |
|---|---|---|
| El estimador de batería lee **GPIO34**, que es la entrada del ECG | `Estimador_SoC.ino` | Batería a **GPIO32** (ADC1_CH4) |
| La OLED usa **SDA = 26, SCL = 25** | `pantalla_oled_HelloWorld` | OLED al I2C estándar **21/22** |
| El HX711 del banco usa **GPIO16/17**: leads-off (−) del AD8232 y habilitación del divisor | holter v4 | HX711 a **DT = 33, SCK = 25** |
| La batería promedia 20 lecturas con `delay(5)`: bloquea 100 ms | `Estimador_SoC.ino` | Una lectura por segundo dentro del lazo, con promedio móvil (§5.3) |
| `display.display()` envía 1 KB por I2C (~25 ms a 400 kHz, **estimado**; se mide en la fase 0) | OLED | Tarea propia en el núcleo 0; con la OLED solo en alarma, casi nunca refresca |
| `osc_analizar` tarda 7,8 ms (medido) | holter v4 | Tarea del núcleo 0 al terminar el desinflado, no en el lazo |
| `platformio.ini` de v3 no fija la versión de `espressif32`; v4 usa `espressif32@6.9.0` (core 2.0.17) | repos | V5 fija `espressif32@6.9.0` en todos sus entornos |

## 4. Mapa de pines V5

| GPIO | Función | Dirección | Notas |
|---|---|---|---|
| 34 | ECG: salida del AD8232 (ADC1_CH6) | entrada analógica | sin cambio |
| 4 / 16 | Leads-off + / − del AD8232 | entradas | sin cambio |
| **33** | **HX711 DT** | entrada | nuevo (antes 16) |
| **25** | **HX711 SCK** | salida | nuevo (antes 17); idle en bajo (en alto > 60 µs apaga el HX711) |
| **32** | **Batería**: módulo divisor 30 k / 7,5 k (ADC1_CH4) | entrada analógica | 8,4 V → 1,68 V; dentro del rango lineal con 11 dB |
| **21 / 22** | **I2C**: OLED SSD1306 (0x3C), único dispositivo del bus | SDA / SCL | OLED movida desde 26/25 |
| **27** | **Motor vibrador** (vía MOSFET, §5.2) | salida | reemplaza al LED de alarma |
| 14 | Bomba (MOSFET) | salida | reservado; hoy el inflado es manual; se fija en bajo |
| 13 | Válvula solenoide normalmente abierta: descarga rápida y seguridad | salida | on/off; en bajo = abierta |
| 18, 19, 23, 5 | microSD (VSPI: SCK, MISO, MOSI, CS) | — | sin cambio |
| 17, 26, 35, 36, 39 | Libres (35/36/39 solo entrada) | — | 35 ya no se reserva (sin ADS1115) |
| 2 | LED azul de la DevKit, solo en pruebas | salida | pin de arranque: no usar en la PCB |

Siguen evitados: 0, 2, 12, 15 (arranque), 6–11 (flash) y todo el ADC2 (no funciona con BLE/WiFi).
GPIO36/39 no se usan para el DT: la errata de la ESP32 describe pulsos falsos en esos pines al
usar el ADC (**verificar en la errata de Espressif** si más adelante se quieren usar).

## 5. Diseño de cada pieza nueva

### 5.1 Presión en el firmware de la portátil

- **Lectura del HX711 sin bloquear.** En el lazo de 250 Hz (cada 4 ms) se mira DT: si está en
  bajo hay dato nuevo y se leen los 26 pulsos (~60 µs **estimado**, con interrupciones
  deshabilitadas en el núcleo 1; la fase 0 mide el valor real). A ~11,5 Hz el dato está listo cada
  ~87 ms y permanece válido hasta la conversión siguiente.
- Descartar las lecturas corruptas (salto > 15 mmHg que no se repite 3 veces), como en v4.
- **FSM de la medición manual: `lib/fsm_presion`** (módulo puro, `test_fsm_presion`; ya escrito y
  probado en `prueba_presion_v5`, §6). REPOSO → INFLANDO (P > 20 mmHg, 3 muestras seguidas) →
  objetivo alcanzado (**P ≥ 160 mmHg**, decisión del 25-10-2026: con 180 se habría abortado la
  captura real brazo2, que llegó a 161 y dio 126/83) → DESINFLANDO (3 mmHg bajo el máximo) →
  LISTA (P < 30 mmHg: se analiza) → REPOSO cuando P < 10 mmHg (histéresis). Aborto por
  sobrepresión (> 250 mmHg o saturación, ~267 mmHg según la tara), tiempo (> 180 s) o inflado
  insuficiente (cae 20 mmHg bajo el máximo sin haber llegado a 160). Buffer estático ≤ 4000
  muestras.
- **Análisis:** al llegar a ANALIZANDO se notifica a `t_bp` (núcleo 0), que corre
  `osc_buscar_desinflado` + `osc_analizar` y arma un `resultado_presion_t` con
  `osc_a_resultado_presion` (FC del ECG si es válida). Se publica como `EV_PRESION` → bloque de
  eventos → SD + BLE.
- **Cambios de contrato** (se hacen en esta fase y los usa el cuidador en la fase 6):
  - `FE_HX711` en `enum frontend`; `PRES_FS_HZ` y `PRES_MUESTRAS_POR_BLOQUE` para el HX711 (la fs
    no es entera: guardar en décimas de Hz o pasar el HX711 a 80 Hz, §7).
  - Código `PRES_ERR_INFLADO_INSUFICIENTE` en `enum codigo_presion`, si se acepta (§7).
  - `OP_TARA_PRESION` en `enum op_ctrl` (tara pedida desde el dashboard).
  - **Fase de la medición en `vivo_t`**: `estado_fsm = EST_MED_PRESION` durante la medición, y la
    subfase (inflando / desinflando / analizando) en un campo de 1 B. Como la bomba es manual,
    se propone renombrar `bomba_on` a `fase_presion` (mismo tamaño, `vivo_t` sigue en 24 B) (§7).
  - **Bits de `vivo_t.fallas`:** hoy se usan 5 de 8 (pausa, FC alta, FC baja, electrodo,
    calidad). Batería baja (fase 3) y presión alta/baja (fase 5) usan los 3 que quedan; la
    sobrepresión se informa como código del resultado (`PRES_ERR_SOBREPRESION`), no como bit.
    Una alarma más obliga a ensanchar el campo (cambio de tamaño de `vivo_t`).
- La tara se hace al arrancar y se repite por serie o con `OP_TARA_PRESION`, **con la manguera
  desconectada**.

### 5.2 Alarma física: motor vibrador

Un GPIO entrega ~12–20 mA y el motor de moneda típico pide **60–100 mA a 3 V** (dato de hoja de
datos típico: **medir el del motor real**), además de ser una carga inductiva. Por eso **el GPIO
no alimenta el motor**: conmuta un MOSFET, igual que la bomba.

```
 3,3 V ──┬──────────────┐
         │              │
       [motor]        D1 (1N4148 o SS14, cátodo a 3,3 V)   ← diodo de rueda libre en paralelo al motor
         │              │
         ├──────────────┘
         │      100 nF en paralelo al motor (ruido de escobillas)
       Drain
GPIO27 ─[100 Ω]─ Gate   Q1 = AO3400A (el mismo de la bomba; Vgs(th) bajo, conduce con 3,3 V)
         │
       [10 kΩ] a GND    (motor apagado durante el arranque, cuando GPIO27 flota)
       Source ── GND
```

- **Energía:** riel de 3,3 V (o uno propio de 3–3,3 V si se ve ruido en el ECG). **No** del riel
  de 6 V. Agregar 10–47 µF cerca del motor para que los picos de arranque no hundan el 3,3 V del
  AD8232.
- **Control:** PWM con LEDC en GPIO27 a 20 kHz (inaudible), 8 bits. Mapeo de `fsm_demo`:

  | Modo de `fsm_demo` | LED (antes) | Vibrador |
  |---|---|---|
  | `LED_APAGADO` | apagado | apagado |
  | `LED_PARPADEO` (alarma sin confirmar) | 2 Hz | pulsos de 300 ms cada 1 s |
  | `LED_FIJO` (todas confirmadas) | fijo | **apagado** o un pulso corto cada 30 s (§7) |

- **Inhibir el vibrador durante INFLANDO/DESINFLANDO** (diferir el aviso hasta terminar o abortar)
  y verificar que la calidad del ECG no marque "ruido" mientras vibra.

### 5.3 Batería

- `analogReadMilliVolts(32)` (calibración de fábrica del ADC) en lugar de `raw·3,3/4095`, que no es
  lineal. **El factor 1,097 del compañero corregía probablemente esa no linealidad: se recalibra**
  con multímetro en 3 puntos (p. ej. 6,5 / 7,4 / 8,3 V). La fase 0 ya imprime la tensión con el
  divisor ideal (×5,0) para ver el error de partida.
- Una lectura por segundo **dentro del lazo de 250 Hz** (núcleo 1); promedio móvil de 20 lecturas.
- **Congelar el promedio con la bomba o la válvula activas** (caída bajo carga).
- Tabla de % (Li-ion 2S, 8,4 V = 100 %) en un **módulo puro `bateria`** con test nativo.
- **`AL_BATERIA_BAJA`**: umbral a decidir (§7); el riel de 6 V necesita ≥ 6,4–6,5 V, así que la
  presión deja de ser posible antes de que la batería esté vacía.
- El divisor consume siempre 8,4 V / 37,5 kΩ ≈ 0,22 mA.

### 5.4 OLED: solo con alarma activa

- **Comportamiento:** la pantalla está **apagada** (`SSD1306_DISPLAYOFF`, el panel deja de emitir)
  mientras la FSM no esté en `EST_ALARMA`. Al entrar a ALARMA se enciende y muestra:
  - línea 1: `ALARMA` y la prioridad (alta / media / baja);
  - línea 2 (texto grande): nombre corto de la **alarma principal** (la de mayor prioridad; la
    misma que hoy elige `fsm_demo` y el aviso del dashboard), p. ej. `FC ALTA`, `ELECTRODO`,
    `PAUSA`, `BATERIA`;
  - línea 3: `sin confirmar` / `confirmada` y `+N` si hay más alarmas activas.
  Al volver a ADQ_ECG se apaga.
- **Tarea `t_ui`** en el núcleo 0, prioridad baja. Solo redibuja cuando cambia lo que muestra
  (alarma principal, estado de confirmación o N), no a una tasa fija. El lazo publica una copia
  atómica de `{estado_fsm, codigo principal, prioridad, confirmada, n_activas}`.
- **Por qué así:** en reposo no hay tráfico I2C ni consumo del panel; el costo de `display()` (que
  la fase 0 mide) solo aparece al cambiar la alarma. Igual se mide el jitter del lazo **con una
  alarma forzada**, que es el peor caso.
- **Queda fuera por ahora:** FC, presión y batería en la pantalla, y la presión en vivo con "NO
  MOVERSE" durante la medición. Esa información va al dashboard (§5.5). Si se quiere el aviso de
  medición en la portátil, es una excepción simple de agregar en `t_ui` (§7).
- `Wire.begin(21, 22, 400000)`.

### 5.5 Nodo cuidador: comunicación y dashboard con la presión

Hoy (`prueba_cuidador` + `data/`) el cuidador reenvía al navegador los bloques, `vivo_t` y los
eventos; `app.js` ya decodifica `EV_PRESION` y muestra PAS/PAD, pero el panel dice "Presión
simulada hasta tener el circuito". Cambios para V5:

| Parte | Archivo | Cambio |
|---|---|---|
| Última medición al conectar | `cuidador_v5/main.cpp` | Guardar el último `EV_PRESION` (como el historial de alarmas) y enviarlo a cada navegador que se conecta: hoy, si el navegador se abre después de la medición, no la ve |
| Medición en vivo | `app.js`, `index.html` | Con `estado_fsm = EST_MED_PRESION`: presión del brazalete (`presion_actual_x10`), subfase (inflando / desinflando / analizando) y "No mover el brazo" |
| Resultado | `app.js` | PAS/PAD/PAM, FC durante la medición, n.º de oscilaciones; nombres de todos los códigos de error, incluido "inflado insuficiente" si se agrega |
| Alarmas | `app.js`, `reporte.js` | Bits nuevos de `vivo_t.fallas` (batería baja, presión alta, presión baja) en `ALM` y en el aviso |
| Tara | `index.html`, `app.js`, `cuidador_v5/main.cpp` | Botón "Tarar sensor" con aviso de desconectar la manguera → `{op:"tara"}` por WebSocket → `OP_TARA_PRESION` por CTRL |
| Reporte de la sesión | `lib/resumen` (+ test nativo), `reporte.html/js` | Tabla de mediciones de presión (hora, PAS/PAD/PAM, FC, código); hoy `resumen` solo procesa alarmas y FC |
| Curva de la medición (opcional) | `app.js` | Si los bloques `FLUJO_PRESION` viajan por BLE (~46 B/s a 11,5 Hz, **estimado**), dibujar la curva del desinflado y las oscilaciones al terminar |
| Aviso "simulada" | `index.html` | Se quita |

`data/` es una sola carpeta para todos los entornos del cuidador: los cambios deben tolerar una
portátil vieja (sin `fase_presion`), para que `prueba_cuidador` siga funcionando.

## 6. Plan por fases (cada una con su prueba de aceptación)

| Fase | Contenido | Aceptación (medir en la placa) |
|---|---|---|
| — | **Implementado todo; el orden de prueba en la placa está en `docs/GUIA_PRUEBAS_V5.md`** | — |
| 0 | Recablear según §4. `verif_pines_v5`: ECG, leads-off, HX711 sin espera, batería, OLED (incluye on/off) y vibrador | Cada periférico responde en su pin; el motor vibra 1 s y no se mueve al reiniciar; se anotan t_lectura del HX711, t de `display()` y V de batería vs multímetro |
| 0b | `prueba_presion_v5`: inflado manual hasta ≥ 160 mmHg, análisis con `osc` al bajar de 30 y resultado en OLED y serie (adelanto de la fase 5, sin ECG ni BLE) | 3 maniobras contra el monitor comercial; `fs` ≈ 11,5 Hz; un inflado a 140 mmHg aborta con `inflado_insuficiente`. En el PC, la captura brazo1 da 123,2/70,8 (PAM 87,8), igual que v4 y Python |
| 1 | `portatil_v5` copiando `prueba_portatil` (ECG + BLE + SD, sin cambios funcionales); fija `espressif32@6.9.0` | Igual que hoy: FC correcta, BLE con el cuidador, SD escribiendo |
| 2 | Motor vibrador en lugar del LED (patrones con LEDC) | Una alarma de FC dispara los pulsos; confirmar desde el dashboard cambia el patrón; la calidad del ECG no cae a "ruido" al vibrar |
| 3 | Batería: módulo `bateria` + test nativo + lectura en el lazo + `AL_BATERIA_BAJA` (bit nuevo en `fallas`) | Tensión dentro de ±0,05 V del multímetro en 3 puntos; % estable |
| 4 | OLED solo con alarma (`t_ui`) | Apagada sin alarma; con una alarma forzada muestra la correcta y `+N`; se apaga al terminar; **jitter del lazo sin cambio** respecto de la fase 1 |
| 5 | Presión en la portátil: HX711 en el lazo, FSM manual, `t_bp` con `osc`, `EV_PRESION` a SD/BLE, cambios de contrato de §5.1; vibrador inhibido durante la medición | Mismo resultado que holter v4 sobre la misma maniobra; el ECG no pierde muestras durante la medición |
| 6 | Cuidador V5 (`cuidador_v5` + `data/` + `resumen`), §5.5 | Medición en vivo y resultado en el dashboard; un navegador abierto después ve la última medición; tara desde el dashboard; reporte con la tabla de presión |
| 7 | Medición completa con el entorno `medicion`: carga de CPU por núcleo, jitter, heap libre, stack de cada tarea | Heap libre > 30 KB (**umbral a fijar**); sin descartes en las colas en 30 min |

## 7. Decisiones pendientes (del grupo, no del código)

1. ¿HX711 (canal B, como el banco) o el módulo con **HX710B** para la portátil? Mismo protocolo,
   otra cantidad de pulsos y ganancia fija 128 (saturaba a ~80 mmHg sin la resistencia en
   paralelo). Cambia el driver.
2. `fs_hz` para 11,5 Hz (décimas de Hz o HX711 a 80 Hz). "Inflado insuficiente" ya existe como
   motivo de aborto de `fsm_presion`; falta decidir si pasa a `enum codigo_presion` del contrato.
3. Patrón del vibrador con la alarma confirmada (apagado o pulso periódico). En el código: apagado
   (`recordatorio_ms = 0` en `lib/vibrador`; poner 30000 para un pulso cada 30 s).
4. Umbral de la alarma de batería baja (% o tensión) y qué pasa con la presión bajo 6,5 V. Provisional en el
   código: baja bajo 7,0 V, se levanta sobre 7,2 V.
5. Corriente y tensión nominal del motor vibrador real.
6. Umbrales de presión alta / baja para `AL_PRESION_ALTA` / `AL_PRESION_BAJA`. Provisionales en el código:
   PAS ≥ 160 o PAD ≥ 100 (alta), PAS ≤ 90 (baja). Con el objetivo de inflado en 160, una PAS ≥ ~150 no se
   puede medir (sale "inflado insuficiente"): la alarma por PAS alta exige inflar más.
7. ~~Reusar `vivo_t.bomba_on` como `fase_presion`~~: hecho (mismo byte, `FORMATO_VERSION` sigue en 1).
8. OLED con varias alarmas: ¿la principal y `+N` (propuesta) o rotar entre ellas? ¿Excepción para
   mostrar "midiendo presión, no moverse"?

## 8. Riesgos a vigilar

- **Ruido del motor y de la bomba en el ECG** por el riel compartido: mirar el ECG en vivo con el
  vibrador activo; si aparece, separar rieles o filtrar (LC) la alimentación del motor.
- **Jitter del muestreo de ECG** al agregar el HX711 (sección crítica) y la OLED (I2C en el
  núcleo 0): medir con `medicion` antes y después.
- **Memoria:** buffers de presión (2 × 16 KB) + espacio de trabajo de `osc` (11,5 KB) + pool de
  la SD (8,5 KB) + NimBLE + stacks. Medir el heap libre en la fase 7.
- **Compatibilidad portátil ↔ cuidador:** los cambios de contrato de la fase 5 cambian lo que el
  cuidador decodifica; cargar ambos nodos con la misma versión del contrato.
- **Artefactos cruzados:** vibración durante la presión (inhibir) y movimiento del brazo durante
  el ECG (ya cubierto por la calidad de señal).
