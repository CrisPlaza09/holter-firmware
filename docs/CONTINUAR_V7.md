# Holter G11 — Continuidad V7 → V8

Proyecto II, IEE2913 (PUC), Grupo 11 · 11-11-2026 · Responsable del firmware: Cristóbal Plaza (Cris)

Este documento traspasa el estado del firmware al terminar V7 y define lo que queda por construir. Se
adjunta a un chat nuevo junto con `holter_v7.zip` (la última versión del código).

---

## Prompt sugerido para el chat nuevo

> Adjunto `holter_v7.zip` y `CONTINUAR_V7.md`. Lee primero el documento completo y después revisa el código
> que menciona antes de proponer nada. Vamos a construir la **V8** del firmware del Holter (portátil + nodo
> cuidador), tema por tema en el orden de la §5, **uno a la vez**. En cada tema:
> (1) revisa cómo está implementado hoy y dime qué encontraste, con referencias a archivos y funciones;
> (2) explícame el problema y las alternativas de diseño, con su justificación (si hay matemática, paso a
>     paso), y espera que elija antes de programar si la decisión no es obvia;
> (3) dame el código completo de lo que cambia, respetando la estructura del repo (lógica en módulos puros
>     de `lib/` con tests nativos, `main` mínimo) y verificado: tests nativos, `tools/probar_pagina` y
>     compilación para la ESP32 (`tools/compilar_esp32`);
> (4) dame la prueba de aceptación en la placa y los comandos para correrla.
> No avances al tema siguiente hasta que te pase el resultado. No cambies el mapa de pines ni el layout de
> `contratos.h` sin decírmelo explícitamente. Antes de afirmar un número (tiempos, memoria, corrientes),
> verifícalo o márcalo como estimación. Máximo una pregunta abierta por respuesta.

---

## 1. Qué hay hoy (V7)

### 1.1 Funciona y está probado en la placa

| Área | Estado |
|---|---|
| ECG | Muestreo a 250 Hz (ADC interno), QRS v2.2, FC, calidad, alarmas con confirmación (v3–V5) |
| BLE + dashboard | Portátil → cuidador → WebSocket → página: ECG en vivo, FC, alarmas, presión, batería |
| Presión automática | Botón "Medir presión" del dashboard → la bomba infla **a fondo** hasta 180 mmHg y se apaga → el pitutito desinfla → análisis oscilométrico bajo 30 mmHg → purga rápida. Probado 11-11-2026: 6 mediciones válidas en el brazo, inflado en 41–48 s, corte en 180,0–180,4 mmHg, desinflado a 2,9–3,0 mmHg/s |
| Diagnóstico de abortos | Línea `#ABORTO motivo=…` con el estado completo; el motivo viaja en `EV_PRESION` (`resultado_presion_t.motivo`) y el dashboard lo muestra |

### 1.2 Escrito pero sin probar en la placa

- **microSD** (`lib/logger`, `lib/almacen`, `lib/pool_bloques`): probado solo en el PC (`test_almacen`,
  `tools/simular_sd`). En todas las pruebas de V7 la portátil arrancó con `#sd sin tarjeta`.
- Batería real: en las pruebas el pin del divisor estaba puenteado a 3,3 V (de ahí "15,62 V").
- PI de inflado (`lib/inflado_pi`, `-D INFLADO_PI`): se descartó el 10-11 en favor de bomba a fondo; queda
  en el código, probado solo en simulación.

### 1.3 Circuito neumático (decisión del 10-11-2026)

```
bomba (GPIO14) ──┬── brazalete
                 ├── sensor MPS20N0040D + HX711 (DT 33, SCK 25)
                 ├── solenoide NA de PURGA RÁPIDA (GPIO13) ─────────────── aire
                 └── solenoide NA de BLOQUEO (GPIO26) ── "pitutito" ────── aire
```

| Fase (`lib/neumatica`) | Bomba | Bloqueo (26) | Purga (13) | Termina |
|---|---|---|---|---|
| REPOSO | 0 | abierta | abierta | pedido del cuidador |
| INFLANDO | a fondo | cerrada | cerrada | p ≥ objetivo (180) |
| DESINFLANDO | 0 | abierta: el pitutito desinfla | cerrada | p < 30 (se analiza) |
| PURGANDO | 0 | abierta | abierta | p < 5 o 30 s |

Solenoides normalmente abiertas (energizada = cerrada): un reset o corte descarga el brazalete.
Drivers TIP122 (Darlington) con 1 kΩ de base. Pitutito: fuga ∝ p, τ ≈ 28 s.

### 1.4 Mapa de pines de la portátil

| Periférico | ESP32 |
|---|---|
| AD8232 OUTPUT · LO+ · LO− | 34 · 4 · 16 |
| HX711 DT · SCK | 33 · 25 |
| Batería (divisor 30 k/7,5 k) | 32 |
| OLED SDA · SCL | 21 · 22 |
| Vibrador | 27 |
| Bomba · purga rápida · bloqueo | 14 · 13 · 26 |
| microSD SCK · MISO · MOSI · CS | 18 · 19 · 23 · 5 |

Libres: 17, 35, 36, 39. Evitados: 0, 2, 12, 15, 6–11, ADC2.

### 1.5 Entornos y comandos

| Entorno | Qué es |
|---|---|
| `portatil_v7` | Firmware integrado de la portátil |
| `cuidador_v7` | Nodo cuidador (BLE → WebSocket) + `data/` |
| `prueba_inflado_v7` | Solo neumática + HX711: `p` medir, `k120` mantener para calibrar, `iNN` duty fijo, `a`, `t`, `c` |
| `native` | Tests de módulos puros (210) |

```
pio run -e cuidador_v7 -t uploadfs --upload-port COM5
pio run -e cuidador_v7 -t upload --upload-port COM5
pio run -e portatil_v7 -t upload --upload-port COM4
pio device monitor -e portatil_v7 --port COM4        # log en logs/; 'c' activa la curva (líneas C,N)
```

(Los COM cambian según el puerto USB; verificar con `pio device list`.) Sin PlatformIO (chat):
`bash tools/compilar_esp32/preparar.sh`, `bash tools/compilar_esp32/tests_nativos.sh`,
`bash tools/compilar_esp32/compilar_v7.sh`, `cd tools/probar_pagina && npm install && npm test`.

---

## 2. Problema abierto de hardware: el HX711 se reinicia con la bomba

**Síntoma** (logs del 11-11-2026, dos sesiones, 7 mediciones). Durante el INFLANDO, 0 a 6 veces por
medición, el HX711 deja de entregar datos:

1. llega una lectura absurda con el crudo cerca de 0 (≈ −40 000 a −82 000 cuentas, "−18 mmHg") o −1;
2. **~1,0–1,1 s sin lecturas** (DT no baja);
3. vuelven las lecturas correctas.

Ocurre **solo con la bomba encendida** (sobre todo al arrancar) y **nunca en el desinflado** (bomba
apagada). Con el sensor sano a ~11,5 lecturas/s fuera de esos huecos.

**Interpretación** (no medida con instrumentos): el HX711 se reinicia por una caída de su alimentación o
por interferencia en DT/SCK (si SCK queda en alto > 60 µs el HX711 se apaga; al volver, ~400 ms de
asentamiento a 10 SPS). La bomba (6 V, TIP122) es la fuente probable.

**Mitigación en firmware (V7, ya hecha)**: sin lecturas por 500 ms la bomba hace PAUSA (no se infla sin
presión conocida); vuelven → sigue. Aborta solo si el hueco pasa 3 s (`-D SIN_ABORTO_SIN_LECTURAS` lo
desactiva). La primera lectura tras un hueco > 300 ms se descarta. Avisos `#aviso presión: …` en el log.
Las mediciones terminan bien; cada hueco agrega ~1 s al inflado.

**Corrección pendiente (hardware)**: desacoplar VCC del HX711 (10–100 µF + 100 nF junto al módulo) o darle
regulador propio; masa de la bomba por un camino separado hasta la fuente; diodo de rueda libre de la
bomba; alejar DT/SCK de los cables de la bomba. Verificar con osciloscopio el VCC del HX711 con la bomba
encendida.

---

## 3. Calibración: estado

### 3.1 Sensor (k, cuentas/mmHg)

Vigente: k = −29 590 (21-10-2026, con manómetro). Probablemente sigue válida: la tara del 11-11
(−599 638 / −600 190) es casi igual a la de entonces (−597 672), mismo sensor y HX711. Ya no hay manómetro.
Alternativas: manómetro de agua en U (13,6 mm de agua = 1 mmHg) con `k` de `prueba_inflado_v7`; o ganancia
desde la PAM de un monitor que la muestre (el Braun usado no la muestra). Se ajusta con
`-D HX_K_CUENTAS=… -D HX_CAL_VERSION=2`.

### 3.2 Algoritmo (razones R_s, R_d) contra monitor comercial (Braun)

Tres pares **secuenciales** (Holter y ~2 min después el monitor), mismo brazo, 11-11-2026. Datos en
`mediciones/v7_braun_11-11/`: curvas `medicion_1..3.csv` (extraídas del log, líneas `C,`), el log
completo y `referencia.csv` con los valores de ambos equipos:

| # | Holter | Monitor | Dif. PAS | Dif. PAD | Pulso H / M | R_s* | R_d* |
|---|---|---|---|---|---|---|---|
| 1 | 120/76 (PAM 85) | 120/61 | +0,1 | +14,5 | 89 / 84 | 0,50 | 0,45 |
| 2 | 122/70 (PAM 76) | 118/69 | +3,9 | +1,5 | 84 / 76 | 0,60 | 0,60 |
| 3 | 118/60 (PAM 88) | 99/59 | +18,5 | +1,2 | 81 / 65 | 0,84 | 0,66 |
| | | | **+7,5 ± 9,9** | **+5,7 ± 7,6** | | 0,65 | 0,57 |

R_s* = A_s(PAS_monitor)/A_máx y R_d* = A_s(PAD_monitor)/A_máx sobre la envolvente de `lib/osc`
(reproducida fuera de la placa con el mismo código; da los mismos resultados). Actuales: 0,50 / 0,70.

**Conclusión**: no cambiar las razones todavía. La dispersión viene del protocolo (mediciones secuenciales;
el pulso bajó de 84 a 65 en 8 min, la persona se relajaba; el par 3 domina). Con las medias el sesgo baja
pero la DE no mejora, y es en la misma muestra.

**Pendiente** (se cortó porque se descargaron las pilas): 8–10 pares, 2–3 personas, 5 min de reposo,
simultáneos en brazos opuestos o secuencia monitor → Holter → monitor (comparar con el promedio), CSV
activado (`c`). Luego R_s, R_d con validación cruzada (dejar uno fuera). Para el informe: comparación
preliminar, no validación (ISO 81060-2 pide 85 sujetos, media ≤ 5 y DE ≤ 8 mmHg).

### 3.3 Curva de descarga y bomba

Pitutito: τ ≈ 28 s, tasa medida 2,9–3,0 mmHg/s en el segmento analizado. Bomba en el brazo: ~4,4 mmHg/s
(180 mmHg en 41–48 s). `tools/sintonizar_pi.py` estima K y τ desde un log con líneas `N,` (activar `c`).

---

## 4. Otras notas

- Batería: verificar el divisor con la batería real (con 2S el pin debe quedar ≈ 1,7 V; 3124 mV = ADC
  saturado). Calibrar con `-D BAT_GANANCIA=… -D BAT_OFFSET_MV=…`.
- `lib/bomba` (botón en GPIO15) quedó sin uso.
- La CPU de la portátil corre a 240 MHz; el grupo decidió 80 MHz (29-09) y falta probarlo.
- Pendiente antiguo: cambio en `lib/fc` (`FC_TOLERANCIA`).

---

## 5. Lo que queda por construir (V8), en este orden

### 5.1 Presión objetivo configurable desde la página — HECHO en V7.1 (13-11-2026)

V7.1: `OP_FIJAR_OBJETIVO_PRESION` (160 o 180 mmHg, en `desde_seq`); el cuidador guarda el valor (180 por
defecto), lo reenvía a la portátil en cada conexión y a cada navegador (`{"tipo":"objetivo",…}`); con una
medición en curso se aplica al terminar. Además: alarmas de presión alta/baja desactivadas
(`cadena_config_t.alarmas_presion = false`; `-D CON_ALARMAS_PRESION`) y sin límite de tiempo de inflado
(tiempo total 300 s). No se guarda en NVS (lo recuerda el cuidador). Lo que sigue es el análisis previo.

Hoy el objetivo es fijo: `fsm_presion_config_auto()` → `p_objetivo = 180`. Se quiere elegir 160 / 180 (u
otro valor) desde el dashboard.

- Contrato: un `op_ctrl` nuevo (p. ej. `OP_FIJAR_OBJETIVO_PRESION`, valor en `ctrl_msg_t.desde_seq` en
  mmHg) — agregar un valor de enum no cambia el layout. Validar rango en la portátil (p. ej. 140–220) y
  no aplicarlo con una medición en curso.
- Portátil: cambiar `med.fsm.c.p_objetivo`; decidir si se guarda en NVS (`Preferences`) para que
  sobreviva un reinicio. Ojo: la PAS medible queda bajo el objetivo (si no, `inflado insuficiente`); la
  alarma de presión alta (PAS ≥ 160) pierde sentido con objetivo 160.
- Cuidador y página: control (selector o campo) + mostrar el objetivo vigente. Hoy `vivo_t` no lo lleva:
  decidir cómo informarlo de vuelta (¿byte libre? ¿evento?) sin cambiar el layout.

### 5.2 Revisar y corregir los estados

Hoy hay tres máquinas de estado superpuestas; revisar qué está implementado antes de proponer cambios:

| Máquina | Dónde | Estados |
|---|---|---|
| `fsm_demo` (del 25 %, "no es la final") | `lib/fsm_demo` | REPOSO → ADQ_ECG ⇄ ALARMA, ADQ_ECG ⇄ MED_PRESION (alarmas tienen prioridad) |
| `fsm_presion` | `lib/fsm_presion` | REPOSO, INFLANDO, DESINFLANDO, LISTA, ABORTADA |
| `neumatica` | `lib/neumatica` | REPOSO, INFLANDO, DESINFLANDO, PURGANDO |

El contrato define además `EST_DESCARGA_BRAZALETE`, `EST_FALLA` y `EST_APAGADO_SEGURO`, **sin uso**.
Observaciones: durante la purga y el análisis `vivo_t.estado_fsm` sigue en MED_PRESION (la fase va en
`fase_presion`); una alarma durante la medición pasa la FSM a ALARMA y `vivo_t` deja de decir que se mide;
no hay estado de FALLA (p. ej. HX711 deshabilitado, SD caída) ni de apagado seguro (batería crítica).
`ARQUITECTURA.md` describe la FSM final esperada. Decidir: completar `fsm_demo` o reemplazarla.

### 5.3 Comunicación: ¿es redundante el CRC32?

Cada bloque lleva CRC32 (`lib/contratos/crc32`, `bloque_verificar`) y viaja fragmentado al MTU
(`lib/fragmentos`). La capa de enlace BLE ya tiene CRC-24 por paquete y retransmisión. Revisar con
cuidado antes de quitar nada: el CRC32 también cubre (a) el reensamblado de fragmentos (pérdida u orden de
notificaciones, que no tienen acuse en la capa ATT), (b) la microSD (los mismos bloques se guardan y se
leen después) y (c) el camino hasta el servidor/página. El cuidador hoy cuenta `crc` malos: revisar logs
para ver si alguna vez fue > 0. Medir el costo real (tiempo de CPU por bloque) antes de decidir.

### 5.4 Almacenamiento en microSD

Nunca probado en la placa (`docs/GUIA_PRUEBAS_SD.md`, banco `prueba_sd`). Debe guardar los datos **crudos**:
hoy guarda ECG crudo (mV del ADC), DETECTOR, EVENTOS y PRESION (mmHg × 1000) por sesión, en archivos por
flujo y por hora, con recuperación tras cortes (`lib/almacen`, `lib/logger`, `tools/revisar_sesion.py`,
`tools/leer_bloques.py`). Tareas: probar el cableado y la latencia en la placa con `prueba_sd`, luego en
`portatil_v7` con una sesión de 30–60 min; revisar con `revisar_sesion.py` (huecos, cortes, cobertura);
decidir si la presión debería guardarse además en cuentas del HX711 (hoy se guarda ya calibrada).

### 5.5 Terminar la comunicación: histórico y reanudación

Hoy todo es en vivo: lo que se genera sin conexión no llega nunca al cuidador. Piezas que ya existen en el
contrato pero sin implementar:

- `OP_PEDIR_DESDE` (CTRL): la portátil responde `"#ctrl histórico desde N: no implementado (60 %)"`.
- `ack_msg_t` (característica ACK): la portátil tiene `AckCb` vacío y el cuidador no envía ACK.
- `vivo_t.seq_ecg_actual`: permite al cuidador saber cuánto le falta.
- `logger.h`: "Pendiente (60 %): leer el histórico (`almacen_leer`) para `OP_PEDIR_DESDE`. `almacen` no es
  seguro entre tareas: esas lecturas deben pasar por `t_logger`."

Objetivo: cada nodo sabe hasta dónde llegó (marca de agua por flujo y sesión, persistente en el cuidador);
al reconectar, el cuidador pide desde su marca, la portátil lee de la SD y envía el histórico sin
interrumpir el vivo (repartiendo el ancho de banda medido en las pruebas BLE), y los ACK mueven la marca.
Depende de 5.4 (la SD debe funcionar). Decidir dónde guarda el cuidador lo recibido (hoy solo un resumen
por minuto en RAM, `lib/resumen`, y el reenvío a la página).
