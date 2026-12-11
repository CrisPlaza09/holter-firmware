# Holter G11 — Caracterización del prototipo en la PCB (V12, 04-12-2026)

Objetivo: salir con un CSV con todo lo que el equipo informa mientras funciona con el **firmware final
(V12)**, para caracterizar después cada ámbito (ECG, presión, batería, BLE, microSD, tiempo real,
memoria, alarmas y energía). `tools/caracterizar.py` captura la salida serie de la portátil (y, si se
quiere, la del cuidador) con la hora del PC y la convierte en tablas. Funciona también con la v11.9.

## Antes de empezar (una vez)

```
pip install pyserial matplotlib
pio device list                                             # confirmar los puertos de hoy
pio run -e cuidador_v7 -t uploadfs --upload-port COM5       # la PÁGINA cambió en V12 (alarmas, curva, tiempos)
pio run -e cuidador_v7 -t upload   --upload-port COM5       # el cuidador cambió poco (aviso sin comunicación)
pio run -e portatil_final_prueba -t upload --upload-port COM4   # prueba de 20 min (presión automática cada 8 min)
```

Para la prueba de 1 h se carga `portatil_final` (presión automática cada 60 min, el perfil real).

**Comprobar la batería antes de la prueba.** La V12 hace el apagado seguro si la batería queda bajo
6,40 V durante 30 s. Si el divisor de la PCB no está calibrado y lee bajo, el equipo se dormiría en plena
prueba. Con el monitor abierto, tecla `b`: la tensión "promedio" debe coincidir con el multímetro (±0,1 V).
Si no coincide, cargar con `-D BAT_GANANCIA=…` (calibración) o, solo para la prueba, con
`-D SIN_APAGADO_SEGURO` (queda la alarma, sin dormir).

Cerrar el monitor de PlatformIO y Teleplot antes de lanzar el script (el puerto no se puede compartir). Al
abrir el puerto la ESP32 se reinicia: **la manguera debe estar desconectada** al lanzar el script (tara
inicial) y se conecta cuando aparece `#presión: tara … cuentas`.

Montaje: PCB con batería (no solo USB, para que la batería sea la real), electrodos, brazalete en el brazo,
microSD FAT32 y nodo cuidador encendido.

## Prueba de 20 min (hoy) — `portatil_final_prueba`

```
python tools/caracterizar.py --puerto COM4 --cuidador COM5 --minutos 20 --carpeta caracterizacion/c20_v12 --comandos "120:p" --nota "V12, PCB, batería, sentado"
```

El script envía `p` (medición MANUAL) en el minuto 2. Con `portatil_final_prueba` la agenda mide sola a los
8 min de esa medición (min ~10) y otra vez en el min ~18. El script pide `m` cada 10 s (tiempos y memoria).

| Minuto | Acción | Qué caracteriza |
|---|---|---|
| 0 | Lanzar el script con la manguera desconectada; conectarla tras la tara | Arranque, tara, agenda desarmada |
| 0–2 | Reposo | ECG y FC de base, deriva del cero de la presión |
| 2 | Medición manual (comando) | Inflado, desinflado, análisis, congelamiento del ECG; arma la agenda |
| 5 | Soltar un electrodo 1 min y reconectarlo | Alarma de electrodo, LED con doble destello, recuperación |
| 6 | Confirmar la alarma desde la página (si sigue activa) | Confirmación: el LED se apaga |
| 8 | Apagar el nodo cuidador (o alejarlo) | Operación desconectada, microSD sola |
| ~10 | Medición AUTOMÁTICA, sin enlace | Agenda; presión sin cuidador |
| 13 | Encender el cuidador | Reconexión, histórico y tiempo restante en el reporte |
| 15–20 | Moverse libremente; en el min ~18, otra automática | Calidad y FC con movimiento |

Opcional, al final y solo si se quiere probar el apagado seguro: tecla `Z` en un monitor aparte (simula la
batería crítica). A los ~30 s el equipo aborta, purga, muestra "APAGADO SEGURO" en la OLED 15 s y duerme;
vuelve con RESET. Queda en `eventos.csv` (`apagado_seguro`).

## Prueba de 1 h (otro día) — `portatil_final`

```
python tools/caracterizar.py --puerto COM4 --cuidador COM5 --minutos 65 --carpeta caracterizacion/c60_v12 --comandos "120:p" --nota "V12, 1 h, perfil final"
```

Medición manual en el min 2 y automática en el min ~62. Mismo guion del electrodo y del cuidador en los
primeros 20 min y después uso normal. Para más mediciones, agregar tiempos a `--comandos`
(cada `p` es una manual y reinicia la cuenta de la hora).

## Qué queda en la carpeta

| Archivo | Contenido |
|---|---|
| `crudo_portatil.txt`, `crudo_cuidador.txt` | Todo, con la hora del PC. Todo lo demás sale de aquí (`--resumir` lo regenera) |
| `segundos.csv` | Una fila por segundo: estado, FC, calidad, alarmas (y su máscara técnica), fase y presión del brazalete, bomba, válvulas, lecturas del HX711, batería, BLE, LED encendido (ms), tiempo a la próxima automática, CPU |
| `metricas.csv` | Cada 10 s: cómputo y atraso máximos del lazo de 250 Hz, HX711, `t_bp`, OLED, heap libre y mínimo |
| `sd.csv`, `bateria.csv`, `historico.csv` | microSD, batería (pin y promedios) e histórico BLE |
| `presion.csv` | Una fila por medición: manual o automática, PAS, PAD, PAM, FC, oscilaciones, tiempo al objetivo, duración, código y motivo, análisis `# OSC` |
| `eventos.csv` | Alarmas, confirmaciones, estados, BLE, agenda, abortos, fallas neumáticas, apagado, comandos y reinicios |
| `tiempos_consumo.json` | Segundos en cada estado de consumo (BLE, bomba, cada solenoide, OLED, LED) |
| `resumen.txt`, `figuras*.png` | El resumen y los gráficos |

## Energía (cuando se midan las corrientes con los multímetros)

El ESP32 mide la tensión de la batería pero no la corriente, y en 20 min la caída de tensión queda en el
orden del ruido del ADC. La energía sale de un **modelo por estados**:

1. Con el multímetro en serie con la batería, medir la corriente en cada estado estable: monitoreo con BLE
   conectado y desconectado, bomba encendida, solenoide de purga cerrada, solenoide de bloqueo cerrada, OLED
   encendida (forzar una alarma) y LED de alarma.
2. Guardarlas en `caracterizacion/corrientes.json` (`base_ma` = monitoreo desconectado; las demás, lo que
   **suma** cada cosa sobre esa base):

```json
{"v_bateria": 7.4, "capacidad_mah": 2000,
 "base_ma": null, "ble_conectado_extra_ma": null, "bomba_extra_ma": null,
 "purga_extra_ma": null, "bloqueo_extra_ma": null, "oled_extra_ma": null, "led_extra_ma": null}
```

3. `python tools/caracterizar.py --resumir caracterizacion/c20_v12 --corrientes caracterizacion/corrientes.json`

Con T el total de segundos y t_k los segundos en el estado k:

    I_media = I_base + Σ_k ΔI_k · t_k / T
    E = V_bat · I_media · T
    autonomía = capacidad / I_media

No capta los picos breves (arranque de la bomba, escrituras de la microSD). El perfil de presión de la
prueba de 20 min (3 mediciones) no es el de 24 h (1 por hora): para la autonomía conviene la prueba de 1 h.
