# Mapa de pines de la PCB de una cara (23-11-2026)

La PCB de la unidad móvil usa un mapa de pines distinto al del protoboard. El objetivo es que cada
lado de la ESP32-DevKitC atienda solo a los módulos que tiene al frente y que las pistas no se
crucen en una sola cara:

- a la izquierda van el AD8232, la batería y los actuadores;
- a la derecha van la OLED, la microSD y el HX711.

El mapa está en `lib/config/pines_portatil.h`. Es el único lugar donde se definen los pines de la
portátil y lo usan `portatil_v7`, `verif_pines_v5` y `lib/logger`.

| Entorno | Mapa |
|---|---|
| `portatil_v7`, `verif_pines_v5` | protoboard (sin cambios respecto de V5–V7) |
| `portatil_pcb`, `verif_pines_pcb` | PCB (`-D MAPA_PCB`) |

Al arrancar, el firmware imprime el mapa activo en una línea `#pines: mapa PCB | …`.

## Pinout (antena hacia arriba)

**Lado izquierdo (J2)**

| # | Pin | Función | Notas |
|---|---|---|---|
| 1 | 3V3 | sin conectar | la ESP se alimenta por 5V; se elimina Riel3V |
| 2 | EN | sin conectar | |
| 3 | GPIO36 | Batería | ADC1_CH0, solo entrada |
| 4 | GPIO39 | libre | frente al pad SDN del AD8232 |
| 5 | GPIO34 | AD8232 LO+ | solo entrada; footprint para 100 kΩ a GND |
| 6 | GPIO35 | AD8232 LO− | solo entrada; footprint para 100 kΩ a GND |
| 7 | GPIO32 | ECG (AD8232 OUTPUT) | ADC1_CH4 |
| 8 | GPIO33 | libre | frente al pad 3V3 del AD8232 |
| 9 | GPIO25 | libre | frente al pad GND del AD8232 |
| 10 | GPIO26 | Purga (válvula rápida) | |
| 11 | GPIO27 | Bloqueo (válvula lenta) | |
| 12 | GPIO14 | Bomba | |
| 13 | GPIO12 | no usar | strapping (voltaje de la flash) |
| 14 | GND | plano GND | |
| 15 | GPIO13 | Vibrador | PWM a 20 kHz |
| 16–18 | SD2, SD3, CMD | no usar | flash interna |
| 19 | 5V | entrada de 5 V | |

**Lado derecho (J3)**

| # | Pin | Función | Notas |
|---|---|---|---|
| 1 | GND | plano GND | |
| 2 | GPIO23 | OLED SCL | |
| 3 | GPIO22 | OLED SDA | |
| 4–5 | TX0, RX0 | no usar | serial del USB |
| 6 | GPIO21 | SD CS | pull-up de 10 kΩ si el módulo no la trae |
| 7 | GND | plano GND | |
| 8 | GPIO19 | SD MOSI | |
| 9 | GPIO18 | SD CLK | |
| 10 | GPIO5 | SD MISO | strapping: debe estar en alto al arrancar (lo está con CS en alto) |
| 11 | GPIO17 | libre | |
| 12 | GPIO16 | HX711 SCK | en reposo en bajo |
| 13 | GPIO4 | HX711 DT | |
| 14–16 | GPIO0, 2, 15 | no usar | BOOT, LED de la placa, strapping |
| 17–19 | SD1, SD0, CLK | no usar | flash interna |

**Alimentación de los módulos** (no pasa por la ESP; GND por plano común)

| Módulo | 3V desde |
|---|---|
| AD8232 y divisor de batería | conector izquierdo (3V/GND/4V) |
| OLED y microSD (3V3 de la SD hacia la OLED) | conector "Alim. der." |
| HX711 | conector "Alim. HX711" |

## Comprobaciones automáticas

- **Al compilar:** `pines_portatil.h` tiene `static_assert` que impiden compilar si hay un GPIO
  repetido, una señal analógica fuera del ADC1, una salida en un pin solo de entrada (34–39), un pin
  de la flash (6–11), un strapping (0, 12, 15) o la UART0 (1, 3).
- **Tests nativos:**
  - `test_pines`: el mapa del protoboard no cambió.
  - `test_pines_pcb`: cada señal está en su GPIO, en el lado correcto de la DevKit y en el mismo
    orden vertical que los pads de su módulo, que es la condición para que las pistas no se crucen.

## Primera prueba en la PCB

1. `pio run -e verif_pines_pcb -t upload`, abrir el monitor y revisar la línea `# mapa PCB`. Con
   electrodos y manguera, comprobar ECG, LO±, HX711, batería, OLED y vibrador (`v`). La bomba y
   las válvulas quedan fijas en bajo.
2. `pio run -e portatil_pcb -t upload`. Revisar `#pines: mapa PCB`, `#oled lista` y el estado de
   la SD (`s`), y hacer una medición de presión (`p`).
