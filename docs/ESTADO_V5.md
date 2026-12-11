# Holter V5 — Estado, conexiones y pruebas

Proyecto II, IEE2913 (PUC), Grupo 11 · 26-10-2026 · Complementa `INTEGRACION_ESP32.md` y `GUIA_PRUEBAS_V5.md`.

---

## 1. Qué está implementado en V5 y qué falta

**Estado de verificación de todo lo de la lista "implementado":** probado en el PC (182 tests nativos y
104 verificaciones de la página) y compilado para la ESP32. **En la placa no se ha probado nada de lo nuevo
de V5.** Lo que ya funcionaba en v3 (ECG y BLE) y v4 (presión en el banco) sí se probó en la placa; la
microSD se probó solo en el PC.

### 1.1 Implementado

| Área | Qué hace | Dónde |
|---|---|---|
| ECG | Muestreo a 250 Hz (ADC interno), detección QRS v2.2, FC, calidad de señal (válida, electrodo, saturación, ruido) | `qrs`, `fc`, `calidad`, `cadena` |
| Alarmas | 8 alarmas con persistencia, histéresis y prioridad: pausa, FC alta, FC baja, electrodo, calidad, **batería baja, presión alta, presión baja** (las tres últimas, nuevas); confirmación desde el dashboard | `alarmas`, `fsm_demo` |
| FSM de demostración | Reposo → ECG ⇄ ALARMA, y **medición de presión** (nuevo); las alarmas tienen prioridad sobre la medición | `fsm_demo` |
| Formato de datos | Bloques con CRC (ECG, detector, eventos, **presión**), eventos de 32 B, `vivo_t` 1 vez por segundo | `contratos.h`, `bloques` |
| BLE | Servicio con CTRL, DATOS, ACK, VIVO y ALARMA; **tara y aborto de la presión** desde el cuidador (nuevo) | `portatil_v5`, `cuidador_v5` |
| microSD | Sesiones, archivos por flujo y por hora, recuperación tras un corte, **también la presión** (nuevo) | `logger`, `almacen` |
| Presión | HX711 leído sin bloquear dentro del lazo; tara; descarte de lecturas corruptas; inflado manual (objetivo 160, análisis al bajar de 30, abortos por sobrepresión, tiempo o inflado insuficiente); algoritmo oscilométrico en otra tarea; resultado `EV_PRESION` | `medicion_pa`, `fsm_presion`, `osc` |
| Batería | Divisor en GPIO32, promedio de 20 s, % con la tabla de `Estimador_SoC.ino`, calibración por dos puntos, alarma con histéresis | `bateria` |
| Vibrador | Patrón por PWM (300 ms cada 1 s sin confirmar; callado al confirmar; callado durante la medición salvo prioridad alta) | `vibrador` |
| OLED | Apagada; con alarma muestra cuál, prioridad, valor, confirmada y "+N" | `ui_alarma` |
| Dashboard | ECG en vivo, FC, calidad, alarmas con confirmación, **presión en vivo y curva, resultado, historial, tara, abortar, batería en la barra y en Equipo** | `data/` |
| Reporte | Cobertura, FC por minuto, calidad, alarmas, **tabla y CSV de presión, batería al inicio, al final y mínima** | `resumen`, `reporte.html` |
| Herramientas | Compilar sin PlatformIO, probar la página sin placas, revisar una sesión de la SD | `tools/` |

### 1.2 Falta (próximas entregas)

| Tema | Qué falta | Prioridad sugerida |
|---|---|---|
| **Probar V5 en la placa** | Toda la `GUIA_PRUEBAS_V5.md`, empezando por la SD (nunca probada en la placa) | Ahora |
| **HX710B** | Ustedes esperan el módulo MPS20N0040D-S con HX710B. El código V5 es para el HX711 del banco (canal B, 26 pulsos, k = −29 590 cuentas/mmHg). El HX710B usa otra cantidad de pulsos y otra ganancia: cambian el driver (pocas líneas en `medicion_pa`/`main`) y la calibración | Cuando llegue |
| **CPU a 80 MHz** | El grupo decidió 80 MHz (29-09), pero `portatil_v5` compila a 240 MHz. Falta agregar `board_build.f_cpu = 80000000L` y medir el lazo, `t_bp` y el BLE a esa frecuencia | Corta |
| **Cambio pendiente en `lib/fc`** | La tolerancia de validación de los RR (`FC_TOLERANCIA`) que dejaste para después de las capturas QRS v2.2 | Corta |
| Calibración fina de la presión | Comparación con un monitor comercial y ajuste de las razones del algoritmo (decisión del 25-10: para entregas siguientes) | 60 % |
| Inflado automático | Bomba por GPIO14 y válvula por GPIO13 desde la FSM (hoy la bomba se maneja con un botón y la válvula no se usa); medición periódica cada 15 min | 60 % |
| Seguridad de la presión | Supervisión independiente de sobrepresión (`t_safety`), alarmas de falla de bomba y válvula, apagado seguro | 60 % |
| FSM final | La arquitectura de `ARQUITECTURA.md` (sistema, adquisición, FSM de presión, FALLA y APAGADO SEGURO); hoy corre `fsm_demo` | 60 % |
| Histórico por BLE | `OP_PEDIR_DESDE` y la marca de agua de los ACK: descargar las 24 h desde la SD | 60 % |
| Pérdida de comunicación | Alarma `AL_SIN_COMUNICACION` (portátil y cuidador) | 60 % |
| Energía | Medir consumos; modem-sleep y frecuencia dinámica | 60 % |
| Procesamiento offline | Filtrado y validación del detector con registros largos (OFF-1…6) | 60 % |
| Umbrales | Confirmar los provisionales: batería baja 7,0 V; presión alta PAS ≥ 160 o PAD ≥ 100; baja PAS ≤ 90; motor a 230/255 | Grupo |
| PCB y seguridad eléctrica | PWR-3…5 | Informe |

---

## 2. Conexiones a la ESP32 (mapa V5)

**Lo que se mueve respecto de antes está marcado con ⚠.** "Antes" es lo que había en cada código suelto:
v3 para ECG, SD y alarma; banco v4 para el HX711; hola mundo para la OLED; `Estimador_SoC.ino` para la
batería.

| Periférico | Pin del módulo | ESP32 V5 | Antes | Notas |
|---|---|---|---|---|
| AD8232 | OUTPUT | GPIO34 | 34 | Sin cambio |
| | LO+ / LO− | GPIO4 / GPIO16 | 4 / 16 | Sin cambio |
| | 3.3V, GND, SDN | 3V3, GND, SDN a 3V3 | — | SDN fijo a 3,3 V (decisión de hardware) |
| HX711 | DT | ⚠ **GPIO33** | 16 | El 16 es el LO− del AD8232: no se podían tener los dos |
| | SCK | ⚠ **GPIO25** | 17 | Mover primero la OLED, que antes usaba el 25 |
| | VCC, GND | 3V3, GND | 3V3, GND | |
| | E+/E−, B+/B− | Puente del sensor | igual | Canal B (A+ y A− libres), como en v4 |
| Batería (módulo divisor 30 k / 7,5 k) | S | ⚠ **GPIO32** | 34 en `Estimador_SoC.ino` | El 34 es el ECG. El 32 ya estaba reservado para la batería en el mapa |
| | Bornes de entrada | Batería + y − | | 8,4 V → 1,68 V en el pin |
| | − (lado de la señal) | GND | | GND común con la batería |
| | Habilitación | ⚠ **ninguna** | GPIO17 en el mapa de v3 | Se usa el diseño del compañero: divisor siempre conectado (~0,22 mA), sin transistor de habilitación. Va después del interruptor general. El 17 queda libre |
| OLED SSD1306 | SDA | ⚠ **GPIO21** | 26 | I2C estándar |
| | SCL | ⚠ **GPIO22** | 25 | |
| | VCC, GND | 3V3, GND | | Dirección 0x3C |
| Alarma | | ⚠ **GPIO27 → motor vibrador por MOSFET** | GPIO27 → LED + 330 Ω | Mismo pin, otro circuito (abajo) |
| microSD | SCK / MISO / MOSI / CS | GPIO18 / 19 / 23 / 5 | igual | Sin cambio. Módulo a 3,3 V, tarjeta FAT32 |
| Bomba | Gate del MOSFET | GPIO14 | 14 | Reservado: hoy la bomba va con un botón; el firmware deja el pin en bajo |
| Válvula NA | Gate del MOSFET | GPIO13 | 13 | Sin uso con el inflado manual (en bajo = abierta) |
| LED de la DevKit | | GPIO2 | 2 | Repite el vibrador, solo para las pruebas |

**Libres en V5:** 17, 26, 35, 36 y 39. El 35 ya no se reserva, porque no hay ADS1115. 35, 36 y 39 son
solo entrada.

**Motor vibrador (reemplaza al LED):**

```
3V3 ──┬──────────┬──────────────┐
      │          │              │
   [motor]   D1 SS14 o 1N4148   10–47 µF a GND (cerca del motor)
      │      (cátodo a 3V3)
      ├──────────┘   + 100 nF en paralelo al motor
    Drain
GPIO27 ─[100 Ω]─ Gate   Q1 AO3400A (el mismo de la bomba)
      │
   [10 kΩ] a GND        (motor apagado mientras la ESP32 arranca)
    Source ── GND
```

**Orden sugerido para recablear:**
1. Mover la OLED de 26/25 a 21/22.
2. Mover el HX711 de 16/17 a 33/25.
3. Pasar la señal del divisor de batería a 32.
4. Cambiar el LED de 27 por el circuito del motor.

Así ningún pin queda con dos periféricos a la vez.

**GND común** para todo: ESP32, AD8232, HX711, divisor, OLED, SD y MOSFET.

---

## 3. Comandos para probar el prototipo

### 3.1 Compilar y cargar (PlatformIO, desde la carpeta del repo)

| Qué | Comando |
|---|---|
| Prueba 0, pines | `pio run -e verif_pines_v5 -t upload` y `pio device monitor -e verif_pines_v5` |
| Presión sola | `pio run -e prueba_presion_v5 -t upload` y `pio device monitor -e prueba_presion_v5` |
| Portátil integrada | `pio run -e portatil_v5 -t upload` y `pio device monitor -e portatil_v5` |
| Cuidador: página (una vez, o cuando cambie `data/`) | `pio run -e cuidador_v5 -t uploadfs` |
| Cuidador: programa | `pio run -e cuidador_v5 -t upload` |
| Dashboard | WiFi `Holter-Cuidador`, clave `holter-g11`, `http://192.168.4.1` (reporte: `reporte.html`) |
| Tests en el PC | `pio test -e native` (todos) o `pio test -e native -f test_medicion_pa` (uno) |
| Página sin placas | `cd tools/probar_pagina`, `npm install` (una vez), `npm test` |

Opciones de `portatil_v5` (en `build_flags` de `platformio.ini`): `-D PRUEBA_SINTETICA` (ECG sin
electrodos), `-D SIN_SD`, `-D SIN_OLED`, `-D SIN_PRESION`, `-D SIN_BATERIA`,
`-D BAT_GANANCIA=…f -D BAT_OFFSET_MV=…f` (calibración de la batería).

### 3.2 Comandos por el monitor serie (una letra y Enter)

| Programa | Comandos |
|---|---|
| `verif_pines_v5` | `v` vibra 1 s · `w` barrido 25–100 % · `t` tara · `a` pantalla de alarma de ejemplo y tiempo de `display()` · `o` OLED on/off · `p` pausa la impresión |
| `prueba_presion_v5` | `t` tara (manguera desconectada) · `a` aborta · `c` líneas CSV on/off · `p` monitoreo on/off |
| `portatil_v5` | `m` métricas (lazo, HX711, `t_bp`, OLED, heap) · `s` estado de la SD · `n` sesión nueva en la SD (reinicia) · `t` tara · `a` aborta la presión · `c` CSV de la presión (formato de v4) |

### 3.3 Revisar lo grabado en la microSD (en el PC, con la tarjeta)

| Qué | Comando |
|---|---|
| Resumen de una sesión (los 4 flujos, incluida la presión) | `python tools/revisar_sesion.py E:/S0003` |
| Además, la lista de eventos (presión, batería, alarmas) | `python tools/revisar_sesion.py E:/S0003 --eventos` |
| ECG a CSV | `python tools/revisar_sesion.py E:/S0003 --ecg-csv ecg.csv` |
| Un archivo de eventos decodificado | `python tools/leer_bloques.py E:/S0003/EVT00000.BIN` |
| Una captura de presión con Python | `python tools/oscilometria.py captura.csv` (formato de v4: `# CAPTURA INICIO …` y `t_ms,crudo,mmHg`) |

`tools/capturar.py` se hizo para el banco v4, que empezaba con el comando `g`. En V5 la captura parte
sola. No lo probé con V5: si no reconoce la salida, guardar el monitor con `log2file` y separar la
captura, o adaptarlo.

---

## 4. Pruebas y mediciones propuestas para el informe

Cada una dice qué se mide, cómo, y con qué criterio se compara. Los criterios de normas sirven de
referencia, no como certificación: un estudio de validación formal requiere muchos más sujetos.

### 4.1 Presión arterial

| Prueba | Cómo | Qué reportar |
|---|---|---|
| **Exactitud contra un monitor comercial** | ≥ 3 personas × 3 mediciones, alternando nuestro equipo y el comercial en el mismo brazo, 1–2 min entre medidas, brazo a la altura del corazón | Diferencia media ± DE de PAS y PAD; gráfico de Bland-Altman. Referencia: ISO 81060-2 / AAMI pide media ≤ 5 mmHg y DE ≤ 8 mmHg con 85 sujetos |
| Repetibilidad | 5 mediciones seguidas a la misma persona | DE de PAS, PAD y PAM |
| Calibración del sensor | Manómetro aneroide en 5–9 puntos de 0 a 200 mmHg (ya hecha el 21-10; repetir con el módulo final) | Ajuste lineal, no linealidad máxima, ruido en reposo (DE de 20 lecturas) |
| Deriva del cero | Brazalete desconectado 30 min, una lectura por minuto | mmHg/30 min; si hay que repetir la tara |
| Tasa de desinflado | Campo `tasa` de la línea `# OSC` en cada medición | mmHg/s promedio. Referencia clínica para medir con estetoscopio: 2–3 mmHg/s |
| Detección de movimiento | 5 maniobras moviendo el brazo durante el desinflado | Cuántas termina en "movimiento" y cuántas dan un valor |
| Tiempo de cálculo | `t_calculo_ms` de la línea `# OSC`, a 240 y a 80 MHz | ms. v4 midió 7,8 ms |
| Inflado insuficiente | Inflar a 140 mmHg | Que aborte con el código correcto |

### 4.2 ECG y alarmas

| Prueba | Cómo | Qué reportar |
|---|---|---|
| FC contra referencia | FC del dashboard contra un oxímetro o un monitor comercial, en reposo y después de ejercicio | Diferencia media ± DE |
| Latencia de las alarmas | Soltar un electrodo y cronometrar hasta la OLED, el vibrador y el dashboard. Confirmar y cronometrar hasta que se calle | Segundos. La persistencia configurada es 5 s y el cierre de segundo suma ≤ 1 s |
| Efecto del vibrador en el ECG | Vibrar 30 s con los electrodos puestos | Si la calidad pasa a "ruido" y si cambia la FC |
| Detector QRS | Registros largos con la SD y las herramientas offline | Sensibilidad y predictividad positiva (TEMAS_PENDIENTES §4.2) |

### 4.3 Tiempo real y recursos (evidencia de que integrar no dañó el ECG)

| Prueba | Cómo | Qué reportar |
|---|---|---|
| Atraso del lazo de 250 Hz | `m` en `portatil_v5` sin presión, con presión y con una alarma en la OLED | µs máximos en los tres casos |
| Lectura del HX711 | `m` (y `us(max)` en la prueba 0) | µs; el documento estimaba ~60 µs |
| Refresco de la OLED | `m` | ms; el documento estimaba ~25 ms |
| Memoria | `m` al arrancar y después de 30 min con mediciones | Heap libre mínimo; el umbral propuesto es > 30 KB |
| Flash y RAM fija | Salida de la compilación | portátil: 706 KiB de flash y 106,5 KiB de RAM fija (compilación del 26-10) |

### 4.4 Comunicación y almacenamiento

| Prueba | Cómo | Qué reportar |
|---|---|---|
| Pérdidas por BLE | 30 min a 1, 5 y 10 m, con y sin una pared | Bloques perdidos y con error (dashboard o reporte), kB/s |
| Latencia de la presión | Desde el fin del desinflado hasta que aparece en el dashboard | Segundos |
| Escritura en la SD | `s` durante 30 min | Peor latencia de escritura y de `f_sync`; descartados = 0 |
| Corte de energía | Desconectar la batería en plena sesión y revisar con `revisar_sesion.py` | Segundos perdidos; que la sesión continúe al volver |
| Volumen de datos | Tamaño de la carpeta de la sesión después de 1 h | MB/h y proyección a 24 h |

### 4.5 Energía

| Prueba | Cómo | Qué reportar |
|---|---|---|
| Calibración de la batería | Multímetro en 3 puntos (p. ej. 6,5, 7,4 y 8,3 V) | Error antes y después de calibrar; debe quedar dentro de ±0,05 V |
| Consumo por modo | Multímetro en serie con la batería: solo ECG + BLE; + OLED encendida; + vibrador; durante una medición | mA en cada modo |
| Autonomía | Capacidad de la batería / consumo medio. Comparar con una descarga real registrada por los `EV_BATERIA` (reporte y SD) | Horas estimadas contra horas medidas |
| Motor vibrador | Corriente real del motor, a 3,3 V y con el duty de 230/255 | mA (decisión pendiente §7.5) |
