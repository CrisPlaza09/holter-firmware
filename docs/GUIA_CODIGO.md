# Holter v3 — Guía del código

Proyecto II, IEE2913 Diseño Eléctrico (PUC), Grupo 11 · Firmware: Cris · Versión v3, 27-09-2026

Este documento explica **todo el código de `holter_v3.zip`**, módulo por módulo (las decisiones de
arquitectura están en `docs/ARQUITECTURA.md`, actualizado a v3): qué problema
resuelve cada pieza, cómo lo resuelve, por qué se decidió así, cómo se verificó y qué falta.
Está pensado para abrir un chat nuevo junto con el zip.

**Primer mensaje sugerido para ese chat:**

> Adjunto `holter_v3.zip` y `GUIA_CODIGO.md`. Quiero entender el código a fondo siguiendo el
> roadmap de la sección 3, etapa por etapa. En cada etapa explícame primero el problema que
> resuelve y después la matemática y el código, con las derivaciones completas. Antes de afirmar
> un número, verifícalo corriendo el código.

**Forma de trabajo que funciona en este proyecto:** Cris escribe o pega el código; el chat guía,
justifica y revisa. Primero el problema, después la derivación formal paso a paso. Todo número
que se afirme debe haberse corrido. Nada de lo que depende del hardware real está verificado
todavía (ver sección 8).

---

## 1. Qué hace el sistema

Un Holter cardiovascular no diagnóstico: una **portátil** (ESP32 + AD8232) adquiere ECG de una
derivación, detecta latidos, calcula FC y calidad de señal, genera alarmas y empaqueta todo en
bloques con CRC; un **nodo cuidador** (otra ESP32) recibe por BLE y lo muestra en una página web
servida en su propio punto de acceso WiFi.

```
┌──────────────────────── PORTÁTIL (ESP32) ────────────────────────┐
│ AD8232 ─► ADC (GPIO34) ─► núcleo 1: loop() a 250 Hz               │
│                             │                                     │
│                             ▼                                     │
│   lib/cadena ── por muestra: qrs ─► (latido) fc                   │
│              └─ cada 1 s:  fc ─► calidad ─► alarmas ─► fsm_demo   │
│                             │                                     │
│      bloques del segundo: EVENTOS (si se cerró) · ECG · DETECTOR  │
│                         + vivo_t + eventos urgentes               │
│                             │ cola FreeRTOS (nunca bloquea)       │
│                             ▼                                     │
│   núcleo 0: t_comms ─► BLE periférico (lib/fragmentos)            │
│              CTRL◄  DATOS►  ACK◄  VIVO►  ALARMA►                  │
│   GPIO27 / LED: apagado · parpadea (sin confirmar) · fijo         │
└──────────────────────────────┬────────────────────────────────────┘
                               │ BLE (MTU 247, fragmentos de 240 B)
┌──────────────────────────────▼──── NODO CUIDADOR (ESP32) ─────────┐
│ BLE central: reensambla + bloque_verificar (CRC)                  │
│   ├─► lib/resumen (acumulado por minuto, 22 KB para 24 h)         │
│   ├─► historial de alarmas (para recargas de la página)           │
│   └─► cola ─► WebSocket /ws  (AsyncWebServer + LittleFS)          │
└──────────────────────────────┬────────────────────────────────────┘
                               │ WiFi AP "Holter-Cuidador"
┌──────────────────────────────▼───────── NAVEGADOR ────────────────┐
│ data/index.html + app.js : traza, FC, calidad, estado, alarmas    │
│ data/reporte.html + reporte.js : reporte acumulado y CSV          │
│ "Confirmar" ─► {"op":"ack"} ─► CTRL ─► EV_ACK_ALARMA              │
└───────────────────────────────────────────────────────────────────┘
```

**Principios que atraviesan todo el código** (heredados de `ARQUITECTURA.md` §2):

1. **Módulos puros sin hardware.** Todo el cálculo (`qrs`, `fc`, `calidad`, `alarmas`,
   `fsm_demo`, `cadena`, `bloques`, `fragmentos`, `resumen`) no incluye `Arduino.h`: se compila y
   prueba en el PC. Los programas de `src/` solo ponen hardware, colas y radio alrededor.
2. **Un solo contrato de datos** (`lib/contratos/contratos.h`): el mismo bloque se escribe en la
   SD, viaja por BLE y llega a la página.
3. **Se guarda el crudo**; lo procesado que se guarda son las **decisiones** (bloque DETECTOR y
   eventos), no la señal filtrada, que es reproducible.
4. **Acceso a memoria con `memcpy`**: el Xtensa del ESP32 lanza una excepción ante un acceso
   desalineado; el x86 no. Los tests se compilan con `-fsanitize=alignment` para detectarlo en el PC.

---

## 2. Estado de cada módulo

| Módulo / programa | Qué es | Estado | Tests |
|---|---|---|---|
| `lib/contratos` | Formato de todo dato (bloques, eventos, vivo, BLE) + CRC32 | Completo (v3) | `test_crc` 4 |
| `lib/bloques` | Armar, cerrar (CRC) y verificar bloques | Completo | `test_bloques` 16 |
| `lib/qrs` | Pan-Tompkins v2 con rechazo de artefactos | Completo | `test_qrs` 7 |
| `lib/fc` | Frecuencia cardíaca desde los R | Completo | `test_fc` 4 |
| `lib/calidad` | Clase de calidad por segundo (ECG-5) | Completo | `test_calidad` 10 |
| `lib/alarmas` | Alarmas fisiológicas y técnicas (ALM-1…5) | Completo para el 25 % | `test_alarmas` 18 |
| `lib/fsm_demo` | FSM de demostración REPOSO → ADQ ⇄ ALARMA | Completo (demo) | `test_fsm_demo` 4 |
| `lib/cadena` | Todo lo anterior junto + empaquetado por segundo | Completo | `test_cadena` 12 |
| `lib/fragmentos` | Fragmentación BLE y reensamblado | Completo | `test_fragmentos` 10 |
| `lib/resumen` | Acumulado por minuto para el reporte | Completo | `test_resumen` 12 |
| `lib/ecg_sintetico` | Generador de ECG sintético (pruebas) | Completo (del esqueleto) | — |
| `src/prueba_qrs` | Banco de prueba: AD8232 → CSV por serie | Completo | en la placa (v1) |
| `src/medicion` | Instrumentación: tiempos, carga, jitter, memoria | Compilado, probado en QEMU | — |
| `src/ble_tx`, `src/ble_rx` | Prueba de throughput BLE | Compilado | — |
| `src/prueba_portatil` | Flujo completo de la portátil (con microSD desde el 14-10) | Compilado | — |
| `lib/almacen` | Registro en archivos: sesiones, casillas fijas, `f_sync`, recuperación tras corte | Completo (14-10) | `test_almacen` 15 |
| `lib/logger`, `lib/pool_bloques` | `t_logger` (SD, reintento de montaje) y buffers fijos | Completo (14-10), compilado | — |
| `src/prueba_sd` | Banco de la microSD: latencia, recuperación, integridad | Compilado | — |
| `tools/revisar_sesion.py`, `tools/simular_sd` | Revisión de una carpeta de sesión; sesión de ejemplo en el PC | Completo | probado con `simular_sd` |
| `src/prueba_cuidador` | Nodo cuidador + web + reporte | Compilado | — |
| `data/` | Dashboard y reporte (HTML/JS/CSS) | Completo | `probar_pagina` 33 + `probar_reporte` 23 |
| `tools/arnes` | Reinyección de capturas en el PC | Completo | — |
| `adquisicion`, `dsp`, `fsm`, `sistema`, `presion`, `energia`, `seguridad`, `reloj`, `sesion`, `eventos`, `telemetria`, `fuente_ecg`, `ble_*`, `web_cuidador`, `cuidador` | Arquitectura final planeada | **Esqueleto** (interfaces, sin implementar) | — |

En total: 116 tests nativos (Unity 2.6.0), 56 verificaciones de página, y pruebas de mutación en
todos los módulos completos.

---

## 3. Roadmap para entenderlo

Ocho etapas, cada una con un objetivo y con lo que deberías poder explicar al terminar. El orden
sigue el camino de los datos: de la muestra al navegador.

| Etapa | Qué leer | Al terminar deberías poder explicar… | Ejercicio |
|---|---|---|---|
| 1. El contrato | `contratos.h`, `crc32`, `bloques` | Por qué todo viaja en bloques de tamaño fijo, qué cubre el CRC, por qué se valida `n_items` antes del CRC, por qué `memcpy` | `pio test -e native -f test_bloques`; romper el orden de validación y ver el fallo de AddressSanitizer |
| 2. Detección de QRS | `qrs.h/.cpp`, §4.4 | Cada etapa de Pan-Tompkins, los umbrales adaptativos, la onda T y las tres reglas de artefacto | Correr el arnés sobre `reposo_01` y graficar con `graficar_etapas.py` |
| 3. FC | `fc.h/.cpp` | Por qué la mediana, por qué el promedio de RR y no el RR instantáneo, por qué 20–240 lpm y ventana extendida | Derivar el error de ±8 ms de un RR y su efecto en lpm |
| 4. Calidad | `calidad.h/.cpp` | Evidencia, prioridad, persistencia asimétrica y por qué bloquear el reaprendizaje | Ver `segundos.csv` del arnés en el tramo con movimiento |
| 5. Alarmas y FSM | `alarmas`, `fsm_demo` | Condición verdadera/falsa/desconocida, histéresis, pausa y su margen, LED | `tools/arnes/tiempo_alarma.cpp` |
| 6. La cadena | `cadena.h/.cpp` | Qué sale cada segundo, el bloque DETECTOR, cuándo se cierra el bloque de eventos, el reloj | `test_cadena`; leer un `DET00000.BIN` con `leer_bloques.py` |
| 7. BLE y cuidador | `fragmentos`, `prueba_portatil`, `prueba_cuidador` | Roles, características, fragmentación, colas entre núcleos, orden de envío | Seguir una alarma desde la cadena hasta la página y de vuelta |
| 8. Página y reporte | `data/*.js`, `resumen`, `tools/probar_pagina` | Decodificación binaria con `DataView`, resumen por minuto, cobertura, saltos de reloj | `npm test` en `tools/probar_pagina` |

---

## 4. Módulo a módulo

### 4.1 `lib/contratos` — el formato de todos los datos

**Problema.** La SD, el BLE y la página tienen que hablar exactamente el mismo idioma, y los
datos tienen que poder verificarse (¿llegó entero?) y ubicarse (¿dónde está el segundo 5000?).

**Solución: el bloque.** Cabecera fija de 32 B + payload de ítems iguales.

```
cabecera_bloque_t (32 B, little-endian, packed)
 byte  0  magic      "HLTR" (0x52544C48)       identifica un bloque al leer un archivo
       4  version    FORMATO_VERSION (1 desde v3; leer_bloques.py avisa si lee otra)
       5  flujo      0 ECG · 1 PRESION · 2 EVENTOS · 3 DETECTOR
       6  fs_hz      250 (ECG y DETECTOR), 125 (presión), 0 (eventos)
       8  seq        correlativo por flujo, nunca se reinicia en la sesión
      12  t0_ms      hora de la primera muestra / evento
      20  n_items    cuántos ítems válidos
      22  bytes_item 2 (ECG), 4 (presión), 32 (evento), 8 (detector)
      23  calidad    máscara CAL_* (leads-off, saturación, hueco, reloj ajustado)
      24  frontend   de dónde vino la señal (define la escala offline)
      25  cal_version
      26  sesion
      28  crc32      CRC de la cabecera (con este campo en 0) + payload válido
```

**Cuatro flujos (v3)** y por qué:

| Flujo | Contenido | Bloques | Tamaño fijo | Por día |
|---|---|---|---|---|
| ECG | 250 muestras crudas int16 | 1 por segundo | 532 B | ~46 MB |
| DETECTOR | resumen del segundo + hasta 11 candidatos | 1 por segundo, mismo `seq` que el ECG | 128 B | ~11 MB |
| EVENTOS | alarmas, confirmaciones, transiciones, hora | se cierra al llenarse (15) o ante algo urgente | 512 B | casi 0 en operación normal |
| PRESION | crudo del front-end durante la medición | 1 por segundo mientras mide | 532 B | ~3 MB (96 mediciones de ~60 s) |

El tamaño **fijo** permite ubicar cualquier `seq` en O(1) en la SD:
`archivo = seq / 3600`, `offset = (seq mod 3600) · tamaño`. El costo es el relleno, y por eso el
bloque de eventos no se cierra cada segundo (ver la explicación de almacenamiento en
`TEMAS_PENDIENTES.md` §1).

**Otros tipos del contrato:** `evento_t` (32 B: id, hora, tipo, estado del dispositivo y 16 B de
datos según el tipo), `det_item_t` (8 B: resumen o candidato), `vivo_t` (24 B de telemetría a
1 Hz), `resultado_presion_t` (16 B), `sesion_meta_t` (48 B) y los mensajes BLE (`ctrl_msg_t`,
`ack_msg_t`, `frag_hdr_t`). Cada tamaño está fijado con `CT_STATIC_ASSERT`: si alguien cambia un
campo, el código no compila.

**Cambios hechos en estas sesiones (formato 1; hay que avisar a Luis y Thomas):** `AL_PAUSA`, `EST_ALARMA`,
el campo `prioridad` en la alarma, `delta_ms` de `EV_SYNC_RTC` como `int64_t` (con `int32_t` se
saturaba en la primera sincronización: el salto de "ms desde el encendido" a hora Unix es de
~1,8·10¹² ms), el flujo DETECTOR y `EV_FC` dejado sin usar.

**CRC32** (`crc32.cpp`): el de zlib/Ethernet (polinomio reflejado 0xEDB88320), con tabla de 16
entradas (64 B). Detecta cualquier error de un bit y todas las ráfagas de hasta 32 bits.

### 4.2 `lib/bloques` — armar y verificar

`bloque_iniciar` → `bloque_agregar_*` → `bloque_marcar_calidad` → `bloque_cerrar` (calcula el
CRC) y, del otro lado, `bloque_verificar`. Tres decisiones importantes:

1. **Validar antes del CRC.** `bloque_verificar` revisa magic, versión, flujo, `bytes_item`,
   `n_items` ≤ capacidad y largo recibido **antes** de calcular el CRC: un `n_items` corrupto
   (60000) haría que el CRC leyera 120 kB fuera del buffer. La prueba de mutación lo confirma con
   AddressSanitizer.
2. **`memcpy` siempre.** La cabecera se lee a una copia local; ningún puntero casteado.
3. **Marcar antes de cerrar.** Cambiar la máscara de calidad después de `bloque_cerrar` invalida
   el CRC (hay un test que lo documenta).

### 4.3 `lib/ecg_sintetico` — señal de prueba

Genera ECG como suma de gaussianas P-Q-R-S-T, con variabilidad de RR (±5 % uniforme), ruido
blanco, deriva sinusoidal de 0,25 Hz e interferencia de 50 Hz configurables, sobre 1650 mV de
continua (como la salida del AD8232). La onda T por defecto imita la de la captura D3: bifásica,
con un lóbulo negativo de ~44 % de R a ~208 ms, que es el caso difícil para la regla de onda T. Marca cada R real, lo que permite comprobar que el detector anota el latido cerca
del R verdadero (`test_detector_anota_cada_latido_cerca_del_r_real`). Cambiar `g.cfg.fc_lpm` en
marcha simula saltos de ritmo (lo usa `tiempo_alarma`).

### 4.4 `lib/qrs` — Pan-Tompkins v2

**Problema.** Encontrar cada QRS en una señal con ruido de red, deriva y artefactos de movimiento,
en tiempo real, muestra a muestra, con memoria acotada.

```
crudo ─► MA N=5 ─► pasa-banda 5–15 Hz ─► derivada ─► (·)² ─► integración 150 ms ─► umbrales
 x        ma         bp (2 biquads)       d            c          mwi (38 muestras)    SPKI/NPKI
                                                                                          │
                     ubicación del R: máx |bp| en la ventana previa  ◄── candidato ◄──────┘
                     reglas v2: saturación · amplitud > 3× · correlación < 0,90 → artefacto
```

| Etapa | Por qué |
|---|---|
| Promedio móvil N = 5 | Cero exacto en 50 Hz si fs = 250 Hz: H(f) = sin(5πf/fs)/(5 sin(πf/fs)) se anula en f = fs/5 |
| Pasa-banda 5–15 Hz (Butterworth, 2 biquads) | Concentra la energía del QRS; atenúa onda T, deriva y ruido muscular |
| Derivada de 5 puntos | Realza las pendientes empinadas del QRS |
| Cuadrado | Todo positivo y enfatiza lo grande |
| Integración de 150 ms | "Joroba" de ancho similar al QRS; su pico es el candidato |
| Umbrales SPKI/NPKI | Promedios exponenciales (peso 1/8) de picos de señal y de ruido; THR1 = NPKI + 0,25(SPKI − NPKI) |
| Refractario 200 ms | Imposible fisiológicamente dos QRS tan cerca |
| Onda T | Candidato a 200–360 ms con pendiente < ½ del QRS previo → ruido |
| Reaprendizaje | 3 s sin latidos (+ retardo de decisión) → reaprender umbrales |

**v2, rechazo de artefactos** (lo que distingue esta versión): un candidato sobre el umbral se
descarta si (a) hubo saturación **sostenida** del ADC (racha ≥ 8 muestras) a menos de 320 ms, (b) su pico supera 3× la referencia,
o (c) su forma en el pasa-banda correlaciona < 0,90 con una **plantilla** construida con los
primeros 8 latidos. Resultado en `reposo_01`: 0 detecciones falsas durante el movimiento (v1
tenía ~10), y un latido real detectado en pleno movimiento (28,17 s, correlación 0,994).

**Funciones agregadas para la calidad:** `qrs_bloquear_reaprendizaje` (no reaprender mientras la
señal está saturada o suelta) y `qrs_reaprender` (reaprender umbrales sin tocar filtros ni
plantilla al recuperarse la calidad).

**Estado interno:** `qrs_estado_t` de 2056 B; todo el estado en un struct (sin globales), lo que
permite tener dos detectores en paralelo en un test.

### 4.5 `lib/fc` — frecuencia cardíaca

Guarda los últimos 24 R. Cada segundo: toma los R de los últimos 10 s (extendiendo hasta 15 s si
hay menos de 5, para bradicardias marcadas), valida cada RR (20–240 lpm y a ≤ 20 % de la
mediana), y promedia los válidos. FC inválida si hay < 4 RR válidos o el último R es de hace > 3 s.

**Por qué el promedio y no el RR instantáneo:** cada R tiene hasta ±4 ms de error (una muestra);
un RR, ±8 ms. A 150 lpm (RR = 400 ms), 8 ms son +3,1 lpm, más que la tolerancia de ±2 lpm de
ECG-4. Promediando N RR consecutivos, los extremos internos se cancelan:
RR_prom = (t_RN − t_R0)/N ⇒ error ≤ 8/N ms.

**Por qué 20 lpm (v2.2):** con el límite en 30 lpm había un hueco de 20–30 lpm sin ninguna alarma
(ni FC válida ni pausa). Ahora `FC_RR_MAX` = 750 muestras = 3 s = el umbral de pausa: todo
intervalo ≤ 3 s es un RR medible y > 3 s es pausa.

**Consecuencia de la mediana:** un cambio de ritmo no se refleja hasta que ocupa ~la mitad de la
ventana. Funciona como filtro contra ráfagas cortas, y explica el tiempo hasta la alarma (5 s
para FC alta antes de sumar persistencia).

### 4.6 `lib/calidad` — ¿sirve la señal de este segundo?

```
evidencia del segundo (prioridad):  DESCONECTADO > SATURACION > RUIDO > (limpio)
                                    LO+/LO−        racha ≥ 8 en  NPKI/SPKI > 0,5 o ≥ 2 artefactos de forma
                                                   el borde

clase:  APRENDIENDO ──(QRS terminó)──► VALIDA ──(evidencia)──► mala ──(3 s limpios)──► APRENDIENDO
                                        (degrada en el mismo segundo)   (pide reaprender)
```

Decisiones clave: **la FC inválida no es evidencia** (una pausa real deja la FC inválida con la
señal limpia; marcarla ruido suprimiría su alarma); **persistencia asimétrica** (degradar de
inmediato, recuperar tras 3 s limpios); **bloquear el reaprendizaje solo con SATURACION o
DESCONECTADO**, no con RUIDO (la evidencia de ruido sale de los propios umbrales: congelarlos
podía dejar la clase atrapada en RUIDO para siempre).

### 4.7 `lib/alarmas` — ALM-1 a ALM-5

| Alarma | Clase | Prioridad | Condición | Persistencia |
|---|---|---|---|---|
| Pausa | fisiológica | alta | > 3 s sin R (+ 400 ms de margen de decisión) con calidad válida | inmediata |
| FC alta | fisiológica | media | FC > 120 | 3 s |
| FC baja | fisiológica | media | FC < 40 | 3 s |
| Electrodo | técnica | media | calidad DESCONECTADO | 5 s |
| Calidad | técnica | baja | calidad RUIDO o SATURACION | 15 s (provisional) |

Cada segundo la condición es **verdadera, falsa o desconocida**; la desconocida congela los
contadores (un artefacto no puede ni activar ni apagar una fisiológica). Histéresis de ±5 lpm y
5 s. Respaldo normativo: AAMI EC13 (paro, bradicardia, taquicardia), IEC 60601-1-8 (fisiológica
vs. técnica, prioridades), Drew 2014 (fatiga de alarmas), Görges 2009 (retardos). Tiempo hasta la
alarma medido: FC alta 7 s, FC baja 10 s (35 lpm), pausa 3,5–4,3 s.

### 4.8 `lib/fsm_demo` — la FSM de demostración

```
REPOSO ──(adquiriendo)──► ADQ_ECG ──(alguna alarma activa)──► ALARMA ──(ninguna activa)──► ADQ_ECG
LED:   apagado                                  parpadea (sin confirmar) · fijo (todas confirmadas)
```

Confirmar no saca de ALARMA (la condición sigue). La principal es la de mayor prioridad. Cada
transición es un `EV_TRANSICION_FSM` con la causa. **No es la arquitectura final** (FSM del
sistema + FSM de presión, `ARQUITECTURA.md` §8): se reemplaza cuando exista la presión.

### 4.9 `lib/cadena` — el núcleo que junta todo

Es lo que la arquitectura llama `t_dsp`, en forma pura. Una llamada por muestra; al cerrar cada
segundo entrega:

| Salida | Qué es | A dónde va |
|---|---|---|
| `eventos[0..1]` | 0, 1 o 2 bloques de eventos cerrados | SD y DATOS (**primero**) |
| `ecg` | bloque ECG del segundo | SD y DATOS |
| `detector` | bloque DETECTOR del segundo (mismo `seq`) | SD y DATOS |
| `vivo` | telemetría | VIVO |
| `urgentes[]` | alarmas, confirmaciones, transiciones | ALARMA (indicación) |
| `evt_seg[]` | todos los eventos del segundo | registro por serie y pruebas |
| `led`, `estado_fsm` | para el LED y la depuración | GPIO27 |

**El bloque DETECTOR** (128 B): ítem 0 = resumen (FC, calidad, NPKI/SPKI, RR válidos, banderas:
aprendiendo, bloqueado, desborde, FC válida); ítems 1–11 = cada candidato con su decisión (ruido,
refractario, onda T, QRS, artefacto), su posición relativa al inicio del segundo (puede ser
negativa: el R de un candidato decidido al comienzo del segundo cae en el anterior), su
correlación con la plantilla y el motivo si es artefacto.

**El bloque de eventos** se cierra al llenarse (15) o si en el segundo hubo algo urgente (alarma,
confirmación, transición hacia o desde ALARMA, cambio de hora). En operación normal no se cierra
ninguno: sin relleno en la SD. Triple buffer: el abierto + hasta 2 cerrados en el mismo segundo.

**Orden de envío: EVENTOS primero.** Un cambio de hora cierra el bloque de eventos; si llegara
después de los bloques ECG/DETECTOR que ya usan el reloj nuevo, el receptor vería un salto.

**El reloj:** t(n) = offset + 4·n ms. Sin hora, offset = 0 (ms desde el encendido). La hora llega
del navegador (`OP_SET_HORA`); si el bloque del segundo aún no tiene muestras, se corrige su `t0`;
si ya tiene, se marca `CAL_RTC_AJUSTADO`.

**Errores encontrados al escribirla (y cubiertos por tests):** el evento de hora caía en un bloque
que se iba a reinicializar; el `t0` del bloque vacío no se corregía; los urgentes se borraban
antes de entregarlos.

### 4.10 `lib/fragmentos` — BLE de a trozos

Una notificación BLE lleva hasta MTU − 3 bytes (244 con MTU 247). Cada fragmento =
`frag_hdr_t` (índice y total) + hasta 240 B del bloque: un bloque ECG de 532 B son 3 fragmentos.
El reensamblador acepta solo fragmentos en orden; uno fuera de orden, repetido o que no cabe
descarta el bloque en curso; un índice 0 siempre empieza uno nuevo. **Reensamblar no valida:**
después hay que pasar por `bloque_verificar`.

### 4.11 `lib/resumen` — el reporte acumulado

Cada bloque DETECTOR suma un segundo al minuto que le corresponde (FC mín/media/máx, segundos con
FC válida, segundos por clase de calidad); cada bloque de eventos alimenta el registro de alarmas
(inicio, confirmación, fin). 14 B por minuto: 24 h = 20 KB. Detecta sesión nueva (otro id, o
`seq` y reloj que retroceden), ignora bloques repetidos y **corrige saltos de reloj** por
`EV_SYNC_RTC` o, si ese bloque se perdió, por el `t0` del DETECTOR que se aparta > 2 s de lo
esperado. Se serializa en binario (cabecera 76 B + minutos + alarmas) para la página.

### 4.12 Los programas de `src/`

| Programa | Para qué | Cómo |
|---|---|---|
| `prueba_qrs` | Capturar la señal real con todas las etapas del QRS | AD8232 a 250 Hz, CSV de 16 columnas por serie a 921600 baudios; `guardar_qrs.py` la guarda por etapa |
| `medicion` (+ `medicion_80`) | Medir tiempos, carga, jitter y memoria | Cadena completa; `ESP.getCycleCount()` alrededor de cada etapa; una línea `S,...` por segundo; `medir.py` resume |
| `ble_tx` / `ble_rx` | Throughput BLE | Bloques reales a máxima velocidad; el receptor verifica CRC y cuenta perdidos |
| `prueba_portatil` | Flujo completo | Núcleo 1: muestreo + cadena; cola; núcleo 0: `t_comms` envía. CTRL recibe hora y confirmaciones |
| `prueba_cuidador` | Nodo cuidador de prueba | Central BLE → verificación → resumen/historial → cola → WebSocket; sirve `data/` desde LittleFS |

`prueba_portatil` muestrea con **espera activa** (`while micros() < próximo`), igual que el banco
de prueba. La arquitectura final usa un timer de hardware que notifica a `t_acq` (fase 4).

### 4.13 La página (`data/`)

`app.js` decodifica los mensajes binarios con `DataView` (little-endian, mismos offsets que
`contratos.h`): `[1][bloque]`, `[2][vivo_t]`, `[3][evento_t]`, `[4][reporte]`. La traza se
reproduce a 250 muestras/s con ~1 s de retardo (como un monitor de cabecera) y un filtro solo de
visualización (promedio móvil + pasa-altos 0,5 Hz): **el crudo es lo que se guarda**. Las
alarmas se deduplican por `id` (llegan por ALARMA y en el bloque). El aviso rojo de ALARMA usa
`vivo_t.fallas` (bit i = `ALM_i`), no los eventos, para no depender de haberlos recibido todos.
`reporte.js` pide `{"op":"reporte"}` cada 30 s y dibuja resumen, tendencia, calidad, tabla de
alarmas y CSV.

### 4.14 Herramientas (`tools/`)

| Herramienta | Qué hace |
|---|---|
| `arnes/arnes.cpp` | Reinyecta `x.csv` en el PC con la misma lógica de la placa; escribe las etapas, `segundos.csv` (entradas de calidad por segundo) y `alarmas.csv`; `--comparar` contrasta con la placa |
| `arnes/tiempo_alarma.cpp` | Tiempo hasta la alarma al estilo AAMI EC13, con 20 semillas |
| `guardar_qrs.py`, `graficar_etapas.py` | Capturar desde la placa y graficar cada etapa |
| `leer_bloques.py` | Lector offline de los 4 flujos (CRC con zlib, independiente del C): muestras, resumen por segundo, candidatos y eventos decodificados |
| `medir.py` | Captura de `medicion` y `ble_rx`, envío de comandos, resumen (fs real por regresión, ppm) |
| `probar_pagina/` | Simulador del cuidador (cadena real) + jsdom: prueba el dashboard y el reporte sin placas |
| `modelo_qrs.py` | Modelo de referencia en Python — **desactualizado (v1)** |

---

## 5. Diagramas de secuencia

**Una alarma, de punta a punta:**

```
Portátil (núcleo 1)           t_comms (núcleo 0)       Cuidador               Navegador
cadena: 3 s sin R ──► EV_ALARMA id=30 (urgente)
  FSM → ALARMA, EV_TRANSICION                         
  bloque EVENTOS cerrado ──► cola ──► DATOS (3 frag) ──► reensambla, CRC ──► [1][bloque]
  vivo.fallas bit 0 ────────► cola ──► VIVO ───────────────────────────────► [2][vivo] → aviso rojo
  urgentes ─────────────────► cola ──► ALARMA (indica) ─► historial ───────► [3][evento] → lista
  LED parpadea                                                              usuario: "Confirmar"
                                                        CTRL ◄── {"op":"ack","id":30}
cadena_confirmar(30) ◄── cola ◄── CTRL
  próximo segundo: EV_ACK_ALARMA ──► (mismo camino) ─────────────────────► "confirmada"; LED fijo
  ritmo vuelve + 5 s: EV_ALARMA activa=0, FSM → ADQ ─────────────────────► "finalizada"; LED apagado
```

**Qué sale en cada segundo (orden):** `[EVENTOS cerrados]` → `ECG` → `DETECTOR` → `vivo_t` →
`urgentes`.

---

## 6. Cómo se verificó

| Técnica | Qué asegura | Dónde |
|---|---|---|
| Tests unitarios (Unity 2.6.0, el de PlatformIO) | Comportamiento de cada módulo | `test/`, 97 tests |
| Sanitizadores (ASan, UBSan, alignment) | Sin lecturas fuera de buffer ni accesos desalineados | todas las suites |
| Pruebas de mutación | Que los tests detectan cuando el código se rompe | por módulo; se reforzaron los tests que no detectaban |
| Reinyección (arnés) | Que el PC reproduce las decisiones de la placa | `reposo_01`: mismos 27 latidos que la placa |
| Cruce C ↔ Python | Formato binario correcto con una implementación independiente | `leer_bloques.py` (zlib) |
| Navegador simulado (jsdom) | Que la página muestra lo correcto | `probar_pagina`, `probar_reporte` |
| Compilación para ESP32 | APIs del core 2.0.17, NimBLE 2.5.1, AsyncWebServer 3.12.1 | todos los `src/` |
| Emulador QEMU | Que `medicion` arranca y corre estable | variante sintética |

**Límites honestos:** los tiempos del emulador no valen; nada se ha probado en la placa desde el
QRS v2; `pio test` y `pio run` en el PC de Cris aún no se han corrido con estos entornos; los
umbrales de artefacto y calidad salen de una sola captura.

---

## 7. Números de referencia

| Magnitud | Valor |
|---|---|
| `qrs_estado_t` / `fc_estado_t` / `alarmas_t` / `cadena_t` / `resumen_t` | 2056 / 100 / 124 / 7856 / 22 564 B |
| Flash / RAM estática: `prueba_portatil` | 602 KiB / 44 KiB |
| Flash / RAM estática: `prueba_cuidador` | 1108 KiB / 77 KiB (de 1920 KiB de partición `min_spiffs`) |
| Retardo de decisión del QRS | 244–256 ms (sintético), hasta 276 ms (real) |
| Tiempo hasta la alarma | FC alta 7 s, FC baja 10 s (35 lpm), pausa 3,5–4,3 s |
| Almacenamiento por día | ECG 46 MB + DETECTOR 11 MB + presión ~3 MB ≈ 60 MB |
| En vivo por BLE | ~660 B/s (ECG + DETECTOR) + 24 B/s de vivo |
| `reposo_01` | 30 s, 27 latidos en reposo (71,7 lpm), movimiento desde los 25 s |

---

## 8. Pendientes conocidos del código

- **Fase 4:** adquisición con timer de hardware y `t_acq`, `sistema` (colas y tareas),
  presión simulada (E10), FSM real.
- **Almacenamiento:** `logger` (SD), `pool_bloques`, histórico por BLE con marca de agua.
- **Energía:** lectura de batería, apagado seguro.
- **Alarma técnica de pérdida de comunicación** (`AL_SIN_COMUNICACION`, ALM-3).
- **Procesamiento offline** (OFF-1…6) sobre `leer_bloques.py`.
- `modelo_qrs.py` desactualizado (implementa el QRS v1).
- Todo lo que depende de la placa: `MEDICIONES_LUNES.md`.

---

## 9. Glosario

**AD8232**: front-end analógico de ECG. **Bloque**: unidad de datos del contrato. **Candidato**:
máximo local de la integración, que el detector clasifica. **Cebar**: llevar los filtros a
régimen con la primera muestra. **CRC**: código que detecta corrupción. **FSM**: máquina de
estados. **MTU**: tamaño máximo de un paquete ATT en BLE. **NPKI/SPKI**: niveles adaptativos de
ruido y de señal. **Plantilla**: forma promedio de los QRS en el pasa-banda. **seq**: correlativo
de bloques de un flujo. **vivo_t**: telemetría de 1 Hz. **Watchdog**: temporizador que reinicia
si una tarea deja de responder.
