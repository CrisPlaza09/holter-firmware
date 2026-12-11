# Holter v3 — Guía de pruebas 3: almacenamiento en microSD

Proyecto II, IEE2913 (PUC), Grupo 11 · 14-10-2026 · Firmware v3 con microSD (formato de datos 1, sin cambios).

**Primer mensaje sugerido para el chat que guíe las pruebas:**

> Adjunto `holter_v3_sd.zip` y `GUIA_PRUEBAS_SD.md`. Partamos por la conexión del módulo (§1) y el banco
> de prueba (§2). Una prueba a la vez: antes de cada una dime qué buscamos, con los comandos en bloques
> separados. Yo te pego la salida del monitor serie y la de `revisar_sesion.py`.

---

## 0. Qué se construyó

```
loop() núcleo 1 ── cadena ── cierre de segundo ──┬── encolar() ──► t_comms (núcleo 0) ──► BLE   (sin cambios)
                                                 └── logger_guardar() ──► pool de 16 bloques + cola
                                                                           │
                                         t_logger (núcleo 0, prioridad 4) ◄┘
                                           almacen_escribir() ──► /sd/S0003/ECG00000.BIN, DET…, EVT…
```

| Pieza | Qué hace | Dónde |
|---|---|---|
| `lib/almacen` | Sesiones, archivos por flujo y por hora, casillas fijas, buffer de 4 KB, `f_sync` cada 10 ECG y tras cada bloque de eventos, recuperación tras un corte, salto de seq al reiniciar, lectura por seq | Sin Arduino: probado en el PC (15 tests, con cortes simulados) |
| `lib/logger` | Monta la SD, abre la sesión, tarea `t_logger`, reintento si la tarjeta falla, estadísticas de latencia | ESP32 |
| `lib/pool_bloques` | 16 buffers fijos; tomar y devolver nunca bloquean | ESP32 |
| `lib/cadena` | Acepta `seq_inicial`, `seq_evt_inicial`, `id_evento_base` para continuar una sesión | Probado en el PC |
| `src/prueba_sd` | Banco: montaje, latencia (ráfaga y ritmo real), recuperación e integridad | Entorno `prueba_sd` |
| `src/prueba_portatil` | Ahora guarda todo en la SD además de enviarlo por BLE | `-D SIN_SD` para no usarla |
| `tools/revisar_sesion.py` | Revisa una carpeta de sesión: válidos, huecos, inválidos, cobertura, saltos de reloj, eventos; exporta el ECG | PC |
| `tools/simular_sd` | Genera en el PC una sesión de ejemplo (para probar las herramientas sin placa) | PC |

**Por qué `t_logger` va en el núcleo 0.** El driver SD de Arduino espera a la tarjeta preguntándole en un
lazo, sin soltar la CPU, hasta 500 ms (`sdWait` en `sd_diskio.cpp`). En `prueba_portatil` el muestreo es
una espera activa en `loop()` con prioridad 1 en el núcleo 1: cualquier tarea de mayor prioridad en ese
núcleo que se quede esperando a la tarjeta detendría el muestreo. En el núcleo 0, con prioridad 4, solo
usa el tiempo que le sobra a t_comms y al BLE. En la arquitectura final (timer de hardware y `t_acq` con
prioridad 23) vuelve al núcleo 1, por debajo de la adquisición.

**Sesiones.** Al encender se **continúa la última sesión** de la tarjeta. El comando `n` en el monitor
serie cierra la sesión y reinicia con una nueva. Al continuar, los seq siguen desde el último bloque
válido + 60 (y los eventos + 8, los id + 128): los bloques que alcanzaron a salir por BLE pero no a
sincronizarse se perdieron de la tarjeta, y sin el salto se reusarían sus números con datos distintos.
Sin tarjeta al arrancar, el equipo funciona solo en vivo (sesión ≥ 10000).

---

## 1. Conexión del módulo

El módulo de la foto (lector microSD "mini", 6 pines) normalmente no trae regulador ni adaptador de
niveles: **se alimenta con 3,3 V**. Revisar la serigrafía antes de conectar: si dice 5V y tiene un
regulador de 3 patas, es otro tipo de módulo y conviene decirlo antes de seguir.

| Módulo | ESP32 DevKit | Nota |
|---|---|---|
| GND | GND | |
| VCC (3V3) | 3V3 | **No a 5 V** |
| MISO | GPIO19 | VSPI |
| MOSI | GPIO23 | VSPI |
| SCK (CLK) | GPIO18 | VSPI |
| CS | GPIO5 | Pin de arranque: debe estar en alto al encender; la resistencia de 10 kΩ del módulo (o la del diseño) lo asegura |

- Cables cortos (idealmente < 10 cm) y un condensador de 10–47 µF entre VCC y GND junto al módulo: la
  tarjeta pide picos de ~100 mA al escribir.
- **Tarjeta en FAT32.** El core de Arduino (FatFs de ESP-IDF 4.4) no lee exFAT, que es el formato de
  fábrica de las tarjetas de 64 GB o más. Lo más simple es una de 4–32 GB; Windows la formatea en FAT32
  desde el Explorador.
- El bus va a 4 MHz (`SD_FRECUENCIA_HZ` en `config_portatil.h`): sobra para ~0,7 kB/s y tolera la
  protoboard.

---

## 2. Prueba 1 — Banco de la SD (`prueba_sd`)

**Qué buscamos.** Que el módulo funciona con este cableado, cuánto se demora la tarjeta en el peor caso
(dato que faltaba para dimensionar el pool, `TEMAS_PENDIENTES.md` §1.3) y que todo lo escrito se lee
igual. Escribe en `/sd/BANCO/`, no en las sesiones reales. Dura ~3 min.

```
pio run -e prueba_sd -t upload
```
```
pio device monitor -e prueba_sd
```

**Qué mirar en la salida:**

| Paso | Criterio |
|---|---|
| 1. Montaje | "montada" con tipo y tamaño. Si dice "NO MONTA", revisar §1 en el orden que indica el mensaje |
| 2. Ráfaga | Velocidad en kB/s (debe ser ≫ 0,66 kB/s) y los dos histogramas. Anotar la **máxima con f_sync** |
| 3. Ritmo real | Los mismos histogramas con pausas de 1 s; aquí suelen aparecer las esperas largas de la tarjeta |
| 4. Recuperación | "continúa en seq X (esperado X)" con los dos números iguales; **0 distintos o ilegibles** |
| 5. Resumen | "RESULTADO: OK" y cuántas veces cubre el pool (8 s) la peor espera |

Si la peor espera supera ~1 s, o si el paso 4 muestra distintos, parar y revisar antes de seguir.
Opcional: repetir con `-D BANCO_FRECUENCIA_HZ=20000000` en `platformio.ini` para ver si cambia algo.

---

## 3. Prueba 2 — Flujo completo con SD

**Qué buscamos.** Que el portátil guarda cada bloque sin perder ninguno mientras transmite por BLE, y que
lo guardado es lo mismo que vio el cuidador. Es la primera evidencia del almacenamiento local de 24 h.

```
pio run -e prueba_portatil -t upload
```
```
pio device monitor -e prueba_portatil
```

Al arrancar debe aparecer `#sd tarjeta … · sesión S000N nueva` (o "continuada"). Dejarlo **10 min** con el
cuidador y la página abiertos, provocando una alarma (soltar un electrodo > 5 s) y confirmándola.

**Cada 10 s aparece una línea `#sd`:**

| Campo | Criterio |
|---|---|
| escritos | Crece ~2 por segundo (ECG + DETECTOR) más los bloques de eventos |
| descartados, rechazados, fallas | **0** |
| máx escritura / máx con f_sync | Del orden de lo medido en §2 |
| pool libre (mín) | Lejos de 0 (≥ 12 de 16 es lo esperable) |

Al terminar, `s` + Enter imprime el estado final. Desenchufar, sacar la tarjeta, copiar la carpeta
`S000N` al PC y correr:

```
python tools/revisar_sesion.py E:\S000N --eventos
```

Criterio: ECG y DETECTOR con los mismos bloques válidos, **0 inválidas**, cobertura 100 % (salvo el
último segundo, que puede no haberse sincronizado al desenchufar), y la alarma con su confirmación en la
lista de eventos. Para comparar con lo que vio el cuidador, la FC por segundo está en el DETECTOR:
`python tools/leer_bloques.py E:\S000N\DET00000.BIN --csv det.csv`.

---

## 4. Prueba 3 — Cortes y fallas

Cada una con el flujo de §3 corriendo. Después de cada una, `revisar_sesion.py` sobre la carpeta.

| # | Acción | Qué debe pasar |
|---|---|---|
| 4a | Botón EN (reinicio) | Arranca con "sesión S000N continuada · seq X". En `revisar_sesion.py`: un hueco de 60 casillas en ECG y DETECTOR, y un salto de reloj (la hora vuelve a contar desde el encendido hasta que el cuidador la corrige) |
| 4b | Desenchufar el USB mientras escribe | Al volver: "continuada" y, a veces, "#sd recuperación: N casillas inválidas al final". Se pierden a lo más ~10 s antes del corte |
| 4c | Sacar la tarjeta en marcha, esperar 20 s y volver a ponerla | La línea `#sd` muestra `SIN MONTAR`, luego `fallas 1`, `montajes 1`. El ECG y el BLE no se detienen. En la carpeta, un hueco del tiempo sin tarjeta (sin salto de 60) |
| 4d | `n` + Enter | Se cierra la sesión, el equipo reinicia y crea `S000N+1` |

En 4c, si el muestreo se interrumpe (la FC o la traza de la página se congelan), anotarlo: indicaría que
la espera del driver sí afecta al núcleo 1.

---

## 5. Qué anotar para el informe

- Tipo y tamaño de la tarjeta; velocidad en ráfaga; peor latencia sin y con `f_sync` (ráfaga y ritmo
  real); margen del pool.
- Bloques escritos, descartados y rechazados en los 10 min de §3, y la cobertura de `revisar_sesion.py`.
- Resultado de 4a–4d (qué se perdió en cada caso y por qué).
- RAM estática: `prueba_portatil` pasó de ~44 KiB a ~61 KiB (almacen ~10 KiB, pool ~8,5 KiB).

---

## 6. Decisiones abiertas

1. **Política de sesión al encender**: hoy continúa la última. La alternativa es crear una nueva en cada
   encendido (un reinicio partiría el registro en dos). A futuro, el botón "nueva sesión" debería estar
   en la página del cuidador (un `OP_NUEVA_SESION` nuevo en `op_ctrl`).
2. Tamaño definitivo del pool con la latencia medida (§2).
3. Dónde quedan las 24 h del lado del cuidador (SD en el cuidador: `lib/almacen` sirve igual).
4. Histórico por BLE (60 %): `almacen_leer` ya entrega cualquier bloque sincronizado; falta que
   `t_logger` atienda los pedidos de `OP_PEDIR_DESDE` y la marca de agua.
