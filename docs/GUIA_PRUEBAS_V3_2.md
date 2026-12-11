# Holter v3 (QRS v2.2) — Guía de pruebas 2: detección de pulsos y transmisión

Proyecto II, IEE2913 (PUC), Grupo 11 · 29-09-2026 · Documento para el chat que guía las pruebas en vivo.

Continúa `docs/GUIA_PRUEBAS_DETECCION.md` (detección) y `docs/GUIA_PRUEBAS_LUNES.md` (todas las pruebas de
la placa). Recoge lo aprendido en la primera ronda de capturas (29-09) y reordena el trabajo:

1. **Fase 1: detección de pulsos** (QRS v2.2 con la placa real, sin divisor).
2. **Fase 2: transmisión** (BLE, flujo completo portátil → cuidador → página, y FC contra una referencia externa).
3. Si todo sale bien: el resto de las pruebas de `GUIA_PRUEBAS_LUNES.md` (§4 de este documento).

**Primer mensaje sugerido para el chat:**

> Adjunto `holter_v3_2026-09-29.zip` y `GUIA_PRUEBAS_V3_2.md`. Leamos la guía completa (§0) y partamos por
> la preparación (§1). Una prueba a la vez: antes de cada una dime qué buscamos y el protocolo, con los
> comandos en bloques separados. Yo te pego la salida y el gráfico (y la carpeta de la captura en zip).

---

## 0. Para el chat que lea esto

**Qué se prueba.** (1) Que la detección de latidos del QRS v2.2 funciona con la placa real en reposo,
con respiración honda, con movimiento y con un electrodo suelto, y con qué margen. (2) Que los datos
llegan bien por BLE al nodo cuidador y a la página, y que la FC que muestra la página coincide con una
referencia externa (ECG-4: ±2 lpm en reposo).

**Cómo trabajar:**

1. Una prueba a la vez. Antes de cada una: qué se busca, para qué requisito, y el protocolo exacto.
2. **Comandos en bloques separados**, uno por paso, para que Cris no se confunda. Los puertos COM
   cambian cuando se reconectan las placas: si un comando dice "port not found", correr `pio device list`.
3. Cris corre los comandos y pega la salida de `evaluar_deteccion.py`, el gráfico de etapas y, cuando
   hace falta, la carpeta de la captura **en zip, uno por captura** (las carpetas tienen los mismos
   nombres de archivo; sueltas, la segunda reemplaza a la primera).
4. Interpretar con los criterios de §2.2. **Toda conclusión se apoya en números.** Si algo no calza,
   mirar el gráfico en los tiempos que lista la herramienta antes de concluir, y **distinguir de
   quién es el error**: del detector, de la referencia (una heurística) o del estimador de FC.
5. Ser honesto con la incertidumbre: si un dato no alcanza para decidir, decirlo. Una captura no
   acota la cola de una distribución.
6. **No cambiar código de FC ni del reaprendizaje sin que se decida** (§5). Si hay que cambiar código:
   tests, regresión (§1.9) y compilación para ESP32 antes de pedir que se suba (§7). Si el entorno del
   chat no puede ejecutar algo (p. ej. PlatformIO), decirlo y pedir que Cris lo corra.

**Archivos:** `holter_v3_2026-09-29.zip` (código, capturas, herramientas), y en el conocimiento del
proyecto `contratos.h` y `ARQUITECTURA.md`. Novedades del zip respecto de `holter_v3.zip`: siete
capturas en `capturas/` (las dos de regresión originales y cinco de la primera ronda),
`tools/analisis/` (dos scripts, §8) y `#include <stdio.h>` en `test/test_qrs/test_qrs.cpp` (usaba `snprintf`
sin incluirlo; con MinGW puede fallar). **El firmware no cambió** (formato de datos 1, QRS v2.2).

**Datos fijos:** Windows, VSCode + PlatformIO, proyecto en `D:\u\semestre10\capstone\holter`.
Portátil en **COM4**; cuidador en **COM8** (era COM5; confirmar con `pio device list`). Velocidades:
`prueba_qrs` y `medicion` a 921600; `ble_*` y `prueba_*` a 115200.

**Seguridad (PWR-4).** Con electrodos puestos, **el notebook desenchufado del cargador**: el USB une la
placa al PC y, con el PC en la red, queda un camino a tierra a través de la persona.

**Herramienta de evaluación = heurística.** Su referencia sirve en señal limpia. En movimiento, con la
calidad en aprendiendo/saturación/ruido/desconectado, o cuando el detector aprende, **manda el gráfico**.

---

## 1. Preparación

Cada paso por separado.

**1.1 Puertos**
```
pio device list
```
Debe verse el portátil (COM4) y el cuidador (COM8). Si falta uno: cable de datos (no solo de carga),
otro puerto USB sin hub. Si dudas cuál es cuál, desconecta una placa y vuelve a listar.

**1.2 Dependencias de Python**
```
pip install pyserial numpy matplotlib
```

**1.3 Tests nativos** (10 suites; el número exacto de tests puede variar: anotarlo)
```
pio test -e native
```

**1.4 Compilar los entornos que se usan**
```
pio run -e prueba_qrs -e prueba_portatil -e prueba_cuidador
```
Si algo falla, anotar el error completo. Referencia de tamaños: `prueba_qrs` ~267 KiB flash / ~23 KiB RAM;
`prueba_portatil` ~602 / ~44; `prueba_cuidador` ~1108 / ~77.

**1.5 Versiones instaladas** (anotar: `framework-arduinoespressif32` debería ser 2.0.17, NimBLE 2.x)
```
pio pkg list -e prueba_cuidador
```

**1.6 Compilar el arnés** (una línea; el arnés reinyecta el crudo con la cadena completa, incluida la calidad)
```
g++ -std=c++17 -O2 -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas -Ilib/contratos tools/arnes/arnes.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp lib/alarmas/alarmas.cpp -o arnes.exe
```

**1.7 Subir el banco de detección al portátil**
```
pio run -e prueba_qrs -t upload --upload-port COM4
```
Cerrar antes cualquier monitor serie o Teleplot: el puerto admite un solo programa.

**1.8 Comprobar el circuito ANTES de las capturas largas (2 minutos)**

Con los electrodos puestos y el notebook desenchufado:
```
python tools\guardar_qrs.py --puerto COM4 --carpeta capturas\chequeo_01 --segundos 10
python tools\evaluar_deteccion.py capturas\chequeo_01
```
Mirar solo la sección 1 (Amplitud): línea base ≈ **1650 mV** y máx/mín distintos entre sí. Si no:
ver §3.5 (señal plana). Evita gastar 40 s por captura con el circuito mal conectado.

**1.9 Regresión: las capturas de referencia**

Correr el arnés y el evaluador sobre cada una. Todo lo que dice "Se = P+ = 100 %" se mide en los
**segundos válidos** (los que están a ≥ 2 s de uno no válido).
```
.\arnes.exe capturas\divisor_01
python tools\evaluar_deteccion.py capturas\divisor_01
```
Repetir con cada nombre de la tabla. Valores esperados (arnés, cadena completa):

| Captura | Latidos (arnés) | Decisiones | Se / P+ (s válidos) | Recorte máx. | Razón THR1/QRS | Notas |
|---|---|---|---|---|---|---|
| `divisor_01` | 52 | 52 qrs, 0 artefactos | 100 % / 100 % (VP 45, 34 s) | 4 | 0,253 | Divisor a tierra: base 816 mV |
| `reposo_01` | 28 | 9 artefactos (movimiento) | 100 % / 100 % (VP 19, 16 s) | 71 (movimiento) | 0,268 | 8 s de movimiento |
| `sin_divisor_02` | 43 | 43 qrs, 0 artefactos | 100 % / 100 % (VP 39, 34 s) | 5 | 0,252 | Placa = arnés |
| `respiracion_02` | 46 | 0 artefactos | 100 % / 100 % (VP 41, 34 s) | 5 | 0,262 | 7,5 resp/min; FC 64–88 lpm |
| `movimiento_02` | 52 | 0 artefactos | 100 % / 100 % (VP 47, 34 s) | 5 | 0,253 | **Sin movimiento efectivo** |
| `movimiento_03` | 47 (placa 54) | 3 art. de forma, 2 de saturación | 100 % / 100 % (VP 28, 20 s); todo el registro 73 % / 97,9 % | 13 (movimiento) | 0,257 | Ver §5.2 |
| `electrodo_suelto_02` | 32 (placa 35) | 0 artefactos | 100 % / 100 % (VP 19, 16 s); todo el registro 81,6 % / 96,9 % | 2075 (electrodo) | 0,190 | Alarma de electrodo 16–28 s |

Regla: tras **cualquier cambio de código**, los latidos del arnés deben reproducirse exactos en las
siete. Placa vs PC: el banco `prueba_qrs` **no tiene** el módulo de calidad y el arnés sí, así que solo
deben diferir donde la calidad reaprende (`movimiento_03`, `electrodo_suelto_02`).

---

## 2. Fase 1: detección de pulsos

### 2.1 Flujo de cada captura

Cada paso por separado. `NOMBRE` = nombre de la captura (§2.3). Si la carpeta ya existe, usar el
siguiente número (`_03`, `_04`…) o agregar `--sobrescribir` a la grabación.

**A. Grabar** (con la persona en la posición del protocolo)
```
python tools\guardar_qrs.py --puerto COM4 --carpeta capturas\NOMBRE --segundos 40
```
Al terminar, `info.txt` debería decir `muestras perdidas: 0` (una sola en 40 s no afecta) y `latidos`
cercano a FC × 40/60.

**B. Graficar las etapas.** El backend gráfico de Python en este PC no abre ventanas, así que se guarda la imagen:
```
python tools\graficar_etapas.py capturas\NOMBRE --guardar capturas\NOMBRE\etapas.png
```
Para ampliar un tramo: agregar `--desde 14 --hasta 30`.

**C. Arnés**
```
.\arnes.exe capturas\NOMBRE
```

**D. Evaluar**
```
python tools\evaluar_deteccion.py capturas\NOMBRE
```

**E. Resumen ampliado** (rachas por borde, placa vs PC, línea de tiempo, FN/FP con la clase de calidad)
```
python tools\analisis\resumen_captura.py capturas\NOMBRE
```

**F. Comprimir** para subirla al chat
```
Compress-Archive -Path capturas\NOMBRE -DestinationPath NOMBRE.zip
```

**Qué pegar al chat:** la salida completa de D (y E si el chat la pide), el gráfico de B y el zip de F.
Después de una prueba con `prueba_portatil`, hay que volver a subir `prueba_qrs` (§1.7).

### 2.2 Criterios para interpretar

| Sección / aviso | Bien | Revisar |
|---|---|---|
| 1. Amplitud | Máx < 2450 mV, mín > 150 mV, base ≈ 1650 mV | "supera 2450 mV": zona no lineal (ver §5.5). "Base lejos de 1650": divisor a tierra |
| 2. Recorte | Rachas ≤ 5 **ligadas a un latido** | 6–7 ligadas: cerca del umbral (8). ≥ 8 ligadas a un latido limpio: se descarta un latido real |
| 3. Referencia | FC creíble | Si no calza con el pulso real, mirar el gráfico |
| 4. Se / P+ (s válidos) | ≥ 97 % | "Todo el registro" es solo informativo: incluye arranque, movimiento y reaprendizaje |
| 5. Razón THR1/QRS | 0,15–0,40 | < 0,05 umbrales colapsados; > 0,6 riesgo de perder latidos pequeños |
| 6. Decisiones | Artefactos solo en movimiento | Artefactos por saturación en segundos válidos |
| 6. RR | Sin RR ≈ 2× ni ≈ ½ de la mediana | La herramienta compara con la mediana **de todo el registro**: si la FC cambia mucho, marca RR normales |

**Lecciones de la primera ronda (no son errores nuevos):**

- **Ligadas vs no ligadas.** Lo que acota el umbral de saturación (8 muestras = 32 ms) es el largo de
  las rachas **ligadas a un latido** (R a ±60 ms). Las rachas del movimiento o de un transitorio de
  reconexión no cuentan para eso. En `reposo_01` las rachas de 23–71 son movimiento aunque un R caiga
  dentro: no usarlas para acotar la punta de R. `resumen_captura.py` las separa.
- **Hueco del umbral.** Máximo ligado visto: **6** (`movimiento_03`, 19,84 s); mínimo sostenido de
  movimiento: **9** (`reposo_01` y `movimiento_03`). El 8 cae en el hueco 6–9, con holgura justa por
  ambos lados. Los tests aceptan de 6 a 9.
- **"Se = 100 %" esconde la recuperación.** Se mide en segundos válidos. En `movimiento_03` el arnés
  pierde 7 latidos reales tras el movimiento y en `electrodo_suelto_02` 3 (§5.2).
- **Placa vs PC.** Idénticos si la calidad nunca actúa. Si difieren, los latidos "solo placa" suelen
  coincidir con la referencia: son reales, perdidos por el reaprendizaje de la cadena completa.
- **Arranque.** Se pierden 2–3 latidos en los primeros 2 s (aprendizaje). Depende de la fase del
  latido al empezar. Costo aceptado.
- **Reposo tranquilo vs respiración honda.** Con arritmia sinusal los RR van de 616 a 1020 ms
  (FC instantánea 59–97 lpm). Ver §5.1.
- **Ondas T** como candidatos "ruido" a ~400–470 ms del R: correcto.

### 2.3 Capturas

**Ya hechas (primera ronda, en el zip):** `sin_divisor_02` (reposo 40 s), `respiracion_02`,
`movimiento_02` (no hubo movimiento efectivo), `movimiento_03`, `electrodo_suelto_02`.

**A repetir en esta ronda (mismos protocolos; números nuevos, p. ej. `sin_divisor_03`):**

| Captura | Protocolo (40 s) | Qué responde |
|---|---|---|
| `sin_divisor_03` | Quieto, sin hablar | **Clave:** ¿el recorte ligado a un latido sigue ≤ 5? (umbral de 8 sin divisor) |
| `respiracion_03` | Quieto; respirar lento y hondo (≈4 s inhalando, 4 s exhalando), sin mover tronco ni brazos | Deriva de la base, modulación de amplitud, error de la FC con arritmia sinusal |
| `movimiento_04` | Quieto 10 s; **10 s de movimiento brusco** (levantar y bajar ambos brazos sobre la cabeza y girar el tronco rápido, sujetando la placa); quieto 20 s | Artefactos y saturación en el movimiento; largo de las rachas no ligadas; recuperación |
| `electrodo_suelto_03` | Quieto ~10 s; soltar un electrodo ~10 s; reponerlo; quieto ~20 s | Alarma de electrodo (~5 s), recuperación del detector |

Notas: en `movimiento_02` la persona se movió demasiado suave (calidad válida todo el tiempo, 0
artefactos): el movimiento debe verse en el gráfico entre los 10 y 20 s. Con el equipo puesto, sujetar
la placa evita que los cables tiren de los electrodos. Anotar la **derivación** usada.

**Pendientes de la primera ronda (no se hicieron):**

| Captura | Protocolo | Qué responde |
|---|---|---|
| `derivacion_02` | 40 s quieto con los electrodos en **otra derivación** (si la actual es II, pasar a I; y al revés) | El R cambia de amplitud: ¿baja el recorte? Es la variante de hardware más barata |
| `caminar_01` | Marchar sentado moviendo los brazos al ritmo, sujetando la placa (~30 s); caminar con el equipo es incómodo | Falsos positivos en movimiento rítmico; umbrales de artefacto (0,90 y 3×) |
| Divisor referido a REFOUT | Ver §5.5 | Solución de hardware para la PCB |

### 2.4 Decisiones que deben salir de la fase 1

| # | Pregunta | Estado (primera ronda) |
|---|---|---|
| 1 | ¿El umbral de 8 muestras se mantiene sin divisor? | **Sí**, con holgura justa (hueco 6–9). No es robusto con una sola posición de electrodos |
| 2 | ¿Qué variante de hardware se adopta? | **Pendiente** (§5.5) |
| 3 | ¿Ajustar los umbrales de artefacto (0,90 y 3×)? | No: 5 artefactos, todos en el movimiento, ninguno en los tramos quietos |

---

## 3. Fase 2: transmisión

Empezar solo si la fase 1 salió bien (o al menos la detección funciona). A y B no dependen entre sí.

### 3.1 A. Throughput BLE — el mayor riesgo del proyecto (MON-3, MON-5)

Portátil transmite, cuidador recibe. Estado al 29-09: **sin medir** (supuesto ~30 kB/s), salvo que Cris
diga que ya lo midió.
```
pio run -e ble_tx -t upload --upload-port COM4
```
```
pio run -e ble_rx -t upload --upload-port COM8
```
```
python tools\medir.py --puerto COM8 --baudios 115200 --carpeta mediciones\ble_1m --segundos 60
```
Repetir con `ble_5m`, `ble_10m` y `ble_pared` (cambiando la distancia y el nombre de la carpeta).
**Coexistencia con WiFi:** subir `ble_rx_wifi` al cuidador, conectar el celular a `Holter-Cuidador` con
clave **`holter1234`** (la de `ble_rx_wifi`; la del flujo completo es otra) y medir `ble_1m_wifi`.

Qué pegar: el `resumen.txt` y las primeras líneas `#` del receptor.

| Observación | Interpretación / acción |
|---|---|
| `#conectado mtu=247` | Correcto |
| `mtu=23` | La negociación falló: el throughput será > 10× menor. Revisar `setMTU` antes de seguir |
| `crc_mal` > 0 | Error de reensamblado o corrupción: investigar (no debería ocurrir) |
| `perdidos` > 0 a 1 m | Anormal; a 10 m o con pared, anotar como alcance |
| **≥ 30 kB/s** | Descarga de 24 h viable (~28 min/día); solo ajustes de enlace |
| **10–30 kB/s** | Ajustes + compresión Rice (2,0:1 medido en `reposo_01`) + descarga selectiva |
| **< 10 kB/s** | Considerar WiFi para el histórico (BLE solo para vivo y alarmas) |
| Con WiFi | El vivo necesita ~0,6 kB/s; cualquier valor muy superior basta |

Cálculo útil para el informe: tiempo para ponerse al día tras una desconexión D, con throughput T y
producción r ≈ 0,59 kB/s: t = r·D / (T − r). Descarga de un día: 51 MB / T.

### 3.2 B. Flujo completo: portátil → cuidador → página

**Subida (cada paso por separado).** La página (`data/`) se sube una vez o cuando cambie:
```
pio run -e prueba_cuidador -t uploadfs --upload-port COM8
```
```
pio run -e prueba_cuidador -t upload --upload-port COM8
```
```
pio run -e prueba_portatil -t upload --upload-port COM4
```
```
pio device monitor -p COM4 -b 115200
```
Celular o notebook a la red `Holter-Cuidador`, clave **`holter-g11`**, y abrir `http://192.168.4.1`.
Si dice "sin internet", mantener la conexión.

**Opcional, primero con ECG sintético** (aísla BLE y página de los electrodos): en `platformio.ini`, bajo
`[env:prueba_portatil]`, quitar el `;` de `-D PRUEBA_SINTETICA`, subir el portátil y abrir la página:
debe verse una traza estable, **FC ≈ 72 lpm** y "Señal válida". Luego **volver a poner el `;`** y subir
de nuevo el portátil antes de conectar electrodos. (En una sesión del 28-09 este camino funcionó: FC ≈ 72,
hora correcta, 0 bloques perdidos, 0 con error; resumen de esa sesión, no verificado por este chat.)

**Con electrodos:**

| Paso | Esperado |
|---|---|
| Abrir la página | Traza, FC ≈ pulso real, "Señal válida", hora = hora del celular |
| Soltar un electrodo ~10 s | "Electrodo desconectado"; a los ~5 s: estado **ALARMA**, aviso rojo "(sin confirmar)", LED **parpadea** |
| "Confirmar" | "(confirmada)", LED **fijo**; monitor: `confirmada la alarma N` |
| Reconectar el electrodo | "Calibrando detector" → válida; ~5–8 s después la alarma "finalizada", LED apagado |
| Recargar la página | Las alarmas siguen en la lista (historial del cuidador) |
| Reporte de la sesión + CSV | Duración, cobertura, FC, calidad, tendencia, alarmas; CSV por minuto |
| Alejarse y volver | "Buscando" y reconexión automática |

Mirar cómo se ve el gráfico del reporte en el celular (lo único que el PC no pudo probar) y sacar capturas.
Qué pegar: 10–15 líneas del monitor del portátil (`[N s] ... | FC ... | calidad ...`) y lo que no calce.

| Observación | Interpretación / acción |
|---|---|
| "descartes cola" > 0 | La cola hacia `t_comms` se llenó: el BLE no da abasto o se atasca |
| "descartes ble" > 0 | Notificaciones que no salieron tras ~200 ms de reintentos |
| "perdidos" o "con error" > 0 en la página | Pérdidas en el enlace o en el reensamblado |
| Hora incorrecta | Revisar que la página envió `{"op":"hora"}` y que el cuidador lo reenvió |
| Página sin datos pero BLE conectado | Revisar el WebSocket (`/ws`) y la consola del navegador |
| Alarma de electrodo tarda ≫ 5 s | Revisar la clase de calidad y la persistencia |

**Referencias de comportamiento (medidas con `electrodo_suelto_02`):** alarma de electrodo a los ~5 s de
perder el electrodo (16 s con LO desde 11,9 s), desactivada a los 28 s (≈ 8 s tras reponerlo: 3 s de
calidad + 5 s de histéresis). Enlace sano en la prueba del 29-09: 789 bloques, 0 perdidos, 0 con error, 0,56 kB/s.
Tiempos de recuperación tras reponer un electrodo: primer latido +2,2 s, calidad válida +4,8 s, latidos
continuos +6,0 s, primera FC válida +8,8 s.

### 3.3 FC de la página contra una referencia externa (ECG-4: ±2 lpm en reposo)

Necesita una referencia: oxímetro de dedo, reloj con sensor o pulso radial contado durante 60 s.
Con arritmia sinusal la FC instantánea varía mucho, así que **comparar siempre promedios sobre la
misma ventana**, nunca una lectura suelta.

1. Quieto, respiración normal, sin hablar; esperar ~30 s con la señal en "válida".
2. Anotar la FC de la página **cada 10 s durante 60 s** (6 lecturas) y calcular el promedio; al mismo
   tiempo, contar el pulso (o anotar el promedio de la referencia) en esos mismos 60 s.
3. Repetir con respiración lenta y honda (donde el estimador falla más).

| Ventana | Condición | FC página (cada 10 s) | Promedio página | Referencia (60 s) | Diferencia |
|---|---|---|---|---|---|
| 1 | Reposo, respiración normal | | | | |
| 2 | Respiración lenta y honda | | | | |

**Esta prueba mide el estimador tal como está (`FC_TOLERANCIA = 0,20`)**, con el problema de §5.1.
Sirve de línea base "antes del cambio"; repetirla después del cambio da el "después" para el informe.
Esperable: reposo normal cerca de ±2 lpm; respiración honda, desviaciones de hasta ~9 lpm.

### 3.4 Interpretación de la FC de la página

La página muestra la FC por ventana de 10 s (promedio de los RR válidos), no la mediana de RR. Para
comparar con el arnés: `60 / media(RR)`. La mediana de RR da 1–2 lpm menos (p. ej. 66,5 vs 68,4 lpm en
`sin_divisor_02`); no es un error de detección.

### 3.5 Señal plana o "Señal saturada" sin electrodo suelto

Ya ocurrió dos veces (28-09 y 29-09): GPIO34 leyendo un valor constante (~142 mV) o la página con
"Señal saturada", traza plana y FC "--", **sin** "electrodo desconectado". Hipótesis más probable
(no confirmada): **conexión intermitente entre el OUTPUT del AD8232 y GPIO34, o su GND** (el
multímetro mostró que la salida del AD8232 sí fluctuaba). Volver a descargar el código no debería
arreglarlo: el código no toca el cableado.

1. Reasentar o cambiar el jumper OUTPUT → GPIO34 y el GND común. Mover suavemente el extremo de GPIO34
   con la página abierta: si la traza reacciona, es contacto intermitente.
2. Multímetro DC, contra el GND de la ESP32: OUTPUT del AD8232 debe dar ~1,6 V con variaciones, y el pin
   GPIO34 **lo mismo**. Si OUTPUT da ~1,6 V y el pin ~0 V, hay un corte en el cable o el contacto.
3. Comprobar 3,3 V, GND, SDN a 3,3 V, LO+ a GPIO4 y LO− a GPIO16; el cable de derivaciones bien insertado.
4. Si no hay multímetro: `chequeo` de §1.8 (10 s) y leer la sección 1 del evaluador:

| Lo que se ve | Significa |
|---|---|
| Todo ≈ 142 mV | 0 V en el ADC: sin salida (alimentación, SDN, OUTPUT suelto) |
| Todo ≈ 3124 mV | Salida pegada arriba |
| ≈ 1650 mV casi plano | El AD8232 funciona pero no ve señal: electrodos, cable o contacto |
| Ruido fuerte sin QRS | Contacto malo o interferencia |

La señal saturada de esta forma mantiene la alarma de calidad activa (persistencia de 15 s). Para el informe:
los cables sueltos en protoboard son un riesgo de fiabilidad; refuerza pasar el circuito a la PCB (COM-1).

---

## 4. Después: el resto de las pruebas

Si las fases 1 y 2 salen bien, seguir con `docs/GUIA_PRUEBAS_LUNES.md`: **C** tiempos de cómputo y memoria
(240 y 80 MHz), **E** deriva del reloj (15 min desatendida) y **F** consumo (recordar que es a 5 V del
USB). La **D** (capturas de señal) es la fase 1 de este documento. Actualizar los puertos (COM8).

---

## 5. Hallazgos pendientes de decisión (primera ronda)

Están también en `docs/TEMAS_PENDIENTES.md` §12. Cada uno indica la herramienta para reproducirlo.

### 5.1 La FC reportada se desvía hasta ~9 lpm con arritmia sinusal (ECG-4)

`fc_calcular` descarta todo RR a más de `FC_TOLERANCIA = 0,20` de la mediana de la ventana de 10 s.
Con arritmia sinusal, los RR **reales** se desvían de la mediana de su ventana hasta **0,39**
(`divisor_01`), 0,24 (`sin_divisor_02`), 0,32 (`respiracion_02`) y 0,44 (`movimiento_02`). Al rechazar
RR reales, la mediana cambia entre ventanas y la FC salta (saltos de 65 a 79 lpm en un segundo). No es
del detector (Se = P+ = 100 %) ni de la referencia: es del estimador.

Porcentaje de segundos con |error| > 2 lpm (máx |error| en lpm), contra la media simple de los RR
de la misma ventana, con latidos reales (`python tools\analisis\fc_tolerancia.py CAPTURAS...`):

| Tolerancia | `divisor_01` | `sin_divisor_02` | `respiracion_02` | `movimiento_02` |
|---|---|---|---|---|
| **0,20 (actual)** | 50 % (9,4) | 3 % (2,7) | 91 % (9,6) | 35 % (9,6) |
| 0,30 | 14 % (7,2) | 0 % | 11 % (4,7) | 26 % (7,8) |
| 0,35 | 3 % (4,4) | 0 % | 0 % | 24 % (5,3) |
| 0,40 | 0 % | 0 % | 0 % | 12 % (5,3) |
| 0,50 | 0 % | 0 % | 0 % | 0 % |

**Por qué no basta con subir la constante.** La regla existe para rechazar latidos perdidos (RR ≈ 2× la
mediana, desviación +1,0) y dobles detecciones (RR ≈ ½, desviación −0,5 respecto de la mediana; en una
fase de RR largo, solo ~−0,37). Las desviaciones de RR reales (hasta 0,44) y las de dobles detecciones
(0,37–0,50) **se solapan**. Con 0,50 ya no se rechazan las dobles. Prueba tosca con 8 % de perdidos y
6 % de dobles (una semilla, opción `--fallas`): 0,20 y 0,40 dan errores parecidos y 0,50 empeora (máx 13–21 lpm).
Una alternativa a evaluar: rechazar solo lo compatible con un latido perdido (RR ≥ ~1,6× la mediana) y
tratar las dobles con la suma de dos RR consecutivos ≈ RR mediano; validar con MIT-BIH (Se, P+), que sigue
pendiente. Las alarmas no cambian: FC alta (> 120) y baja (< 40) están lejos de estos valores.

**Decidir:** el criterio nuevo, y hacerlo **antes** de la comparación final con el oxímetro (§3.3).

### 5.2 Doble reaprendizaje tras una perturbación

En la cadena completa, tras un movimiento o una reconexión, la calidad reaprende dos veces: una al
recuperarse y otra porque la primera dejó umbrales malos.

- `movimiento_03`: saturación 18–21 s; aprendiendo 21–23 s con la señal aún oscilando (~750 mV pico a pico);
  SPKI baja a 7661 (lo normal ~24000) y NPKI sube a 4322, así que la razón NPKI/SPKI da **0,564 > 0,5** con
  la señal ya limpia y la calidad queda en "ruido" 23–26 s; tras 3 s limpios, segundo reaprendizaje 26–28 s.
  Resultado: 10 s sin calidad válida, **7 latidos reales perdidos**, FC inválida 2 s, RR de 2,8 y 2,5 s.
- `electrodo_suelto_02`: el reinicio por fin de LO y el reaprendizaje de la calidad se suman: 3 latidos
  reales perdidos (24,0 / 24,8 / 25,5 s) y RR de 2,9 s.
- **Sin falsas alarmas:** las fisiológicas quedan "desconocidas" con mala calidad, y la pausa se mide desde
  el último R **o el último segundo con calidad no válida**. En `electrodo_suelto_02` el máximo contado fue
  1,0 s contra un umbral de 3,4 s.

Opciones: conservar un piso de SPKI del aprendizaje anterior, esperar más segundos limpios antes de
reaprender, o no evaluar la razón de ruido mientras los umbrales convergen. **Decidir.**

### 5.3 FC "válida" obsoleta hasta 3 s

Tras perder los latidos, la FC se sigue reportando hasta que el último R tiene > 3 s (`electrodo_suelto_02`:
82, 78 y 77 lpm con la calidad ya en "desconectado"). Por diseño; decidir si el dashboard debe ocultarla.

### 5.4 IDs de evento y historial del cuidador

Según el resumen de una sesión anterior (28-09), los IDs de evento reinician en cada arranque y el
historial de alarmas del cuidador sobrevive en RAM, con riesgo de colisión. **No verificado aquí.**

### 5.5 Amplitud y variante de hardware

La punta del QRS supera el rango lineal del ADC: recorte superior en **todos** los latidos (3–5 muestras,
techo 3124 mV) e inferior de 1–2 muestras. El detector funciona (umbrales relativos, correlación), pero
el ECG crudo guardado tiene el QRS recortado, lo que afecta OFF-5 y cualquier medida de morfología.
Variantes (comparar cada una con `sin_divisor_02`, 40 s quieto):

| Variante | Qué cambia | Esperado |
|---|---|---|
| Otra derivación | La II da el R mayor; la I, uno menor | Menos recorte sin tocar el circuito |
| Divisor a tierra (`divisor_01`) | Escala señal **y** base (816 mV) | La S sigue tocando el piso |
| **Divisor referido a REFOUT** (k ≈ 0,3) | Escala la señal manteniendo la base en ~1,65 V | Sin recorte, margen a ambos lados |
| Menor ganancia en la 2.ª etapa del AD8232 | Igual, en el circuito | Solución para la PCB |

Cálculo de k: base en 1,65 V, rango lineal ~0,15–2,45 V (11 dB; **verificar** en la documentación de
Espressif) → margen hacia arriba 0,80 V y hacia abajo 1,50 V; manda el R. Con A_R ≈ 1,7 V (medido en
`divisor_01`: (1647 − 816)/0,49) se necesita k·A_R ≤ 0,80 → k ≤ 0,47; dejando ~0,3 V para la deriva,
**k ≈ 0,3**. Antes de armar el divisor a REFOUT, **verificar en la hoja de datos del AD8232** que REFOUT
soporta la corriente (resistencias de ~100 kΩ) y cuidar la impedancia que ve el ADC.

### 5.6 Otras observaciones

- **LO intermitente:** con un electrodo suelto, el LO está activo en 40–60 % de las muestras de cada segundo,
  nunca continuo. Funciona porque la calidad usa "alguna muestra del segundo"; tenerlo presente en la PCB.
- **Muestras perdidas en el banco:** 1 en 40 s en 2 de las 5 capturas de la primera ronda (`movimiento_02`,
  `electrodo_suelto_02`; las otras tres, 0); no afecta latidos. Si se repite, mirar el puerto serie a 921600.
- **Limitaciones de `evaluar_deteccion.py`:** su referencia no es confiable en movimiento ni cuando el
  detector aprende. En `electrodo_suelto_02` tomó por latidos los transitorios de 11,9 y 20,4 s, y no
  vio un latido real a 22,38 s (probable, por espaciado ~0,8 s con los vecinos; no verificado).

---

## 6. Tabla de resultados

**Primera ronda (29-09), detección** — completar la segunda ronda a la derecha:

| Captura | Recorte máx. ligado | Se | P+ | Razón THR1 | FC detector vs referencia | Observaciones |
|---|---|---|---|---|---|---|
| `divisor_01` | 4 | 100 % | 100 % | 0,253 | 82,3 vs 81,1 | base 816 mV |
| `reposo_01` | (movimiento) | 100 % | 100 % | 0,268 | 72,9 vs 71,1 | > 2450 mV |
| `sin_divisor_02` | 5 | 100 % | 100 % | 0,252 | 68,2 vs 66,7 | 43 qrs, 0 artefactos; base 1649 mV |
| `respiracion_02` | 5 | 100 % | 100 % | 0,262 | 76,2 vs 75,6 (oscila 64–88) | 46 qrs; 3 latidos perdidos al arrancar |
| `movimiento_02` | 5 | 100 % | 100 % | 0,253 | 88,4 vs 89,0 | Sin movimiento efectivo |
| `movimiento_03` | **6** (no ligadas: 9, 13) | 100 % (20 s) | 100 % (20 s) | 0,257 | 90,3 vs 95,5 | 7 latidos reales perdidos en la cadena completa |
| `electrodo_suelto_02` | 5 (electrodo: 2075) | 100 % (16 s) | 100 % (16 s) | 0,190 | 79,0 (sin ref. comparable) | Alarma de electrodo 16–28 s; 3 latidos perdidos |
| `sin_divisor_03` | | | | | | |
| `respiracion_03` | | | | | | |
| `movimiento_04` | | | | | | |
| `electrodo_suelto_03` | | | | | | |
| `derivacion_02` | | | | | | |
| `caminar_01` | | | | | | |
| Variante de hardware | | | | | | |
| En vivo: FC página vs referencia (§3.3) | — | — | — | — | | |

**Transmisión (segunda fase):**

| Requisito | Magnitud | Valor medido | Método | Criterio | ¿Cumple? |
|---|---|---|---|---|---|
| MON-3, MON-5 | Throughput BLE a 1 m / 5 m / 10 m / pared | | §3.1 | ≥ 30 kB/s | |
| MON-1, MON-3 | Throughput BLE con WiFi | | §3.1 | ≥ 0,6 kB/s | |
| MON-3 | MTU negociado | | §3.1 | 247 | |
| MON-1…4 | Flujo completo y reconexión | | §3.2 | sin pérdidas | |
| ALM-4, ALM-5 | Confirmación de ida y vuelta, LED | | §3.2 | EV_ACK_ALARMA recibido | |
| ALM-3 | Tiempo hasta la alarma de electrodo | | §3.2 | ~5 s | |
| ECG-4 | FC página vs referencia, reposo | | §3.3 | ±2 lpm | |
| ECG-4 | FC página vs referencia, respiración honda | | §3.3 | ±2 lpm | |

---

## 7. Si hay que cambiar código

- Tests: `pio test -e native` (el umbral de saturación tiene tests que lo acotan a 6–9 muestras: si los
  datos piden otro valor, cambiar también los tests y justificarlo con las capturas).
- Regresión: arnés + `evaluar_deteccion.py` sobre las siete capturas de §1.9 (latidos exactos).
- Compilación para ESP32 desde el chat: `bash tools/compilar_esp32/preparar.sh` (una vez) y
  `tools/compilar_esp32/construir.py` (ver el encabezado de `preparar.sh`). PlatformIO no está disponible en
  el entorno del chat; los tests de Unity y `pio run` los corre Cris en su PC.
- Entregar el cambio completo en el chat (Cris lo pega en VSCode) y guardar como captura de regresión la
  que motivó el cambio.
- Para el cambio de FC: `fc_tolerancia.py` reproduce el arnés con diferencia 0,00 lpm y permite probar
  criterios sin volver a correr el detector; actualizar también `lib/fc/fc.h`, `test_fc` y `ARQUITECTURA.md` §6.

---

## 8. Herramientas

| Herramienta | Para qué |
|---|---|
| `tools\guardar_qrs.py` | Graba lo que calcula la placa (banco `prueba_qrs`, 921600) |
| `tools\graficar_etapas.py` | Las 5 etapas; `--guardar` (imagen), `--desde/--hasta` (tramo) |
| `arnes.exe` | Reinyecta el crudo en el PC con la cadena completa (incluye la calidad); escribe `reinyeccion/` |
| `tools\evaluar_deteccion.py` | Resumen: amplitud, recorte, referencia heurística, Se/P+, umbrales, decisiones, FC, RR |
| `tools\analisis\resumen_captura.py` | Placa vs PC, rachas por borde (ligadas/no ligadas), línea de tiempo por segundo, FN/FP con la clase de calidad |
| `tools\analisis\fc_tolerancia.py` | Error de la FC según `FC_TOLERANCIA` (`--fallas` inyecta perdidos y dobles); valida contra el arnés; requiere g++ |
| `tools\medir.py` | Mediciones de BLE y de tiempos (`ble_tx`/`ble_rx`, `medicion`) |
| `Compress-Archive -Path capturas\X -DestinationPath X.zip` | Comprimir una captura para subirla |
