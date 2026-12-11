# Holter G11 — V12.3: sin medición automática de presión (10-12-2026)

V12.3 = V12.1 con un único cambio en `src/portatil_v12/main.cpp`: se quitó la medición automática
(`lib/agenda_pa` ya no se usa). La presión se mide solo con el botón "Medir presión" o con `p` por serie.
Mismo entorno: `pio run -e portatil_final -t upload --upload-port COM4`.

---

# Holter G11 — V12.1: firmware final de la portátil en la PCB (04-12-2026)

V12.1 = V12 con la presión (`lib/fsm_presion`), la FC (`lib/fc`) y la CPU como en V11.9, certificadas
en la PCB; de la presión solo cambia el límite de 120 s de inflado (alarma de falla de bomba).


`portatil_final` (`src/portatil_v12`, mapa de la PCB; FC y CPU como en V11.9): LED de alarma con doble destello, presión
automática cada 1 h desde la primera medición manual, alarmas técnicas de sobrepresión, bomba y válvula,
apagado seguro por batería crítica. La página del
cuidador (subir con `uploadfs`) agrega la alarma de pérdida prolongada de comunicación, la curva de presión
más grande y el tiempo que falta para completar el histórico. Todo en `docs/CONTINUAR_V12.md`.

Caracterización (CSV de todo lo que informa el equipo): `tools/caracterizar.py` y `docs/GUIA_CARACTERIZACION.md`.

Sin PlatformIO: `bash tools/compilar_esp32/tests_nativos.sh` (315 tests), `bash tools/compilar_esp32/compilar_v12.sh`,
`cd tools/probar_pagina && npm test`.

---


# Holter G11 — mapa de pines de la PCB (23-11-2026)

La unidad móvil tiene ahora dos mapas de pines: el del protoboard, que sigue siendo el de siempre, y
el de la PCB de una cara (`-D MAPA_PCB`). Ambos están definidos en `lib/config/pines_portatil.h`,
que no compila si un mapa viola alguna restricción del ESP32. Los entornos nuevos son
`portatil_pcb` (firmware V7.2 con el mapa de la PCB) y `verif_pines_pcb` (programa de banco). El
pinout completo y la primera prueba están en `docs/PINES_PCB.md`.

Sin PlatformIO:
- `bash tools/compilar_esp32/tests_nativos.sh`: 293 tests, incluidos `test_pines` y `test_pines_pcb`.
- `bash tools/compilar_esp32/compilar_pcb.sh`: compila los dos mapas.

---

# Holter G11 — firmware V7.2 (presión automática)

**V7.2 (13-11-2026)** = V7.1 con **objetivo por defecto 160 mmHg** (180 sigue en el selector),
**alarmas de presión reactivadas** con umbrales 140/90 (alta) y PAS ≤ 90 (baja); "inflado insuficiente"
del análisis activa presión alta (`-D SIN_ALARMAS_PRESION` las desactiva); sin límite de tiempo de
inflado (total 300 s); razones `-D OSC_R_S` / `-D OSC_R_D` configurables y `tools/calibrar_razones.cpp`
con los datos de `mediciones/calibracion/`. Continuidad: `docs/CONTINUAR_V7_2.md`.

---

# Holter G11 — firmware V7.1 (presión automática)

**V7.1 (13-11-2026)** = V7 más: presión objetivo seleccionable **160 o 180 mmHg** desde el dashboard
(selector "Inflar hasta"; por serie `6` y `8`), **sin alarmas de presión alta/baja**
(`-D CON_ALARMAS_PRESION` las reactiva) y **sin límite de tiempo de inflado** (queda el tiempo total de
300 s). Mismos entornos que V7: `portatil_v7`, `cuidador_v7`, `prueba_inflado_v7`.

---

# Firmware V7 (presión automática, con la causa de cada aborto)

**V7 (10-11-2026)** = V6 con la bomba a fondo hasta 180 mmHg (sin PWM) y la causa de cada aborto impresa
en detalle (`#ABORTO motivo=…`), además de avisos de lecturas descartadas o escasas del HX711. El motivo
llega al dashboard dentro de `EV_PRESION`. Entornos `prueba_inflado_v7`, `portatil_v7`, `cuidador_v7`;
guía en `docs/GUIA_PRUEBAS_V6.md` §7. Compilar sin PlatformIO: `bash tools/compilar_esp32/compilar_v7.sh`.

---

# Firmware V6 (presión automática)

**V6 (10-11-2026)**: la medición de presión es automática. El nodo cuidador la pide (botón "Medir
presión"); la bomba infla a fondo hasta 180 mmHg y se apaga (el PI de rampa queda con `-D INFLADO_PI`),
con la solenoide de bloqueo (GPIO26) aislando al pitutito; al llegar se abre el bloqueo y el pitutito desinfla; al bajar de
30 mmHg se analiza (igual que V5) y se abre la purga rápida (GPIO13). Diseño, conexiones, calibración y
pruebas: `docs/GUIA_PRUEBAS_V6.md`.

| Entorno | Qué es |
|---|---|
| `prueba_inflado_v6` | Bomba + solenoides + HX711 solos: calibración del sensor (`k`), identificación (`i`) y medición (`p`) |
| `portatil_v6` | Portátil integrada con la presión automática (`src/portatil_v6/main.cpp`) |
| `cuidador_v6` | Nodo cuidador con `{"op":"medir"}` → `OP_INICIAR_PRESION` (`data/` es la misma carpeta) |

Módulos puros nuevos: `inflado_pi` (PI), `neumatica` (bomba y válvula por fase), `brazalete_sim` (planta
simulada, solo para pruebas). Cambiados: `fsm_presion` y `medicion_pa` (modo automático), `cadena`
(`vivo_t.bomba_duty`), `contratos.h` (sin cambios de layout). Herramienta: `tools/sintonizar_pi.py`.
Sin PlatformIO: `bash tools/compilar_esp32/tests_nativos.sh` (207 tests) y
`bash tools/compilar_esp32/compilar_v6.sh`.

---

# Firmware V5 (portátil integrada + nodo cuidador)

**V5 (25-10-2026)** integra en una sola ESP32 todo lo que funcionaba por separado: ECG, BLE y microSD
(v3), presión oscilométrica con inflado manual (v4), batería, motor vibrador de alarma y pantalla OLED
que se enciende solo con alarmas. El nodo cuidador muestra la presión (en vivo, curva, historial, tara y
reporte). Diseño y decisiones: `docs/INTEGRACION_ESP32.md`. Pruebas en la placa, una a la vez:
`docs/GUIA_PRUEBAS_V5.md`.

| Entorno | Qué es |
|---|---|
| `verif_pines_v5` | Prueba 0: mapa de pines V5 (y tiempos del HX711 y de la OLED) |
| `prueba_presion_v5` | Presión manual sola, con el mismo código que la portátil (`lib/medicion_pa`) |
| `portatil_v5` | Firmware integrado de la portátil (`src/portatil_v5/main.cpp`) |
| `cuidador_v5` | Nodo cuidador (`src/cuidador_v5/main.cpp` + `data/`) |
| `native` | 181 tests de los módulos puros: `pio test -e native` |

Módulos puros nuevos en V5: `medicion_pa`, `fsm_presion`, `osc` (de v4), `bateria`, `vibrador`,
`ui_alarma`. Cambiados: `alarmas` (batería baja, presión alta/baja), `fsm_demo` (`EST_MED_PRESION`),
`cadena` (batería, presión en vivo, `EV_PRESION`), `resumen` (tabla de presión), `logger` (seq de presión),
`contratos.h` (sin cambios de layout; ver su encabezado).

Sin PlatformIO (p. ej. en el computador de un chat): `bash tools/compilar_esp32/preparar.sh` y
`bash tools/compilar_esp32/compilar_v5.sh`. Página sin placas: `cd tools/probar_pagina && npm test`.

---

## Historia: firmware de la entrega 25 % (esqueleto)

> Esta es la versión esqueleto: los `.h` están completos (son el diseño) y los `.cpp` de `lib/`
> tienen las funciones vacías con una guía de implementación al inicio de cada archivo.
> Completos desde el comienzo: `contratos.h`, `config_portatil.h`, `ecg_sintetico` (herramienta
> de prueba), los `main.cpp`, los tests, `platformio.ini`, `data/` y `tools/`.
> El avance se mide con `pio test -e native`: al partir fallan 15 de 18 tests.

Firmware del dispositivo portátil y del nodo cuidador, con dashboard web.
El diseño completo está en `ARQUITECTURA.md`; el contrato de datos, en `lib/contratos/contratos.h`.

## Principio de organización

Los `main.cpp` no hacen nada más que llamar a una función:

```cpp
void setup() { sistema_iniciar(); }        // src/portatil/main.cpp
void loop()  { vTaskDelete(nullptr); }
```

Toda la lógica vive en `lib/`, un módulo por carpeta. Hay dos tipos:

| Tipo | Módulos | Se prueban |
|---|---|---|
| Puros (sin Arduino) | `contratos`, `bloques`, `qrs`, `fc`, `calidad`, `alarmas`, `ecg_sintetico` | en el PC, `pio test -e native` |
| Con hardware | `adquisicion`, `fuente_ecg`, `dsp`, `logger`, `presion`, `seguridad`, `energia`, `ble_portatil`, `sistema`, `ble_cuidador`, `web_cuidador`, `cuidador`, … | en la placa |

`lib/sistema/sistema.cpp` (portátil) y `lib/cuidador/cuidador.cpp` (cuidador) son los puntos
de lectura: crean las colas, arrancan los módulos en orden y muestran el flujo de datos.

## Compilar y cargar

```bash
pio run -e portatil -t upload && pio device monitor -e portatil     # 921600 baudios
pio run -e cuidador -t upload
pio run -e cuidador -t uploadfs                                     # sube data/ (la página)
pio test -e native                                                  # tests de los módulos puros (11 suites)
pio run -e prueba_sd -t upload                                      # banco de la microSD
```

Con el cuidador encendido: conectarse a la red WiFi **Holter-Cuidador** (clave `holter-g11`) y
abrir **http://192.168.4.1**. Al abrir la página, el navegador entrega la hora al sistema.

## Opciones de compilación (`platformio.ini`)

| Flag | Efecto |
|---|---|
| `FUENTE_ECG_ADC_INTERNO` | AD8232 → GPIO34 (por defecto) |
| `FUENTE_ECG_SINTETICA` | ECG sintético a 72 lpm: demo sin electrodos |
| `DEPURAR_TELEPLOT` | imprime `ecg`, `bp` y `latido` a 250 Hz |
| `PRUEBA_THROUGHPUT` | en **ambos** nodos: mide el máximo del enlace BLE |
| `MEDIR_BATERIA` / `ACTUADORES_REALES` | activar cuando exista ese hardware |
| `SIN_SD` | `prueba_portatil` sin microSD (solo en vivo) |

## Estado

Funcional: adquisición a 250 Hz con bloques de 1 s y CRC, detector QRS + FC, calidad de señal,
alarmas con confirmación, BLE con fragmentación y reensamblado, dashboard con ECG en vivo.

microSD (14-10): registro local por sesión con recuperación tras cortes (`lib/almacen`, `lib/logger`),
integrado en `prueba_portatil`; banco `prueba_sd`. Guía: `docs/GUIA_PRUEBAS_SD.md`.

Simulado o pendiente (marcado `TODO` en el código): presión (ciclo simulado; circuito de Luis y
Thomas), ADS1115 y DS3231, histórico por marca de agua (60 %), batería.

## Herramientas

- `tools/modelo_qrs.py registro.csv --graficar`: mismo detector en Python, para D1–D3 o MIT-BIH;
  `--comparar latidos.txt` verifica latido a latido contra el firmware.
- `tools/leer_bloques.py ECG00000.BIN --csv salida.csv`: lee bloques, verifica CRC y exporta.
- `tools/revisar_sesion.py E:/S0003`: revisa una carpeta de sesión de la SD (válidos, huecos, cortes,
  cobertura, saltos de reloj, eventos); `--ecg-csv` exporta el ECG.
- `tools/simular_sd/`: genera en el PC una sesión de ejemplo, para probar lo anterior sin placa.
