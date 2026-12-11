# Holter V5 — Guía de pruebas en la placa (una a la vez)

Proyecto II, IEE2913 (PUC), Grupo 11 · 25-10-2026 · Firmware V5 (formato de datos 1, sin cambios de layout).

Cada prueba agrega una sola pieza sobre la anterior. Si una falla, no se avanza: se manda la salida del
monitor serie y se corrige esa pieza. Las pruebas 1 a 4 se pueden hacer sin la portátil completa.

**Primer mensaje sugerido para el chat que guíe las pruebas:**

> Adjunto `holter_v5.zip`, `INTEGRACION_ESP32.md` y esta guía. Vamos en la prueba N. Antes de cada paso
> dime qué buscamos, con los comandos en bloques separados. Yo te pego la salida del monitor serie.

---

## 0. Qué se construyó

```
núcleo 1  loop() a 250 Hz ── ECG ── cadena (qrs, fc, calidad, alarmas, fsm_demo, bloques, eventos)
            │  si DT del HX711 está en bajo: 26 pulsos ── lib/medicion_pa (tara, filtro, fsm_presion,
            │                                             buffer, bloques FLUJO_PRESION)
            │  1 vez por segundo: batería (lib/bateria) ── cadena
            │  cada tick: duty del vibrador (lib/vibrador) ── LEDC en GPIO27
núcleo 0  t_comms (5) BLE · t_logger (4) microSD · t_bp (3) lib/osc al terminar el desinflado
          t_ui (1) OLED solo con alarma (lib/ui_alarma)
cuidador  BLE ── WebSocket ── dashboard: presión en vivo, curva, historial, tara, abortar, reporte con tabla
```

| Pieza nueva | Qué hace | Probado sin placa |
|---|---|---|
| `lib/medicion_pa` | Del crudo del HX711 al `EV_PRESION`: tara, lecturas corruptas, FSM manual, buffer, bloques, análisis | `test_medicion_pa`: las capturas reales brazo1 y brazo2 dan **lo mismo que v4 y Python** (123,2/70,8 y 126,3/82,6), también con los tiempos cuantizados a 4 ms del lazo |
| `lib/fsm_presion` | Inflado manual: objetivo **160 mmHg**, fin bajo 30, abortos | `test_fsm_presion` (11 tests) |
| `lib/bateria` | mV del pin → V (calibrable), promedio de 20 s, % (tabla del compañero), batería baja con histéresis | `test_bateria` (7) |
| `lib/vibrador` | Patrón: 300 ms cada 1 s sin confirmar, nada confirmada, callado durante la medición salvo prioridad alta | `test_vibrador` (4) |
| `lib/ui_alarma` | Texto de la OLED: apagada sin alarma; con alarma, cuál, prioridad, valor, confirmada, +N | `test_ui_alarma` (5) |
| `lib/alarmas`, `lib/fsm_demo`, `lib/cadena` | Alarmas de batería baja y presión alta/baja; estado `EST_MED_PRESION`; `EV_PRESION`, `EV_BATERIA` | tests existentes + 12 nuevos |
| `lib/resumen` | Tabla de mediciones y batería en el reporte (versión 3) | `test_resumen` (+4) |
| `data/` | Panel de presión, curva, historial, tara en dos pasos, abortar; batería en la barra y en Equipo; reporte con tabla de presión, CSV y batería (inicio, final, mínima) | `tools/probar_pagina` (104 verificaciones: 31 de presión con brazo1, 17 de batería) |

En el PC: `pio test -e native` (182 tests). Los cuatro programas V5 se compilaron para la ESP32 con el core
2.0.17 (`tools/compilar_esp32/compilar_v5.sh`): portátil 706 KiB de flash y 106,5 KiB de RAM estática.

## 1. Prueba 0 — Pines (`verif_pines_v5`)

Recablear según `INTEGRACION_ESP32.md` §4 (HX711 DT 33 / SCK 25, batería 32, OLED 21/22, vibrador 27 por el
MOSFET con 10 kΩ de gate a GND).

```
pio run -e verif_pines_v5 -t upload && pio device monitor -e verif_pines_v5
```

| Verificar | Cómo | Anotar |
|---|---|---|
| Vibrador | Vibra 1 s al arrancar; al apretar EN no da tirón; `w` barre 25/50/75/100 % | ¿Se siente al 25 %? |
| ECG | ~250 Hz; con electrodos `LO 00` y amplitud; al soltar uno cambia LO | — |
| HX711 | 11–12 lecturas/s; tara con la manguera desconectada; sigue al manómetro | **`us(max)` de la lectura** |
| Batería | Comparar la V de la línea con el multímetro | V placa y V multímetro |
| OLED | El escaneo I2C muestra solo `0x3C`; `a` dibuja una alarma; `o` la apaga | **µs de `display()`** |
| Lazo | `lazo atraso max` en reposo y con el HX711 leyendo | µs |

## 2. Prueba 1 — Presión sola (`prueba_presion_v5`)

Mismo código de presión que la portátil (`lib/medicion_pa`), sin ECG ni BLE.

```
pio run -e prueba_presion_v5 -t upload && pio device monitor -e prueba_presion_v5
```

1. Arrancar con la manguera **desconectada** (tara). Conectar: la OLED dice `LISTO`.
2. Medir con el monitor comercial en el mismo brazo; esperar 1–2 min.
3. Inflar con la pera hasta 160 mmHg o más (la OLED dice `OK: soltar la pera`), soltar, no mover el brazo.
4. Bajo 30 mmHg: la OLED muestra `PAS/PAD`, PAM y pulso. Por serie, la línea `# OSC …`.
5. Repetir 3 veces. Luego: inflar solo hasta ~140 y soltar → `ERROR inflar mas`; e inflar y mandar `a`.

| Anotar por maniobra | |
|---|---|
| Nuestro PAS/PAD/PAM y pulso | Monitor comercial PAS/PAD y pulso |
| `fs` (≈ 11,5) · `latidos`, `rechazados`, `irregularidad` | `t_calculo_ms` (v4: 7,8 ms) |

Para comparar con Python: guardar el monitor con `log2file` (las líneas `C,…` son el formato de v4) y pasar
el archivo por `tools/oscilometria.py`.

## 3. Prueba 2 — Portátil V5 con ECG, BLE y SD (`portatil_v5`)

Primero sin presión ni pantalla conectadas: el firmware sigue sin ellas (el HX711 ausente se detecta y se
deshabilita; la OLED que no responde se informa y se omite).

```
pio run -e portatil_v5 -t upload && pio device monitor -e portatil_v5
pio run -e cuidador_v5 -t uploadfs && pio run -e cuidador_v5 -t upload     (en la otra placa)
```

| Verificar | Igual que en v3 (`prueba_portatil`) |
|---|---|
| FC correcta, calidad, BLE con el cuidador, dashboard en `http://192.168.4.1` | ✓ |
| microSD: línea `#sd … escritos N` creciendo, sin `descartados` | Seguir `GUIA_PRUEBAS_SD.md` §3 (aún no se probó en la placa) |
| `m`: métricas | **atraso máx del lazo, heap libre (mín)** |

## 4. Prueba 3 — Vibrador

Provocar una alarma: soltar un electrodo 5 s (alarma de electrodo, prioridad media).

| Verificar | |
|---|---|
| Pulsos de 300 ms cada 1 s (también en el LED azul de la placa) | ✓ |
| Confirmar desde el dashboard → se calla | ✓ |
| Con el motor vibrando, la calidad del ECG no pasa a "ruido" | Mirar la tira del dashboard |

## 5. Prueba 4 — Batería

La línea por segundo muestra `bat 7.42 V 45 % (pin 1484 mV)`. La tecla `b` (y cada 10 s) imprime el detalle: mV del pin, tensión instantánea y promedio, V por celda, %, estado y la calibración en uso. Con la fuente de laboratorio en lugar de la
batería (o con la batería en dos estados de carga), anotar en dos tensiones distintas (p. ej. 6,5 y 8,3 V)
los **mV del pin** y la **tensión del multímetro**. Con esos dos puntos:

```
ganancia = (V2 − V1) / (pin2 − pin1)         (en mV/mV)
offset   = V1 − ganancia · pin1              (en mV)
```

y compilar con `-D BAT_GANANCIA=<ganancia>f -D BAT_OFFSET_MV=<offset>f` (en `platformio.ini`). Aceptación:
dentro de ±0,05 V del multímetro en un tercer punto (p. ej. 7,4 V) y el % estable (cambia en pasos, no salta).
Bajo 7,0 V se activa la alarma de batería baja (umbral PROVISIONAL, §7.4).

En el dashboard (subir `data/` con `pio run -e cuidador_v5 -t uploadfs`): indicador de batería en la barra
superior (% y nivel; ámbar bajo 25 %, rojo con la alarma) y en Equipo el % y la tensión total y por celda,
los mismos valores que la línea serie. Con la batería baja: aviso rojo, alarma en la lista y "BAJA: cargar
pronto". En el reporte: batería al inicio, al final y mínima de la sesión (de los EV_BATERIA, que la
portátil envía cada vez que el % cambia 5 puntos o la tensión 100 mV). Probado sin placa con `tools/probar_pagina/probar_bateria.js` (descarga simulada de 7,40 a 6,70 V
pasando por `lib/bateria`).

## 6. Prueba 5 — OLED solo con alarma

| Verificar | |
|---|---|
| Apagada en adquisición normal | ✓ |
| Con la alarma de electrodo: `ALARMA  prio MEDIA` / `ELECTRODO` / `sin confirmar` | ✓ |
| Confirmar desde el dashboard → `confirmada`; al reconectar el electrodo se apaga | ✓ |
| `m`: `OLED … máx X ms` y atraso del lazo | **igual que en la prueba 2** |

## 7. Prueba 6 — Presión en la portátil y en el cuidador

Conectar el HX711. Arranque con la manguera desconectada (tara), conectar, y medir como en la prueba 1.

| Verificar | |
|---|---|
| Serie: `#presión 1: inflando`, `… soltar la pera`, `… desinflando`, `# OSC …`, `#presión 1: PAS/PAD …` | ✓ |
| Dashboard: "Inflando · N mmHg" y luego "Desinflando: no mover el brazo", con la curva en vivo y el botón Abortar | ✓ |
| Al terminar: PAS/PAD, PAM, FC (la del ECG), historial y la curva completa con PAS y PAD marcadas | ✓ |
| Estado del equipo: "medición de presión" durante la maniobra | ✓ |
| El ECG no pierde muestras durante la medición (`descartes` en 0, FC estable) | ✓ |
| Recargar la página después de medir: sigue mostrando la última medición | ✓ |
| Botón "Tarar sensor" (dos clics, manguera desconectada) → serie: `#presión: tara …` | ✓ |
| Reporte de la sesión: tabla de presión y CSV | ✓ |
| SD: `tools/revisar_sesion.py` muestra bloques `PRESION`; `tools/leer_bloques.py` muestra el `EV_PRESION` | ✓ |
| Mismo resultado que la prueba 1 sobre maniobras equivalentes | Anotar los 3 resultados |

## 8. Prueba 7 — 30 minutos

`portatil_v5` completo, con una medición de presión cada ~5 min. Cada 10 min mandar `m` y `s`.

| Anotar | Aceptación (umbrales a fijar) |
|---|---|
| Heap libre mínimo | > 30 KB |
| Atraso máx del lazo | sin cambios respecto de la prueba 2 |
| `descartes` de la cola BLE y `descartados` de la SD | 0 |
| `t_bp máx` | ≈ 8 ms |

## 9. Lo que queda por decidir (INTEGRACION_ESP32.md §7)

Umbrales provisionales en el código, para confirmar con el grupo: batería baja 7,0 V (se levanta en 7,2 V);
presión alta PAS ≥ 160 o PAD ≥ 100; presión baja PAS ≤ 90; vibrador callado al confirmar (sin recordatorio);
duty del motor 230/255 (≈ 3,0 V medios, ESTIMADO).

Ojo con la presión alta: con el objetivo de inflado en 160 mmHg, una PAS cercana o sobre 160 no se puede
medir (osc no encuentra el cruce sistólico y el resultado es "inflado insuficiente"). La alarma por PAS ≥ 160
solo se puede activar si se infla más; la de PAD ≥ 100 sí funciona inflando a 160 si la PAS queda bajo ~150.
