# Holter V11 — Guía de pruebas en la placa (lunes 16-11-2026)

Proyecto II, IEE2913 (PUC), Grupo 11 · Firmware V11 (`holter_v11.zip`; formato de datos 1, sin cambio de layout).

Prueba en la placa todo lo que hoy está verificado solo en el PC: la microSD de la portátil (fase 0), los
estados y alarmas de V9, la microSD del cuidador (V10) y el histórico con el reporte (V11). **Actualizada a V11.4**
(16-11, tras las primeras pruebas: sin WiFi cliente ni NTP, red `Holter-Cuidador-G11`, freno del histórico)
y a V11.5 (reporte más liviano: ECG guardado solo con el cuidador al día; `tools/comparar_tarjetas.py`). Cada
prueba se apoya en la anterior: **si una falla, parar y revisar antes de seguir.** Detalle de cada
versión en `CONTINUAR_V7_2.md` §6 (V9), §7 (V10) y §8 (V11). **V11.8 (almacenamiento y envío por partes): prueba 11**,
que se puede hacer sola con las dos placas ya funcionando (`CONTINUAR_V7_2.md` §10–11).

**Primer mensaje sugerido para el chat que guíe las pruebas:**

> Adjunto `holter_v11.zip` y esta guía. Vamos en la prueba N. Antes de cada paso dime qué buscamos, con los
> comandos en bloques separados. Yo te pego la salida del monitor serie (y los logs de `logs/`).

| # | Prueba | Duración (estimación) | Placa |
|---|---|---|---|
| 0 | Preparación | 15 min | — |
| 1 | Banco de la microSD de la portátil (`prueba_sd`) | 5 min | portátil |
| 2 | Cuidador solo: microSD, red WiFi, hora NTP, CRC32 | 10 min | cuidador |
| 3 | Portátil V11: arranque, microSD, CRC32 | 5 min | portátil |
| 4 | Enlace: vivo, guardado en el cuidador e histórico inicial | 10 min | ambas |
| 5 | Estados y alarmas de V9 | 20 min | ambas |
| 6 | **Demo: 30 s conectado + 15 s sin cuidador + reconexión** | 5 min | ambas |
| 7 | Reinicio de la portátil sin conexión | 5 min | ambas |
| 8 | Desconexión larga (~10 min) | 15 min | ambas |
| 9 | Cortes de la microSD de la portátil | 10 min | ambas |
| 10 | Cierre: revisar y comparar las dos tarjetas | 15 min | PC |
| 11 | **Almacenamiento y envío por partes (V11.8): enviar, detenerse, continuar** | 30 min | ambas |

---

## 0. Preparación

- **Dos microSD en FAT32** (4–32 GB; las de 64 GB vienen en exFAT y el core no lo lee). Una para cada placa.
- **Módulo grande (con AMS1117 y adaptador de niveles): VCC a 5 V.** El regulador necesita ~1 V de margen
  (estimación con el dropout típico del AMS1117); a 3,3 V la tarjeta queda por debajo de lo que pide. En la
  portátil, confirmar que hay 5 V disponibles; si la portátil usa el módulo mini sin regulador, ese va a 3,3 V.
- Pines (los dos nodos): SCK 18, MISO 19, MOSI 23, CS 5, cables cortos.
- **Sesión nueva en la portátil** antes de empezar (`n` + Enter en su monitor): la S0001 arrastra semanas de
  pruebas y reinicios (16-11: llenó los rangos del cuidador).
- `holter_v11.zip` descomprimido; en esa carpeta:

```
pio device list
```

Anotar qué COM es cada placa (hasta ahora: portátil COM4, cuidador COM5). Si cambian, reemplazar en los comandos.

---

## 1. Banco de la microSD de la portátil (`prueba_sd`)

**Qué buscamos:** que el módulo y la tarjeta funcionan con este cableado y cuánto se demora la tarjeta en
el peor caso. Escribe en `/sd/BANCO/`, no toca las sesiones. Ya descrito en `GUIA_PRUEBAS_SD.md` §2.

```
pio run -e prueba_sd -t upload --upload-port COM4
```
```
pio device monitor -e prueba_sd --port COM4
```

| Criterio | OK si |
|---|---|
| Montaje | "montada" con tipo y tamaño |
| Ráfaga | kB/s ≫ 0,66; anotar la **máxima con f_sync** |
| Recuperación | "continúa en seq X (esperado X)", 0 distintos o ilegibles |
| Resumen | "RESULTADO: OK" |

Si no monta: VCC (5 V en el módulo grande), FAT32, cableado. Si la peor espera supera ~1 s, avisar antes de seguir.

---

## 2. Cuidador solo: microSD, memoria, CRC32 (V11.4)

**Qué buscamos:** que el cuidador monta su tarjeta, arranca sin reiniciarse y le queda RAM. (V11.4 ya no usa
WiFi cliente ni NTP: la hora viene del navegador del computador.)

Primero las páginas, después el programa:

```
pio run -e cuidador_v7 -t uploadfs --upload-port COM5
```
```
pio run -e cuidador_v7 -t upload --upload-port COM5
```
```
pio device monitor -e cuidador_v7 --port COM5 -f esp32_exception_decoder
```

| Línea | OK si |
|---|---|
| `#mem al arrancar …`, `#mem tras BLE`, `#mem tras microSD`, `#mem tras WiFi` | **Anotar** (16-11, V11.2: 165 092 → 145 520 → 105 032 → 51 672 B) |
| `#crc32: X us por bloque de 532 B (240 MHz)` | **Anotar X** (16-11: 62,9 µs) |
| `#sd tarjeta de N MB: depósito listo en /sd/cuidador` | Si dice "sin tarjeta": VCC 5 V, FAT32, cableado |
| `#red Holter-Cuidador-G11 (clave holter-g11), página en http://192.168.4.1` | |
| `#cuidador V11.4 listo, heap libre H (mín M), bloque mayor B` | **Anotar H, M y B**; sin reinicios después |

Conectar el celular o el PC a **Holter-Cuidador-G11** (clave `holter-g11`) y abrir `http://192.168.4.1/`. La
página le da la hora al cuidador: la línea de estado pasa de `hora sin hora (abrir la página)` a `hora del navegador`.

---

## 3. Portátil V11: arranque, microSD, CRC32

```
pio run -e portatil_v7 -t upload --upload-port COM4
```
```
pio device monitor -e portatil_v7 --port COM4
```

(El monitor de la portátil ya guarda el log en `logs/`.)

| Línea | OK si |
|---|---|
| `#crc32: X us por bloque …` | **Anotar X** |
| `#sd tarjeta … sesión S000N nueva` (o continuada) | Con tarjeta montada |
| `#estado: arranque -> monitoreo` | Tras la tara (o a los 10 s sin HX711) |
| `s` + Enter | `#sd S000N montada | escritos …, descartados 0, rechazados 0` |
| `m` + Enter | **Anotar `atraso máx`** del lazo (referencia para la prueba 8) |

---

## 4. Enlace: vivo, guardado en el cuidador e histórico inicial (V10–V11)

**Qué buscamos:** que el cuidador guarda todo lo que recibe y que, al conectarse, pide a la portátil lo que
grabó antes de la conexión.

Con las dos placas encendidas (portátil desde hace ≥ 1 min, para que tenga algo grabado) y los dos
monitores abiertos.

| Dónde | OK si |
|---|---|
| Cuidador | `#portátil encontrada …` y luego `#hist pido flujo 0 desde 0 hasta el vivo (sesión N)` (también flujos 1–3) |
| Portátil | `#hist pedido flujo 0 desde 0 hasta el vivo` y una línea `histórico ENVIANDO | enviados …` |
| Cuidador, línea de cada segundo | `guardados` crece igual que `bloques` + histórico; `errores 0, descartes 0`; luego `histórico al día` |
| Página `index.html` | Estadísticas con "microSD del cuidador: N guardados · histórico al día" |

**Anotar:** los **kB/s** del cuidador mientras dice `histórico PIDIENDO` **sin la página abierta** (16-11: ~19 kB/s
en promedio, 8–60 kB/s). Con la página abierta el cuidador frena el histórico a ~10 bloques/s por flujo
(`con freno: página abierta`) para dejarle radio al WiFi: **abrir la página después de `histórico al día`**.

Si dice `#hist no se pedirá histórico (…)`: el mensaje dice si falta la microSD del cuidador o si la portátil
tiene firmware anterior a V10.

---

## 5. Estados y alarmas de V9

Ya descrito en `CONTINUAR_V7_2.md` §6.6. Resumen:

| # | Acción | OK si |
|---|---|---|
| 5a | Arranque | `#estado: arranque -> monitoreo`; la página dice "monitoreo" |
| 5b | Con electrodos y brazalete, "Medir presión" en la página | Serie: `#estado: monitoreo -> medicion de presion (ECG, batería y vibrador en pausa)`; líneas `[N s]` con `FC (inválida)` y `calidad pausa`. Página: "medición de presión" → "descarga del brazalete" → "monitoreo"; FC "--". La FC vuelve ~9 s después de la purga (medido en el PC). Ninguna alarma de ECG por la medición |
| 5c | Soltar un electrodo hasta que vibre (5 s), reconectar y medir enseguida, sin confirmar | No vibra durante la medición ni la descarga |
| 5d | Durante el inflado, aflojar un instante la manguera (caída > 20 mmHg) | `#ABORTO …` y `alarma … CAIDA PA ACTIVA`; en la página, alarma técnica "Caída de presión al inflar"; vibra ~30 s tras la descarga o hasta confirmar |
| 5e | Resultado de la medición | Si la PAS ≥ 140 o PAD ≥ 90 (o ≤ 90 de PAS): solo aviso en la página, sin vibrar |
| 5f | Con la bomba encendida | Los avisos del HX711 (`#aviso presión: …`) siguen solo por serie, sin alarma |

Después de 5b, `m` en la portátil: el `atraso máx` no debe ser peor que el de la prueba 3.

---

## 6. Demo: 30 s conectado + 15 s sin cuidador + reconexión (V11.5)

> **Desde V11.8 esta prueba se reemplaza por la 11.** El reporte ya no tiene "ECG continuo" (el ECG de las
> tarjetas se ve con `comparar_tarjetas.py`) y, con la página abierta, el histórico queda en pausa: el hueco
> se rellena al desconectarse de la red del cuidador, no mientras se mira.

**Qué buscamos:** ver en vivo que el hueco del tiempo sin cuidador aparece y se rellena, sin cargar al
cuidador mientras recupera, y después el ECG continuo.

1. Todo conectado y **al día** (prueba 4). Abrir `http://192.168.4.1/reporte.html`.
2. Esperar ~30 s. **Desenchufar el cuidador** 15 s (contar con el celular) y volver a enchufarlo.
3. Reconectarse a Holter-Cuidador-G11 y recargar `reporte.html`.

| Qué mirar | OK si |
|---|---|
| Monitor del cuidador | `#hist pido flujo 0 desde M hasta el vivo` con M ≈ donde quedó |
| "Datos acumulados" (se actualiza cada 5 s) | Estado "recuperando el histórico"; en la **barra de cobertura** el tramo de los 15 s aparece en rojo (falta) y pasa a verde al llegar; en la tabla, ECG "Faltan" baja a 0 |
| "ECG continuo" mientras recupera | Solo el vivo, con el aviso "el ECG guardado se carga al terminar" (a propósito: no se le pide ECG al cuidador mientras recupera) |
| Al pasar a "al día" | El gráfico se completa solo: verde (microSD) hasta el corte, el tramo recuperado y el vivo (oscuro); "últimos N seguidos" sin cortes. El botón **Cargar ECG** fuerza la carga si hace falta |

**Anotar:** cuánto tardó la barra en quedar entera (≤ ~10 s más el freno, estimación) y una captura de la
página. La prueba fuerte para el informe es la del §10 (`comparar_tarjetas.py`).

---

## 7. Reinicio de la portátil sin conexión

1. Desenchufar el cuidador.
2. Botón EN de la portátil. Debe decir `sesión S000N continuada · seq X` (el seq salta 60).
3. Esperar 20 s y enchufar el cuidador.

| OK si |
|---|
| Cuidador: `#hist la portátil no tiene ECG a–b (hueco)` con b − a + 1 = 60 (y lo mismo para DET) |
| Reporte, tabla: ECG con 60 en "No existen en la portátil" y Faltan 0 |
| Barra de cobertura: un tramo gris; los tramos de ECG: el del segundo encendido con hora "corregida" (la portátil recibió la hora del cuidador al reconectarse) |

---

## 8. Desconexión larga (~10 min)

1. Desenchufar el cuidador (o alejar la portátil) ~10 min. La portátil sigue grabando.
2. Volver a enchufarlo. Mirar el monitor del cuidador.

| Anotar | Referencia |
|---|---|
| Tiempo de `histórico PIDIENDO` a `al día` | En el PC: 10,8 s a 33 kB/s (estimación) |
| kB/s durante la recuperación | 33 kB/s sin WiFi (V7.2) |
| `descartes` del cuidador | 0 (si sube: la cola de 20 se llenó porque la microSD tardó; la portátil retransmite, no se pierde nada) |
| `m` en la portátil durante la recuperación | `atraso máx` no peor que en la prueba 3 |
| Línea `histórico …` de la portátil | `retransmisiones` bajas, `abandonados 0` |

Si va lento (< ~10 kB/s), es candidato a bajar el intervalo de conexión del cuidador a 7,5 ms.

---

## 9. Cortes de la microSD de la portátil

Con todo conectado. Igual que `GUIA_PRUEBAS_SD.md` §4:

| # | Acción | OK si |
|---|---|---|
| 9a | Sacar la tarjeta de la portátil 20 s y volver a ponerla | `#sd … SIN MONTAR`, luego `fallas 1, montajes 1`; el ECG y el BLE no se detienen. Alarma técnica "Falla de la microSD" a los ~5 s; confirmarla la silencia |
| 9b | Desenchufar la batería/USB de la portátil en plena escritura y volver a enchufar | "continuada"; en la tarjeta de la portátil se pierden a lo más ~10 s antes del corte (lo no sincronizado). Si ya se habían enviado en vivo, el cuidador los tiene igual; el resto queda como "No existen en la portátil" |

---

## 10. Cierre: revisar y comparar las dos tarjetas

Antes de apagar: `s` en la portátil (estado final). Desenchufar las dos, sacar las tarjetas y copiar
las carpetas al PC (la letra de unidad puede cambiar):

Portátil:
```
python tools/revisar_sesion.py E:\S000N --eventos
```
Cuidador (misma sesión, dentro de `cuidador`):
```
python tools/revisar_sesion.py F:\cuidador\S000N --eventos
```

| OK si |
|---|
| Portátil: 0 inválidas (salvo al final si se cortó la energía), huecos de 60 donde hubo reinicios |
| Cuidador: los mismos rangos de seq válidos que la portátil. Las casillas que nunca recibió pueden salir como "inválidas" en vez de "en cero" (normal: se escribe por posición) |
| Los mismos eventos (alarmas con su confirmación, mediciones de presión) en las dos |

**Comparación bloque a bloque y gráfico de la demo (V11.5, sin cargar al cuidador):**
```
python tools/comparar_tarjetas.py E:\S000N F:\cuidador\S000N --png demo.png --corte 30 --reconexion 45
```
(con `--corte`/`--reconexion` en los seq de la demo, que se leen en el monitor del cuidador). Criterio:
`distintos 0` y `RESULTADO: OK`; "solo en la portátil" = lo que el cuidador todavía no tenía al sacar las
tarjetas. El PNG pone el ECG de las dos tarjetas una sobre otra, con lo que falta sombreado: es la figura
para el informe.

ECG a CSV para el procesamiento offline:
```
python tools/revisar_sesion.py E:\S000N --ecg-csv ecg_S000N.csv
```

Guardar las carpetas de las dos tarjetas y los logs (`logs/`): son los datos para el procesamiento offline (OFF).

---

## 11. Almacenamiento y envío por partes (V11.8)

Qué demostramos: (a) la microSD del cuidador guarda todo lo que llega; (b) el histórico se envía por partes:
empieza, **se detiene** cuando alguien se conecta al cuidador y **continúa** desde donde quedó cuando se
desconecta; (c) al final las dos microSD tienen los mismos bloques. El ECG en vivo de la página principal
sigue igual. Diseño en `CONTINUAR_V7_2.md` §10 y §11. **Solo se graba el cuidador**; la portátil sigue con
V11.6. Comandos desde la carpeta que contiene `platformio.ini`; cerrar los monitores antes de grabar.

```
pio device list
```
```
pio run -e cuidador_v7 -t uploadfs --upload-port COM9
```
```
pio run -e cuidador_v7 -t upload --upload-port COM9
```
Monitor del cuidador (con el decodificador de errores y el log en `logs/`; las teclas `?`, `m`, `w`, `h` van sin Enter):
```
pio device monitor -e cuidador_v7 -p COM9 -f esp32_exception_decoder -f log2file
```
Monitor de la portátil:
```
pio device monitor -e portatil_v7 --port COM4
```

**11.0 Sesión nueva.** En el monitor de la portátil, `n` (sesión nueva): así la barra de cobertura muestra solo esta prueba.

**11.1 Arranque del cuidador (portátil apagada, nadie en la red).** Copiar las líneas `#mem`, la línea
`#sd … sesiones guardadas (última S…)` y `#cuidador V11.8 listo`.

**11.2 Grabar con el cuidador apagado (lo que habrá que enviar después).** Encender la portátil, esperar a
que el cuidador diga `ble conectado` y `al día`. **Desenchufar el cuidador ~5 min** (la portátil sigue
grabando en su microSD). Volver a enchufarlo, sin que nadie esté conectado a su red.

**11.3 Empieza a enviar.** En el cuidador: `#hist pido flujo 0 desde …` y la línea de estado con
`histórico PIDIENDO (libre)` y los kB/s. Dejarlo **~3 s** (en el PC se pone al día a ~32 kB/s: 5 min de ECG
son ~10 s; ESTIMACIÓN para la placa).

**11.4 Se detiene.** Conectar el computador a `Holter-Cuidador-G11` (clave `holter-g11`). En el cuidador:
`#modo VISUALIZACIÓN: histórico en pausa` y `#hist pausa: flujo N detenido en S`; la línea de estado dice
`histórico EN PAUSA` y `recibidos` deja de subir mientras `bloques` (el vivo) sigue. Abrir
`http://192.168.4.1` (ECG en vivo, como siempre) y `http://192.168.4.1/reporte.html` (Ctrl+F5): "histórico EN
PAUSA…", "Faltan N min de ECG que están en la portátil" y la barra con el hueco a medio rellenar.
**Captura de pantalla** de la barra.

**11.5 Continúa.** Desconectar el computador de la red (o apagar su WiFi). ~15 s después: `#modo RECOLECCIÓN:
histórico libre`, `#hist pido flujo 0 desde …` (desde la marca, no desde 0) y `PIDIENDO` hasta `al día`.
Reconectar y recargar el reporte: "ECG completo" y la barra sin hueco. **Captura.** Se puede repetir 11.4–11.5
varias veces en la misma recuperación (el simulador del PC lo hace 20 veces sin perder nada).

**11.6 Cierre: las dos tarjetas.** `m` en el cuidador (copiar todo). Apagar ambos, sacar las microSD y:
```
python tools/comparar_tarjetas.py <carpeta S000N de la portátil> <carpeta cuidador/S000N> --png comparacion.png
```
Debe terminar en `RESULTADO: OK`. La figura es la evidencia del informe (ECG de las dos tarjetas superpuesto).

**Si el cuidador se reinicia** (desaparece la red): copiar del monitor las ~40 líneas anteriores, incluido el
mensaje (`task_wdt…`, `abort()` o `Guru Meditation`) y el `Backtrace` decodificado.

**Opcional: cuánta RAM devuelve el WiFi.** `w` apaga el WiFi (forzado), otra `w` lo enciende, una tercera lo
deja normal; copiar las líneas `#mem`. Modo con botón: ver `CONTINUAR_V7_2.md` §10.2 (usa GPIO0 y GPIO2).

---

## Qué anotar (para el informe)

| Dato | Prueba |
|---|---|
| Tipo y tamaño de las tarjetas; peor latencia con f_sync | 1 |
| Costo del CRC32 en los dos nodos (µs por bloque) | 2, 3 |
| Heap libre del cuidador (y mínimo), con y sin la página abierta | 2, 4 |
| `atraso máx` del lazo: base, durante la medición, durante el histórico | 3, 5, 8 |
| kB/s del histórico con WiFi activo | 4, 8 |
| Tiempo en llenar el hueco de la demo; captura del gráfico | 6 |
| Tiempo para ponerse al día tras 10 min | 8 |
| Resultado de la comparación de tarjetas | 10 |
| Líneas `#mem` del arranque | 11.1 |
| kB/s del histórico; que en pausa no suba `recibidos` y el vivo siga | 11.3, 11.4 |
| Capturas de la barra de cobertura a medio rellenar y completa | 11.4, 11.5 |
| `RESULTADO` y figura de `comparar_tarjetas.py` | 11.6 |

## Si algo falla

| Síntoma | Revisar primero |
|---|---|
| Cuidador: "sin tarjeta" | VCC del módulo a 5 V, FAT32, CS en GPIO5 |
| `hora sin hora` | Abrir la página en el computador: el navegador le da la hora al cuidador |
| La página no carga mientras dice `PIDIENDO` | V11.8: debe salir `#modo VISUALIZACIÓN: histórico en pausa` al conectarse a la red; si no sale, `m` y copiar la salida. Mirar el heap de las líneas `#web` |
| `#web /api/ecg SIN MEMORIA` | Copiar la línea (trae heap y bloque mayor) y la salida de `m` |
| `#sd no se guardó el bloque: error de E/S` tras pasar a V11.7 | Probar con `-D SD_MAX_ARCHIVOS=5` (microSD como en V11.6) y avisar |
| `#sd rangos llenos en el flujo N` | Demasiados huecos en la sesión: `n` en la portátil para una sesión nueva |
| `#hist no se pedirá histórico` | El texto dice la causa (microSD del cuidador o firmware de la portátil) |
| `#hist pedido rechazado (sesión …)` en la portátil | La portátil está sin microSD (sesión ≥ 10000) o cambió de sesión |
| `histórico PIDIENDO` no termina | Línea `histórico …` de la portátil: `abandonados`, `retransmisiones`; `descartes` del cuidador |
| El gráfico del reporte no muestra nada | Que se haya hecho `uploadfs` (falta `acumulado.js`); consola del navegador |
