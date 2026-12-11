# Holter v3 — Temas pendientes para estudiar a fondo

Proyecto II, IEE2913 Diseño Eléctrico (PUC), Grupo 11 · 27-09-2026

Este documento reúne **lo que falta** del proyecto, tema por tema: por qué importa (qué requisito
del enunciado lo exige), los conceptos, las derivaciones, las decisiones abiertas y qué leer.
Está pensado para abrir un chat nuevo junto con `holter_v3.zip`, `GUIA_CODIGO.md` (que explica
lo que ya está hecho) y `ARQUITECTURA.md` (las decisiones vigentes, actualizado a v3).

**Primer mensaje sugerido para ese chat:**

> Adjunto `holter_v3.zip`, `GUIA_CODIGO.md` y `TEMAS_PENDIENTES.md`. Quiero estudiar a fondo los
> temas pendientes, empezando por el almacenamiento (§1). Para cada tema: primero el problema y
> por qué importa, después la derivación completa paso a paso, y al final qué decisión tenemos
> que tomar. Busca fuentes para respaldar lo que irá al informe y marca lo que no se pueda
> verificar.

**Advertencia:** los valores marcados con **(verificar)** salen de memoria o de fuentes
secundarias; antes de citarlos en el informe hay que confirmarlos en la fuente primaria.

---

## 0. Mapa de pendientes

| § | Tema | Requisitos | ¿Para el 25 % o el 60 %? | Depende de |
|---|---|---|---|---|
| 1 | Almacenamiento, memoria y descarga | EMB-1…3, MON-5, MON-6 | 60 % (registro construido; falta histórico) | placa con microSD |
| 2 | Adquisición con timer y FreeRTOS (fase 4) | ECG-1, EMB-5 | 25 % | nada (se puede en el PC + QEMU) |
| 3 | Presión arterial oscilométrica | PRE-1…5 | simulada 25 %, real 60 % | circuito (Luis y Thomas) |
| 4 | Procesamiento offline | OFF-1…6 | 60 % (obligatorio) | nada |
| 5 | Energía y autonomía | PWR-2, PWR-6, PWR-7 | medición 25 %, resto 60 % | placa |
| 6 | Tiempo y reloj | EMB-1 | 60 % | DS3231 |
| 7 | Seguridad eléctrica | PWR-3…5 | informe | hardware |
| 8 | BLE: throughput e histórico | MON-3…6 | medir 25 %, histórico 60 % | placas |
| 9 | Alarmas pendientes | ALM-3 | 25 % (comunicación), 60 % (resto) | — |
| 10 | Trazabilidad requisito → evidencia | todos | informe | — |
| 11 | Material para la próxima exposición | — | informe | — |
| 12 | Hallazgos de las pruebas de detección (29-09) | ECG-4, ECG-5, ALM-2, ALM-3 | 25 % | placa |

---

## 1. Almacenamiento, memoria y descarga de datos

**Por qué los profesores lo mencionaron.** No es "guardar en una SD": es el punto donde chocan
casi todas las restricciones del sistema a la vez (tasa de datos × 24 h contra RAM, velocidad de
la SD, energía, ancho de banda BLE y consistencia del tiempo), y además decide qué se puede
validar después.

### 1.1 Cuánto se genera

Con los tamaños fijos del contrato v3:

| Flujo | Bloques por día | Tamaño | Por día |
|---|---|---|---|
| ECG | 86 400 (1/s) | 532 B | 532 × 86 400 = 45 964 800 B ≈ **46,0 MB** |
| DETECTOR | 86 400 (1/s) | 128 B | 128 × 86 400 = 11 059 200 B ≈ **11,1 MB** |
| PRESION | 96 mediciones × ~60 s | 532 B | 96 × 60 × 532 ≈ **3,1 MB** |
| EVENTOS | casi 0 en operación normal; 1–2 por episodio de alarma | 512 B | **< 0,1 MB** |
| **Total** | | | **≈ 60 MB/día** |

Con una microSD de 4 GB (≈ 3,9 GB útiles en FAT32): 3,9·10⁹ / 60·10⁶ ≈ **65 días**. La capacidad
no es el problema; los problemas son los de las secciones 1.3 a 1.6.

### 1.2 Qué guardar: crudo, procesado y decisiones

Hay tres categorías de "dato procesado", y conviene separarlas porque la respuesta es distinta
para cada una:

| Qué | ¿Se puede reconstruir desde el crudo? | ¿Se guarda en v3? | Por qué |
|---|---|---|---|
| Señal filtrada (etapas del QRS) | **Sí**, con el mismo código (arnés) | No | Duplicaría ECG (+46 MB/día) y la descarga BLE (~+80 %), sin información nueva |
| Decisiones del detector (dónde vio cada R, por qué descartó candidatos, FC y calidad del segundo) | Solo volviendo a correr el algoritmo con exactamente el mismo estado | **Sí**, flujo DETECTOR | Es lo que permite validar lo que el equipo hizo en ese momento (OFF-3, ECG-4) |
| Eventos (alarmas, confirmaciones, transiciones, hora) | No: dependen de la interacción con el usuario y del reloj | **Sí**, flujo EVENTOS | ALM-5 exige registrarlos |

**El argumento de reproducibilidad, con su límite honesto.** El arnés reinyecta `x.csv` de la placa
y obtiene los mismos 27 latidos que la placa. Pero los valores intermedios no son idénticos bit a
bit: queda un residuo de ~10⁻⁵ relativo entre el PC y el Xtensa. Por eso guardar las decisiones
tiene valor propio: si algún día un candidato cae justo en un umbral y el PC decide distinto, el
bloque DETECTOR dice qué decidió el equipo.

**Respuesta al comentario de los profesores** ("evaluar si conservar simultáneamente crudos y
procesados"): sí se conservan ambos en el sentido útil: el crudo completo y **todo lo que el
procesamiento decidió**, alineado segundo a segundo por `seq`, a un costo de ~24 % sobre el crudo.
La señal filtrada no, porque es reproducible y costaría duplicar la descarga. Opción abierta: un
"modo validación" que guarde también la señal filtrada en sesiones cortas, para comparar el filtro
embebido con el del PC.

### 1.3 La SD no escribe en tiempo constante

La tasa media es trivial (60 MB/día ≈ 700 B/s; una SD por SPI hace del orden de 1 MB/s). El
problema es la **latencia**: la tarjeta tiene un controlador interno que borra y reescribe flash
en unidades grandes, y mientras lo hace mantiene la línea ocupada. La especificación SD permite
que una escritura tarde hasta **250 ms** en tarjetas SDHC **(verificar: SD Physical Layer
Simplified Specification, "write timeout")**.

A 250 Hz, 250 ms son **62 muestras**. Si la tarea que adquiere esperara a la SD, se perderían. De
ahí la arquitectura:

```
t_acq (prioridad 23) ─► pool de 16 bloques en RAM (≈ 8,5 KB = 16 s) ─► t_logger (prioridad 10) ─► SD
        nunca espera                         amortigua la latencia                 puede bloquearse
```

**Derivación del tamaño del pool.** Si la SD puede quedar ocupada T_max y cada segundo se llenan
k bloques (ECG + DETECTOR + a veces EVENTOS o PRESION: k ≤ 4), el pool debe cubrir al menos
k·T_max más un margen para el `f_sync` y para ráfagas de latencia. Con T_max = 0,25 s el mínimo
teórico es 1 bloque; 16 bloques cubren 4 s de SD bloqueada con los cuatro flujos activos. El
número no es el problema: el problema es **medir** la latencia real de la tarjeta que usen, porque
varía mucho entre marcas (dato para el lunes con la SD de Thomas).

### 1.4 El sistema de archivos y los cortes de energía

FAT32 guarda el contenido del archivo en clústeres, y aparte, la tabla FAT (qué clústeres forman
el archivo) y la entrada de directorio (el tamaño del archivo). Al escribir, los datos van a la
tarjeta, pero la FAT y el tamaño **solo se actualizan con `f_sync` o al cerrar**.

- **Si se corta la energía entre dos `f_sync`**, el archivo queda con el tamaño del último
  `f_sync`, aunque haya datos físicamente escritos después. `ARQUITECTURA.md` propone `f_sync`
  cada ~10 s (pérdida máxima ≈ 10 s) y de inmediato ante una alarma.
- **Recuperación al arrancar:** recorrer el último archivo hacia atrás hasta el último bloque con
  `magic` y CRC válidos, y continuar desde el `seq` siguiente. Para esto sirven el `magic`, el
  CRC y el tamaño fijo: un bloque cortado a la mitad se detecta y se descarta.
- **Costo de `f_sync`:** escribe FAT y directorio, que están siempre en los mismos sectores. Con
  1 cada 10 s son 8640 al día; el controlador de la tarjeta reparte el desgaste, pero conviene no
  hacerlo en cada bloque.
- **Alineación:** un bloque de 532 B cruza el límite de sector de 512 B. FatFs lo resuelve con su
  buffer de sector, pero escribir en trozos de ~4 KB (como propone la arquitectura) reduce las
  lecturas-modificaciones-escrituras.

**Por qué tamaño fijo.** Ubicar el segundo s en O(1): archivo = s / 3600, offset = (s mod 3600)·532.
Sin tamaño fijo haría falta un índice aparte (otro archivo que también puede corromperse). El
costo es el relleno, y eso llevó al cambio de v3: con un bloque de eventos por segundo, casi
vacío, los eventos habrían ocupado 512 × 86 400 ≈ 44 MB/día, casi todo ceros; en v3 el bloque
se cierra solo al llenarse o ante algo urgente.

**Energía:** la SD consume picos de ~100 mA al escribir (por eso el condensador de 10–47 µF del
diseño). Escribir en ráfagas cada varios segundos, en vez de un poco cada segundo, permite que la
tarjeta pase más tiempo en reposo.

### 1.5 La RAM del ESP32

El ESP32 tiene 520 KB de SRAM; para datos quedan del orden de 300 KB, y la pila BLE y el WiFi se
llevan una parte importante (en el emulador, `medicion` sin radio arranca con 346 KB de heap
libre; con BLE hay que medirlo el lunes). Una hora de ECG son 1,9 MB: **la RAM solo puede
amortiguar segundos**; las 24 h viven en la SD.

Presupuesto pendiente (`ARQUITECTURA.md` §12), con lo que ya se conoce:

| Uso | Tamaño |
|---|---|
| `cadena_t` (qrs + fc + calidad + alarmas + bloques) | 7,9 KB |
| Pool de bloques (16 × ~536 B) | 8,5 KB |
| Cola hacia BLE (12 mensajes) | 6,4 KB |
| Buffer oscilométrico (presión) | ~9 KB (estimado) |
| FatFs (sector + estructuras) | ~4–5 KB **(verificar)** |
| Stacks de 6–7 tareas | ~25–30 KB |
| NimBLE | a medir |

### 1.6 Descargar las 24 h por BLE (MON-5)

El enunciado pide descargar automáticamente los registros no transmitidos al reconectar. Con
60 MB/día:

| Throughput real | Tiempo para 1 día |
|---|---|
| 30 kB/s (supuesto sin medir) | 60·10⁶ / 30·10³ = 2000 s ≈ **33 min** |
| 10 kB/s | ≈ 1,7 h |
| 60 kB/s | ≈ 17 min |

El mecanismo diseñado es la **marca de agua**: el cuidador confirma (`ACK`) hasta qué `seq`
recibió y guardó cada flujo; la portátil guarda esa marca en la NVS y **nunca borra lo que no esté
confirmado**. Al reconectar, el cuidador pide desde la marca (`OP_PEDIR_DESDE`), intercalando la
descarga con el envío en vivo (~0,7 kB/s).

**La pregunta que falta responder, y que conviene plantear a los profesores:** ¿dónde quedan las
24 h en el lado del cuidador? El cuidador no tiene SD, y su partición de archivos es de 128 KB:
no caben 60 MB. Opciones: (a) SD también en el cuidador, (b) el cuidador reenvía a un PC, (c) el
registro completo se revisa offline sacando la SD de la portátil y el cuidador solo guarda el
resumen (lo que ya hace el reporte). Es una decisión de alcance, no solo técnica.

### 1.7 Estado (14-10-2026)

Construido: `lib/almacen` (organización, huecos en cero, buffers de 4 KB, `f_sync` cada 10 s y tras
eventos, recuperación tras corte con salto de seq), `lib/logger` (`t_logger`, reintento de montaje),
`lib/pool_bloques`, banco `prueba_sd` y `tools/revisar_sesion.py`. Detalle y pruebas en
`ARQUITECTURA.md` §4 y `GUIA_PRUEBAS_SD.md`. Decididos: `f_sync` cada 10 bloques ECG y tras cada bloque
de eventos (punto 2) y la organización por carpetas (punto 5).

### 1.8 Decisiones abiertas de esta sección

1. Latencia real de la SD (medirla con `prueba_sd`) y tamaño definitivo del pool.
2. Frecuencia de `f_sync` (10 s propuesto) y política ante alarma.
3. Dónde viven las 24 h del lado del cuidador (1.6).
4. Si se implementa el "modo validación" con la señal filtrada.
5. Cómo se organizan las carpetas por sesión y los archivos por flujo (propuesta: `/S0007/ECG00000.BIN`, `DET…`, `EVT…`, `PRE…`, `SESION.BIN`).

---

## 2. Adquisición con timer de hardware y FreeRTOS (fase 4)

**Por qué:** hoy el muestreo usa espera activa (`while micros() < próximo`): funciona, pero ocupa
el núcleo 1 al 100 % y el período depende del lazo. La arquitectura pide un timer de hardware
(ECG-1 a fs exacta, EMB-5 con tareas).

```
timer HW (250 Hz) ──ISR──► vTaskNotifyGiveFromISR(t_acq)        (la ISR no toca I²C ni ADC)
t_acq:  n = ulTaskNotifyTake(pdTRUE, …)   n > 1 ⇒ se perdieron n−1 ticks: repetir la última
        muestra y marcar CAL_HUECO (un bloque siempre tiene exactamente 250 muestras)
        leer ECG (y presión en ticks alternos) ─► cola ─► t_dsp (cadena) ─► pool ─► t_logger / t_comms
```

**API del timer: cambia entre versiones del core** (aislarlo en `adquisicion`):

| Core Arduino-ESP32 | Configuración a 250 Hz (verificar contra la versión instalada) |
|---|---|
| 2.x (el de `platform = espressif32`) | `timerBegin(0, 80, true)` (1 MHz); `timerAttachInterrupt(t, isr, true)`; `timerAlarmWrite(t, 4000, true)`; `timerAlarmEnable(t)` |
| 3.x | `timerBegin(1000000)`; `timerAttachInterrupt(t, isr)`; `timerAlarm(t, 4000, true, 0)` |

**Presupuesto de tiempo con el ADS1115** (`ARQUITECTURA.md` §5): a 860 SPS una conversión dura
1/860 = 1,163 ms; más ~0,2 ms de I²C a 400 kHz ≈ 1,37 ms. Con ECG y presión en el mismo tick:
2 × 1,37 ≈ 2,75 ms de los 4 ms. A 100 kHz de I²C no alcanzaría: por eso 400 kHz es obligatorio.

**A estudiar:** prioridades y núcleos (tabla de `ARQUITECTURA.md` §12), watchdog de tareas
(`esp_task_wdt`), por qué la ISR debe ir en IRAM (`IRAM_ATTR`), y cómo medir el jitter real con
el timer (debería bajar mucho respecto de la espera activa).

---

## 3. Presión arterial oscilométrica (PRE-1…5)

### 3.1 El principio

Al desinflar lentamente un brazalete sobre la arteria, la presión del brazalete lleva pequeñas
oscilaciones (de ~0,5–3 mmHg) causadas por el pulso. Su amplitud crece a medida que la presión del
brazalete baja hacia la presión media arterial (PAM) y luego decrece. La **envolvente** de las
oscilaciones tiene su máximo cerca de la PAM.

```
presión del brazalete (mmHg)          amplitud de las oscilaciones
180 ┐╲                                        ▲         ● máximo ≈ PAM
    │ ╲  desinflado ~2–3 mmHg/s               │       ●   ●
120 │  ╲                                      │     ●       ●
    │   ╲                                     │   ●           ●
 60 │    ╲                                    │ ●               ●
    └─────► t                                 └──────────────────► presión del brazalete
                                                 PAD      PAM      PAS  (lectura de derecha a izquierda)
```

### 3.2 El algoritmo más usado: razones características

1. Separar la componente lenta (desinflado) de las oscilaciones: pasa-banda ~0,5–5 Hz sobre la
   presión, o restar la tendencia.
2. Detectar el pico de cada oscilación (una por latido; el ECG ayuda a ubicarlas).
3. Construir la envolvente (amplitud vs. presión del brazalete) y suavizarla.
4. PAM = presión donde la envolvente es máxima (A_max).
5. PAS = presión, **por encima** de la PAM, donde la envolvente vale R_s·A_max.
   PAD = presión, **por debajo** de la PAM, donde vale R_d·A_max.

Las razones R_s y R_d son empíricas: la literatura reporta valores de R_s ~0,4–0,6 y R_d ~0,6–0,85,
y dependen del dispositivo y de la población **(verificar: Forouzanfar et al., "Oscillometric Blood
Pressure Estimation: Past, Present, and Future", IEEE Reviews in Biomedical Engineering, 2015)**.
PRE-5 pide justificar el método: hay que elegir las razones con una referencia y decir sus
limitaciones.

### 3.3 Control del desinflado

Con la válvula normalmente abierta controlada por PWM, el objetivo es una rampa constante. Se
recomiendan 2–3 mmHg/s para la medición auscultatoria **(verificar: Pickering et al., AHA,
Hypertension 2005)**. Más rápido reduce la resolución (menos oscilaciones por mmHg): a 70 lpm y
3 mmHg/s hay una oscilación cada 3·60/70 ≈ 2,6 mmHg. Un PI sobre la velocidad de desinflado es la
propuesta de la arquitectura.

### 3.4 De cuentas del ADC a mmHg (PRE-2, PRE-3)

Cadena: puente MPS20N0040D (0–40 kPa ≈ 0–300 mmHg) → INA333 (G ≈ 29,7) → ADS1115 (16 bits; con
PGA ±2,048 V, 1 LSB = 4,096 V / 65 536 = 62,5 µV). La sensibilidad del sensor varía entre
unidades, así que la conversión se calibra: p = g·(c − c₀), con c₀ (cero) medido con el brazalete
abierto y g por **mínimos cuadrados** contra un manómetro en varios puntos:

g = Σ(cᵢ − c̄)(pᵢ − p̄) / Σ(cᵢ − c̄)²

Informar el residuo máximo como error de calibración. El contrato ya reserva `cal_version`,
`cal_offset` y `cal_ganancia`.

### 3.5 Seguridad del subsistema

Sobrepresión (~280 mmHg en la arquitectura), tiempo máximo de inflado (fuga), tiempo máximo con el
brazalete presurizado, válvula trabada; y la válvula normalmente abierta desinfla ante cualquier
corte. La norma de tensiómetros automáticos fija límites de presión y de tiempo con el brazalete
inflado **(verificar: IEC 80601-2-30)**.

### 3.6 Para el 25 %: presión simulada (E10)

Generar una rampa de desinflado con oscilaciones sintéticas (gaussianas moduladas por una
envolvente con máximo en una PAM conocida), correr el algoritmo y comparar contra la verdad. Sirve
para probar el algoritmo antes del circuito, igual que el ECG sintético sirvió para el QRS.

---

## 4. Procesamiento offline (OFF-1…6)

**Por qué:** es obligatorio, no depende del hardware, y ya existe la base (`leer_bloques.py` lee
los cuatro flujos).

| Requisito | Qué hacer | Cómo |
|---|---|---|
| OFF-1 | Reconstruir la señal temporal | `leer_bloques.py`: concatenar bloques ECG por `seq`, usar `t0` y fs; huecos por `seq` faltante o `CAL_HUECO` |
| OFF-2 | Filtrado digital | Ver 4.1 |
| OFF-3 | Detectar eventos y FC | Pan-Tompkins offline (el mismo C vía arnés, o Python) y comparar con el DETECTOR |
| OFF-4 | Marcar segmentos malos | Máscara CAL_* por bloque + calidad por segundo del DETECTOR + criterios offline |
| OFF-5 | Crudo vs. procesado | Gráficos superpuestos por segmento |
| OFF-6 | Resumen de métricas | FC media/mín/máx, segmentos descartados, tiempo por calidad |

### 4.1 Filtrado offline: justificar corte, orden y respuesta

Offline se puede usar **fase cero** (`scipy.signal.filtfilt` o `sosfiltfilt`): se filtra hacia
adelante y hacia atrás, la fase se cancela y la magnitud queda elevada al cuadrado, |H|². Ventaja
clave para el ECG: **no deforma** el QRS ni desplaza la ubicación de los R. En tiempo real no se
puede (necesita el futuro), por eso el embebido usa filtros causales.

| Filtro | Propuesta | Justificación |
|---|---|---|
| Pasa-altos (deriva de línea base) | Butterworth, 0,5 Hz | Para monitoreo y FC; los estándares diagnósticos piden 0,05 Hz para no deformar el ST **(verificar: recomendaciones AHA de ECG)**, pero aquí no se mide ST |
| Rechazo de 50 Hz | Notch IIR (Q ≈ 30) o la media móvil ya usada | La red en Chile es 50 Hz; en `reposo_01` el 50 Hz es el mayor pico del espectro (~12 mV) |
| Pasa-bajos | Butterworth, 40 Hz | Coincide con el pasa-bajos analógico del AD8232 (~40,8 Hz) |

El enunciado exige "evitar presentar una señal artificialmente limpia sin explicar el
procesamiento": mostrar siempre el crudo al lado, y la respuesta en frecuencia de cada filtro.

### 4.2 Validación del detector: sensibilidad y predictividad positiva

Se compara cada detección con una referencia (anotaciones a mano o MIT-BIH) con una ventana de
coincidencia de **150 ms** **(verificar: ANSI/AAMI EC57)**:

- VP = detecciones que coinciden con un latido de referencia; FN = latidos sin detección;
  FP = detecciones sin latido.
- Se = VP / (VP + FN) · P+ = VP / (VP + FP).

MIT-BIH Arrhythmia Database: 48 registros de 30 min a 360 Hz (PhysioNet); remuestrear a 250 Hz con
`wfdb`/`scipy`. Pan-Tompkins (1985) reporta ~99,3 % de detección en esa base. Con el bloque
DETECTOR se puede calcular Se y P+ **de lo que hizo el equipo en línea**, sin volver a correr nada.

---

## 5. Energía y autonomía (PWR-2, PWR-6, PWR-7)

### 5.1 Autonomía

C_útil = C_nominal × DoD × η  ·  t = C_útil / I_media

Con un pack 2S de C mAh, usando ~90 % de la capacidad (DoD) y ~85 % de eficiencia de los
reguladores referida a la batería (verificar con la medición), la autonomía para 24 h exige
I_media ≤ 0,9·0,85·C / 24 h. Ejemplo: con C = 2000 mAh, I_media ≤ 64 mA. La estimación del
informe (55 mA) cabe, pero con poco margen: hay que medir, y sumar el consumo de la SD y de las
mediciones de presión (bomba a 6 V, del orden de cientos de mA durante segundos, 96 veces al día).

I_media = Σ Iₖ·(tₖ/T): conviene armar la tabla por modo (adquisición, BLE en vivo, descarga,
escritura SD, bomba) con el tiempo de cada uno en 24 h.

### 5.2 Medir la batería (PWR-2)

Divisor desde el pack a GPIO32 (ADC1: el ADC2 no funciona con WiFi/BLE). Decisión del 26-10-2026: se
usa el módulo del compañero (sensor de voltaje 30 kΩ / 7,5 kΩ), siempre conectado y sin habilitación:
consume 8,4 V / 37,5 kΩ ≈ 0,22 mA, despreciable frente a la ESP32, y debe ir después del interruptor
general. GPIO17 queda libre. (Diseño anterior: MOSFET en GPIO17 solo durante la lectura, ~20 ms.)
Con 11 dB el ADC lee hasta ~2,45 V **(verificar en la hoja del ESP32)**; para 8,4 V (2 × 4,2 V) la
razón del divisor debe ser ≤ 2,45/8,4 ≈ 0,29. `analogReadMilliVolts` usa la calibración de fábrica
(eFuse). El SoC a partir del voltaje es aproximado (la curva OCV del Li-ion es plana en el centro y
el voltaje cae bajo carga): leerlo con poca carga o compensar.

### 5.3 Apagado seguro (PWR-6)

Umbral de batería crítica → desinflar el brazalete, `f_sync`, registrar el evento, avisar al
cuidador, y apagar. El diseño subió el corte del riel de 6 V a ~6,4–6,5 V por el dropout del buck.

---

## 6. Tiempo y reloj

- El cristal del ESP32 deriva del orden de ±10–40 ppm **(verificar)**; con 20 ppm son
  20·10⁻⁶ × 86 400 ≈ 1,7 s/día.
- El DS3231 (TCXO) especifica ±2 ppm entre 0 y 40 °C ≈ 0,17 s/día **(verificar en la hoja)**.
- Anclar el tiempo de las muestras al pulso SQW del DS3231 (GPIO26) permite corregir la deriva del
  cristal: t₀ = t_RTC(último flanco) + (n − k)·4 ms.
- Hoy la hora llega del navegador (`OP_SET_HORA`) y el salto se registra con `EV_SYNC_RTC`
  (`delta_ms` de 64 bits en v3). La medición del lunes (fs real contra el PC durante 15 min) da el
  número real de la placa.

---

## 7. Seguridad eléctrica (PWR-3…5)

- El equipo alimentado por batería es "de alimentación interna"; el riesgo aparece al conectarlo a
  un PC por USB con la persona conectada a los electrodos (camino a tierra de red a través del PC).
  PWR-4 y PWR-5: prohibir esa condición por procedimiento o usar un aislador USB, y justificarlo.
- Límites de corriente de fuga al paciente de IEC 60601-1: para partes aplicadas tipo BF, del
  orden de 100 µA en condición normal y 500 µA en primera falla; tipo CF, 10 µA y 50 µA
  **(verificar en la norma)**. Aunque el proyecto no se certifica, son la referencia para
  justificar las protecciones.
- Protecciones en la entrada: resistencias en serie con los electrodos (limitan la corriente ante
  falla), protección ESD (diodos TVS) y la limitación de corriente del circuito de pierna derecha
  (RLD). Revisar las recomendaciones de la hoja de datos del AD8232 para el circuito de aplicación.

---

## 8. BLE: throughput e histórico

### 8.1 ¿Cuánto se puede esperar? Derivación del máximo teórico

El ESP32 original solo tiene PHY de 1 Mbit/s (BLE 4.2): 1 µs por bit. Con extensión de largo de
datos (DLE), un paquete de enlace lleva hasta 251 B de datos:

- Paquete en el aire: preámbulo 1 + dirección 4 + cabecera 2 + datos 251 + CRC 3 = 261 B = 2088 µs.
- Espacio entre tramas (T_IFS) 150 µs + respuesta vacía del otro lado (10 B = 80 µs) + T_IFS 150 µs.
- Ciclo ≈ 2088 + 150 + 80 + 150 = 2468 µs por paquete.
- Datos útiles: 251 − 4 (L2CAP) − 3 (ATT) = 244 B = 4 (`frag_hdr_t`) + 240 B del bloque.

Máximo teórico ≈ 240 B / 2,468 ms ≈ **97 kB/s**, si el controlador encadena paquetes durante todo
el intervalo de conexión. En la práctica, el ESP32 queda muy por debajo (límites de buffers del
controlador, reparto de radio con WiFi): de ahí la prueba `ble_tx`/`ble_rx`. El supuesto de
30 kB/s nunca se ha medido.

### 8.2 El protocolo del histórico (60 %)

Por flujo: marca de agua en la portátil (NVS), `OP_PEDIR_DESDE`, `ack_msg_t` con "todo seq ≤ N
quedó a salvo", intercalado con el vivo, reanudación tras desconexión y nunca borrar lo no
confirmado. Estudiar: qué pasa si la sesión cambia, cómo se prioriza el vivo sobre el histórico y
qué hace el cuidador con los bloques (ver 1.6).

---

## 9. Alarmas pendientes (ALM-3)

- **Pérdida prolongada de comunicación:** el enunciado la pide explícitamente. Propuesta: en el
  cuidador, si no llega ningún `vivo_t` en 10 s, alarma local en la página; en la portátil,
  evento `AL_SIN_COMUNICACION` si el enlace cae más de X s (y la SD sigue guardando).
- **Batería baja**, **presión excesiva**, **falla de bomba o válvula**: dependen del hardware; los
  códigos ya están en el contrato.
- **FSM real:** las alarmas técnicas críticas deberían llevar a FALLA o APAGADO SEGURO (EMB-5).
- Referencias ya recopiladas: IEC 60601-1-8, IEC 60601-2-27 (excluye Holter), IEC 60601-2-47
  (Holter), ANSI/AAMI EC13, Drew et al. 2014, Görges et al. 2009, guía ACC/AHA/HRS 2018 de
  bradicardia.

---

## 10. Trazabilidad requisito → evidencia (punto 6 de los profesores)

Estado al 27-09-2026. "Verificado" = con evidencia reproducible; "implementado" = escrito y
compilado, sin prueba en hardware.

| Req. | Qué pide | Estado | Dónde | Evidencia |
|---|---|---|---|---|
| ECG-1 | Adquirir ECG | Parcial | `prueba_qrs`, `cadena` | `reposo_01`; fs y jitter: lunes |
| ECG-2 | Red de entrada, protección, polarización | Hardware | AD8232 (Rs, RRLD) | Diseño del circuito |
| ECG-3 | Filtrado analógico + digital | Parcial | AD8232 0,48–40,8 Hz; `qrs` | Espectro de `reposo_01` (50 Hz: −29,8 dB en el pasa-banda) |
| ECG-4 | FC en lpm | Verificado en PC | `fc` | `test_fc`; error ≤ 1,1 lpm en sintético; placa: lunes |
| ECG-5 | Indicador de calidad | Verificado en PC | `calidad` | `test_calidad`; arnés sobre `reposo_01` |
| PRE-1…5 | Presión | Pendiente | `presion` (esqueleto) | — |
| EMB-1 | Marca temporal | Verificado en PC | contrato, `cadena` | `test_cadena` (reloj y sincronización) |
| EMB-2 | Almacenamiento 24 h | Diseño | contrato v3, §1 | ~60 MB/día, SD de 4 GB ≈ 65 días |
| EMB-3 | Descarga/visualización posterior | Parcial | `leer_bloques.py`, reporte | Cruce C ↔ Python |
| EMB-4 | Detección de fallas | Parcial | `calidad`, `alarmas` | Electrodo y saturación; batería y sensor: pendiente |
| EMB-5 | Estados de operación | Demo | `fsm_demo` | `test_fsm_demo`; FSM completa: pendiente |
| PWR-1…7 | Energía y seguridad | Pendiente / lunes | — | Consumo: lunes |
| MON-1 | Dashboard a ≥ 1 Hz | Implementado | `prueba_cuidador`, `data/` | `probar_pagina` 33/33 |
| MON-2 | Variables mostradas | Implementado (sin presión real) | `data/` | `probar_pagina` |
| MON-3 | Protocolo inalámbrico justificado | Implementado | BLE, contrato | Throughput: lunes |
| MON-4 | Anuncio y conexión automática | Implementado | `prueba_*` | Lunes |
| MON-5 | Descarga automática de lo no transmitido | Pendiente (60 %) | Marca de agua (§8.2) | — |
| MON-6 | Almacenamiento local sin conexión | Pendiente | SD | — |
| ALM-1 | Umbrales configurables | Verificado en PC | `alarmas_config_t` | `test_alarmas` |
| ALM-2 | Alarma fisiológica con tiempo mínimo | Verificado en PC | `alarmas` | `tiempo_alarma`: 7 s / 10 s / 3,6 s |
| ALM-3 | Alarmas técnicas | Parcial | electrodo, calidad | Batería, presión, comunicación: pendiente |
| ALM-4 | Envío con confirmación | Verificado en PC | `cadena`, página | `probar_pagina` (ack de ida y vuelta) |
| ALM-5 | Registro con hora, tipo, estado y confirmación | Verificado en PC | flujo EVENTOS | `test_cadena`; `leer_bloques.py` |
| OFF-1…6 | Procesamiento offline | Pendiente | `leer_bloques.py` (base) | — |
| COM-1 | PCB | Hardware | — | — |

---

## 11. Material para la próxima exposición

**Diagrama de alarmas en el bosquejo (punto 1).** Dónde se generan (portátil, núcleo 1, cada
segundo: calidad → alarmas → FSM), cómo se comunican (bloque de eventos a la SD y por DATOS,
indicación ALARMA al cuidador, WebSocket a la página, LED en GPIO27) y el camino de vuelta
(Confirmar → CTRL → `EV_ACK_ALARMA`). El diagrama de secuencia de `GUIA_CODIGO.md` §5 sirve de base.

**Almacenamiento (puntos 2 y 3), un párrafo posible:**
"Se almacena el ECG crudo completo, y además todo lo que el procesamiento decidió en línea: por
cada segundo, la FC, la calidad y cada candidato del detector con su clasificación (flujo
DETECTOR), y los eventos discretos (alarmas, confirmaciones, estados). La señal filtrada no se
almacena porque es reproducible a partir del crudo con el mismo código, como se verificó
reinyectando una captura real. El costo total es ~60 MB/día, un 24 % más que el crudo solo, y
permite validar después las decisiones del equipo sin volver a correr el algoritmo."

**Carta Gantt (punto 4):** quitar nombres de archivos internos, referencias a numeraciones
propias ("pendiente #…") y nombres que no correspondan al documento final.

**Cada resultado con su requisito (punto 6):** la tabla de la sección 10 y la columna "Requisito"
de `MEDICIONES_LUNES.md`.

---

## 12. Hallazgos de las pruebas de detección con la placa (29-09-2026)

Fuente: cinco capturas nuevas (`sin_divisor_02`, `respiracion_02`, `movimiento_02`, `movimiento_03`,
`electrodo_suelto_02`, en `capturas/`) analizadas con `tools/analisis/resumen_captura.py` y
`tools/analisis/fc_tolerancia.py`. El detalle y los números están en `docs/GUIA_PRUEBAS_V3_2.md`, §5.

| # | Hallazgo | Evidencia | Decisión pendiente |
|---|---|---|---|
| 12.1 | La FC reportada se desvía hasta ~9 lpm de la media simple de sus propios RR con arritmia sinusal | `FC_TOLERANCIA = 0,20` rechaza RR reales que se desvían hasta 0,24–0,44 de la mediana de su ventana; con 0,20 el error supera 2 lpm en 50 % (`divisor_01`), 91 % (`respiracion_02`) y 35 % (`movimiento_02`) de los segundos | Cambiar el **criterio**, no solo la constante: los RR reales (hasta 0,44) y las dobles detecciones (0,37–0,50) se solapan |
| 12.2 | Doble reaprendizaje tras una perturbación | `movimiento_03`: 7 latidos reales perdidos y 10 s sin calidad válida; `electrodo_suelto_02`: 3 latidos perdidos. El reaprendizaje con señal aún sucia deja SPKI bajo y la razón de ruido supera 0,5 con la señal ya limpia | Conservar un piso de SPKI, esperar más segundos limpios o no evaluar la razón de ruido mientras converge |
| 12.3 | FC "válida" obsoleta hasta 3 s tras perder los latidos | `electrodo_suelto_02`: 82, 78 y 77 lpm mientras la calidad ya decía "desconectado" | Decidir si el dashboard debe ocultar la FC cuando la calidad no es válida |
| 12.4 | Los IDs de evento se reinician en cada arranque y el historial del cuidador sobrevive en RAM | Resumen de una sesión anterior (28-09); **no verificado en esta sesión** | Verificar y, si es cierto, incluir el `sesion` en la clave del historial |
| 12.5 | La punta del QRS supera el rango lineal del ADC | Recorte superior en **todos** los latidos (3–5 muestras); inferior 1–2; techo 3124 mV | Variante de hardware: otra derivación, divisor referido a REFOUT (k ≈ 0,3) o menor ganancia |

---

## 13. Referencias

1. IEC 60601-1-8 (sistemas de alarma), IEC 60601-2-27 (monitores de ECG), IEC 60601-2-47 (ECG
   ambulatorio), IEC 80601-2-30 (tensiómetros automáticos), IEC 60601-1 (seguridad general).
2. ANSI/AAMI EC13 (monitores cardíacos) y ANSI/AAMI EC57 (evaluación de algoritmos de arritmia).
3. Pan, J., & Tompkins, W. J. (1985). A real-time QRS detection algorithm. *IEEE Trans. Biomed. Eng.*, 32(3), 230–236.
4. Forouzanfar, M., et al. (2015). Oscillometric blood pressure estimation: past, present, and future. *IEEE Rev. Biomed. Eng.*, 8, 44–63.
5. Pickering, T. G., et al. (2005). Recommendations for blood pressure measurement in humans and experimental animals. *Hypertension*, 45, 142–161.
6. Drew, B. J., et al. (2014). Insights into the problem of alarm fatigue with physiologic monitor devices. *PLoS ONE*, 9(10), e110274.
7. Görges, M., Markewitz, B. A., & Westenskow, D. R. (2009). Improving alarm performance in the medical ICU using delays and clinical context. *Anesth. Analg.*, 108(5), 1546–1552.
8. Kusumoto, F. M., et al. (2019). 2018 ACC/AHA/HRS guideline on bradycardia. *Heart Rhythm*, 16, e128–e226.
9. Moody, G. B., & Mark, R. G. (2001). The impact of the MIT-BIH Arrhythmia Database. *IEEE Eng. Med. Biol. Mag.*, 20(3), 45–50.
10. SD Association, *SD Specifications Part 1: Physical Layer Simplified Specification*.
11. Bluetooth SIG, *Core Specification* (v4.2: LE Data Length Extension).
12. Hojas de datos: ESP32 (Espressif), AD8232, ADS1115, INA333, DS3231, MPS20N0040D.
