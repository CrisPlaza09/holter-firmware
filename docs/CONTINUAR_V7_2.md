# Holter G11 — Continuidad V7.2 → V8 (calibración de presión y lo que queda)

Proyecto II, IEE2913 (PUC), Grupo 11 · 13-11-2026 · Firmware: Cristóbal Plaza (Cris)

**17-11-2026 (V11.8): almacenamiento y envío por partes (§11).** En la placa, V11.7 mostró bien la página en
vivo pero se reiniciaba al abrir el reporte. Decisión del grupo: con alguien conectado al cuidador el histórico
queda en pausa; al desconectarse continúa desde donde quedó. El reporte del cuidador solo muestra la cobertura
que está en RAM (no lee la microSD); el ECG de las tarjetas y su comparación van en el PC
(`tools/comparar_tarjetas.py`). Probado en el PC; **falta la placa** (`GUIA_PRUEBAS_V11.md` §11).

**16-11-2026 (V11.7): cuidador por modos, versión preliminar (§10).** El histórico se pausa solo mientras un
navegador carga la página o el ECG guardado, va frenado con la página abierta y libre si no hay nadie
(`lib/modo_cuidador`; el WiFi no se apaga; con `-D MODO_CON_BOTON`, WiFi apagado hasta apretar BOOT). 17,4 kB
menos de RAM estática y la microSD montada con 3 archivos en vez de 5. Corrige las respuestas de `/api/ecg` y
`/api/cobertura` (leían memoria liberada). Probado en el PC; **falta la placa** (§10.8). La portátil no cambia.

**16-11-2026 (V11.4): primeras pruebas en placa del cuidador (§9).** El cuidador se quedaba sin RAM (reinicio
en bucle al conectarse a la portátil). Se quitó el WiFi cliente + NTP (la hora vuelve a ser la del navegador;
a futuro un módulo de reloj), se recortó la RAM y se frena el histórico con la página abierta. Red del
cuidador: **Holter-Cuidador-G11**, clave `holter-g11`.

**15-11-2026 (V11): histórico por BLE y reporte de lo acumulado, fases 2 y 3 (§8).** Al reconectarse, la
portátil envía lo que el cuidador no tiene (característica HIST, ventana de 64 con ACK tras el fsync del
cuidador, marcas de hueco); el reporte muestra el desglose de la microSD del cuidador y un ECG continuo
(microSD + vivo). Probado en el PC con un simulador de los dos nodos; **falta la placa** (§8.5, la demo).

**15-11-2026 (V10): comunicación y almacenamiento, fase 1 de 4 (§7).** El cuidador guarda en su microSD
todo lo que recibe (`lib/deposito`), toma la hora por WiFi/NTP (red de la casa en `/config.html`) y ambos
nodos miden el costo del CRC32 al arrancar. Falta la placa (§7.3) y las fases 2–4 (histórico, reporte, demo).

**Actualizado el 15-11-2026 (V9): estados y alarmas rediseñados (§6).** FSM del sistema nueva (`lib/estado`,
reemplaza a `lib/fsm_demo`), congelamiento del ECG, la batería y el vibrador durante la medición de presión,
única alarma de presión = caída rápida al inflar, presión alta/baja como aviso en la página, alarma de microSD
y `vivo_t` con fisiológicas y técnicas separadas. Probado en el PC; **falta la placa** (§6.6).

**15-11-2026 (V8.2): la presión objetivo es FIJA en 160 mmHg** (sin selector en el dashboard;
`OP_FIJAR_OBJETIVO_PRESION` queda obsoleto y la portátil lo ignora; sin comandos `6`/`8`).

**13-11-2026 (V8, tema 1 cerrado):** la calibración se revisó y se decidió **mantener
R_s = 0,50, R_d = 0,70 y k = −29 590 (HX_CAL_VERSION 1)**; §3 tiene el análisis corregido, la regla de
decisión y el protocolo para los pares que faltan. Herramientas nuevas: `tools/analizar_calibracion.py`
y `tools/extraer_curvas.py`. Siguiente tema: §5.2.

Se adjunta a un chat nuevo junto con `holter_v11_8.zip` (última versión del código; V8.1 = V7.2 + calibración cerrada; V8.2 = objetivo fijo en 160;
V9 = estados y alarmas, §6; V10 = microSD y NTP del cuidador, §7; V11 = histórico y reporte, §8). Complementa
`docs/CONTINUAR_V7.md` (estado general de V7, problema del HX711, temas pendientes de comunicación,
estados y microSD), que también está en el zip.

---

## Prompt sugerido para el chat nuevo

> Adjunto `holter_v11_6.zip`, `CONTINUAR_V7_2.md` y `CONTINUAR_V7.md`. Lee primero los dos documentos y
> después revisa el código que mencionan antes de proponer nada. Seguimos con el firmware del Holter
> (portátil + nodo cuidador). La presión objetivo es fija en 160 mmHg (V8.2); los estados y alarmas son los de
> V9 (§6, falta probarlos en la placa). La calibración está cerrada (§3: se mantienen R_s = 0,50, R_d = 0,70 y k;
> faltan los pares del protocolo de §3.4). Seguimos con los temas de la §5 desde el 2 (el 3 está hecho), **uno a la vez**.
> En cada tema: (1) revisa cómo está hoy, con referencias a archivos y funciones; (2) explica el
> problema y las alternativas con su justificación y espera que elija si la decisión no es obvia; (3) dame
> el código completo de lo que cambia, en módulos puros de `lib/` con tests nativos y `main` mínimo,
> verificado con los tests nativos, `tools/probar_pagina` y la compilación para la ESP32
> (`tools/compilar_esp32`); (4) dame la prueba en la placa y los comandos (portátil COM4, cuidador COM5).
> No cambies el mapa de pines ni el layout de `contratos.h` sin decírmelo. Marca como estimación todo
> número no verificado. Muestra las derivaciones paso a paso. Máximo una pregunta abierta por respuesta.
> Al final de cada tema entrega el zip actualizado y actualiza este documento.

---

## 1. Qué cambió en V7.1 y V7.2 (13-11-2026)

| Versión | Cambio | Dónde |
|---|---|---|
| V7.1 | Objetivo de inflado seleccionable 160 / 180 mmHg desde el dashboard (selector "Inflar hasta"; por serie `6` / `8`). `OP_FIJAR_OBJETIVO_PRESION` (valor en `ctrl_msg_t.desde_seq`); el cuidador recuerda el valor, se lo reenvía a la portátil en cada conexión y a cada navegador (`{"tipo":"objetivo","mmHg":…}`); con medición en curso se aplica al terminar | `contratos.h`, `src/portatil_v7`, `src/cuidador_v7`, `data/` |
| V7.1 | Sin límite de tiempo de inflado (antes 90 s); el tiempo total de la medición sube a 300 s | `fsm_presion_config_auto()` |
| V7.2 | **Objetivo por defecto 160 mmHg** (180 sigue disponible en el selector) | `fsm_presion_config_auto()`, cuidador, `data/index.html` |
| V7.2 | **Alarmas de presión reactivadas con umbrales nuevos**: alta si PAS ≥ 140 o PAD ≥ 90; baja si PAS ≤ 90 (antes 160/100 y 90, que con objetivo 160 nunca se alcanzaban). `-D SIN_ALARMAS_PRESION` las desactiva | `lib/alarmas` (`alarmas_config_defecto`) |
| V7.2 | **"Inflado insuficiente" del análisis activa presión alta** (valor −1): si la envolvente no baja sobre la PAM, la PAS está sobre el objetivo (≥ 160 > 140). Un aborto por caída de presión al inflar (motivo ≠ 0) no la activa | `alarmas_resultado_presion` |
| V7.2 | Razones R_s / R_d configurables al compilar: `-D OSC_R_S=… -D OSC_R_D=…` (por defecto 0,50 / 0,70) | `lib/osc/osc.cpp` |
| V7.2 | Herramienta `tools/calibrar_razones.cpp` y datos en `mediciones/calibracion/` | |
| V8.2 (15-11) | **Objetivo fijo en 160 mmHg**: se quitan el selector "Inflar hasta" de la página, el valor que guardaba el cuidador y su reenvío (CTRL y WebSocket), los comandos `6`/`8` y la cola del objetivo en la portátil. `OP_FIJAR_OBJETIVO_PRESION` se conserva en el enum (no se renumera) marcado obsoleto; la portátil lo ignora con un aviso por serie | `src/portatil_v7`, `src/cuidador_v7`, `data/`, `lib/contratos` (solo comentarios), `probar_inflado.js` |
| V9 (15-11) | **Estados y alarmas** (§6): `lib/estado` reemplaza a `lib/fsm_demo`; congelamiento durante la medición; alarmas de presión alta/baja → aviso en la página; alarmas nuevas de caída de presión y microSD; `vivo_t.fallas` = fisiológicas y `vivo_t.fallas_tecnicas` (ex `bomba_duty`) = técnicas; `EST_ALARMA` ya no se emite | `lib/estado`, `lib/alarmas`, `lib/cadena`, `lib/vibrador`, `lib/ui_alarma`, `lib/contratos` (significado, no layout), `src/portatil_v7`, `data/` |
| V8 (13-11) | Calibración revisada: se mantienen 0,50 / 0,70 y k. `tools/analizar_calibracion.py` (todo el análisis, R* por inversión del firmware, regla de decisión) y `tools/extraer_curvas.py` (log → `medicion_N.csv`). `referencia.csv` con columna `persona` (y `monitor2_*` opcional). Sin cambios de comportamiento en el firmware | `tools/`, `mediciones/calibracion/`, comentarios en `lib/osc` y `lib/medicion_pa` |

Verificado en el PC: 212 tests nativos, 137 verificaciones de la página, los tres programas compilan para la
ESP32 (core 2.0.17). **No probado en la placa todavía.** V8.1 (13-11): 212 tests nativos, las cinco
pruebas de la página (134 verificaciones) y los tres programas compilan; `analizar_calibracion.py
--verificar` reproduce la PAS/PAD de los cuatro logs a ±0,15 mmHg y `extraer_curvas.py` reproduce byte a byte
`medicion_1..4.csv`. V8.2 (15-11): 212 tests nativos, 132 verificaciones de la página, compila. V9 (15-11):
216 tests nativos, 142 verificaciones de la página, compilan V7 y V6 sin advertencias nuevas.

Los umbrales 140/90 y 90 son los habituales de presión alta en consulta y de hipotensión; **verificar
contra la guía que se cite en el informe** (p. ej. ESH 2023 o AHA/ACC 2017) antes de darlos por cerrados.

Entornos y comandos: los mismos de V7 (`portatil_v7`, `cuidador_v7`, `prueba_inflado_v7`). Los COM
cambian; verificar con `pio device list`.

```
pio run -e cuidador_v7 -t uploadfs --upload-port COM5
pio run -e cuidador_v7 -t upload --upload-port COM5
pio run -e portatil_v7 -t upload --upload-port COM4
pio device monitor -e portatil_v7 --port COM4        # 'c' activa la curva (líneas C, N) en logs/
```

---

## 2. Consecuencias del objetivo fijo en 160 mmHg

- La PAS se lee en el flanco alto de la envolvente: con 160 mmHg solo se pueden medir PAS de hasta
  ~140 (ESTIMACIÓN, V8: truncando las 3 curvas del 11-11 para simular objetivos menores, el análisis
  falla con un margen objetivo − PAS menor que ~13–18 mmHg y acierta con ≥ 18–22; regla práctica
  PAS máx ≈ objetivo − 20). Sobre eso el análisis devuelve "inflado insuficiente" (`osc` sin cruce de PAS), que en V7.2
  activa la alarma de presión alta. Desde V8.2 no hay forma de inflar más desde el dashboard: una PAS sobre
  ~140 queda siempre como "inflado insuficiente" + alarma de presión alta, sin valor numérico.
- Con la bomba en el brazo (~4,4 mmHg/s) el inflado a 160 tarda ~36 s, y el desinflado por el pitutito de
  160 a 30 mmHg tarda τ·ln(160/30) ≈ 47 s (τ ≈ 28 s).
- Descartado por ahora (V8.2): reintento automático a 180 tras "inflado insuficiente" (el objetivo es fijo).

---

## 3. Calibración de la presión: datos y análisis

### 3.1 Sensor (k)

k = −29 590 cuentas/mmHg (21-10-2026, con manómetro). Taras: −597 672 (21-10), −599 638 y −600 190
(11-11), −619 444 y −620 610 (13-11). El offset se movió ~20 000 cuentas (≈ 0,7 mmHg con la k vigente)
entre el 11 y el 13; la tara al encender lo absorbe. La ganancia no se puede verificar sin manómetro (el
Braun no muestra la PAM). Opciones: manómetro de agua en U con `kNN` de `prueba_inflado_v7`. Se aplica con
`-D HX_K_CUENTAS=… -D HX_CAL_VERSION=2`.

**Columna de agua (V8, opcional; decide si se cambia k).** 1 mmHg = 133,322 Pa; con agua a 20 °C
(ρ = 998,2 kg/m³) y g = 9,80665 m/s²: h = 133,322/(998,2 · 9,80665) = 0,01362 m = **13,6 mm por mmHg**. Una
manguera transparente en U de ~2 m colgada en vertical da hasta ~1,4 m de desnivel ≈ 100 mmHg. Conectar
con una T al circuito (con una trampa para que el agua no llegue al sensor), tara con todo abierto y luego
`k20`, `k40`, `k60`, `k80`, `k100`: en cada punto anotar el desnivel h (mm) y el promedio de las líneas
`K,crudo_medio,mmHg`. La k nueva es la pendiente por mínimos cuadrados de (crudo_medio − tara) contra
p = h/13,6. Error por leer h a ±2 mm: ±0,15 mmHg (0,15 % a 100 mmHg). Cambiar k solo si difiere > 1 %
de −29 590 (≈ 1,6 mmHg a 160).

### 3.2 Algoritmo (R_s, R_d) contra el monitor Braun

Datos en `mediciones/calibracion/`: curvas `medicion_1..5.csv` (`t_ms,crudo,mmHg`, extraídas de las líneas
`C,` de los logs), los logs del 13-11 y `referencia.csv`. Las mediciones 1–3 son del 11-11
(`mediciones/v7_braun_11-11/` tiene sus logs). Todas con bomba a fondo hasta 180 mmHg (objetivo de
entonces), mismo brazo, pares **secuenciales** (Holter y luego monitor).

| # | Fecha | Holter PAS/PAD (PAM) | Braun PAS/PAD | Dif. PAS | Dif. PAD | Pulso H / B | R_s* | R_d* | ¿Válida? |
|---|---|---|---|---|---|---|---|---|---|
| 1 | 11-11 | 120,1/75,5 (84,8) | 120/61 | +0,1 | +14,5 | 89 / 84 | 0,50 | 0,45 | sí |
| 2 | 11-11 | 121,9/70,5 (76,1) | 118/69 | +3,9 | +1,5 | 84 / 76 | 0,60 | 0,60 | sí |
| 3 | 11-11 | 117,5/60,2 (88,1) | 99/59 | +18,5 | +1,2 | 81 / 65 | 0,84 | 0,66 | sí |
| 4 | 13-11 | 117,4/75,1 (90,2) | 119/76 | −1,6 | −0,9 | 64 / 60 | 0,48 | 0,70 | sí (mejor par) |
| 5 | 13-11 | 96,2/70,0 (79,5) | 98/48 | −1,8 | +22,0 | 77 / 70 | 0,41 | 0,47 | **no**: el compañero apretó el brazo al llegar al objetivo (pico real de 249 mmHg) y la bomba se cortó en un "180" falso con el brazalete en ~137 |

Definición: R_s* = A_s(PAS_ref)/A_máx y R_d* = A_s(PAD_ref)/A_máx sobre la envolvente suavizada de
`lib/osc` (flanco alto y bajo de la PAM), interpolando entre latidos. `tools/calibrar_razones.cpp`
reproduce exactamente el resultado del firmware (mismo segmento, misma fs) y calcula R*.

Con los 4 pares válidos:

| Razones | PAS (Holter − Braun) | PAD (Holter − Braun) |
|---|---|---|
| Actuales 0,50 / 0,70 | +5,2 ± 9,1 mmHg | +4,1 ± 7,0 mmHg |
| Mediana de los otros 3, dejando uno fuera | +2,0 ± 12,3 mmHg | +0,2 ± 9,0 mmHg |

**Revisión V8 (13-11-2026).** Se reprodujeron todos los números de arriba con dos implementaciones
independientes (`calibrar_razones.cpp` sobre `lib/osc`, y `tools/oscilometria.py` con la fs del firmware:
coinciden a ±0,1 mmHg y reproducen la PAS/PAD de los logs). Correcciones:

1. **R* no siempre invertía el firmware.** `calibrar_razones` interpolaba A_s en la presión de referencia;
   el firmware busca el *primer* cruce de R·A_max caminando desde la PAM. Son lo mismo solo si la
   envolvente es monótona. En el par 4 hay una meseta (A_s/A_max = 0,70–0,71 entre 72 y 80 mmHg): con
   R_d* = 0,704 el firmware devuelve PAD 78,3, no 76. `analizar_calibracion.py` obtiene R* por bisección
   sobre P(R), que sí es monótona: R_d*(4) = 0,701 (con ninguna R se obtiene exactamente 76: el residuo
   es −0,7 mmHg). El impacto en la conclusión es nulo, pero el método queda correcto para los pares nuevos.
2. **La comparación "vigentes vs. validación cruzada" sí es justa, pero no es concluyente.** 0,50/0,70 no
   se ajustaron con estos datos (vienen de la literatura), así que su error también es fuera de muestra.
   Pero con n = 4 la DE se conoce muy mal: IC 95 % de la DE de PAS = 9,1 · [√(3/χ²₀,₉₇₅;₃), √(3/χ²₀,₀₂₅;₃)]
   = 9,1 · [√(3/9,35), √(3/0,216)] = 9,1 · [0,57, 3,73] = **5,2 a 34 mmHg**. 9,1 contra 12,3 no es una
   diferencia detectable (F = (12,3/9,1)² = 1,83 con 3 y 3 g.l., p unilateral = 0,32).
3. **El orden y la separación temporal de los pares 1–3 no se pueden verificar.** Los logs no tienen hora
   real (solo segundos desde el arranque: resultados del Holter a los 169, 400 y 640 s, cada ~4 min) y la
   hora del Braun (14:23, 14:27, 14:31) es anterior al nombre del log (14:38:45), probablemente porque el
   reloj del Braun no está en hora. Además los tres pares son de la misma sesión y no son independientes.

**Justificación de mantener 0,50 / 0,70, paso a paso.**

*(a) Las razones vigentes son compatibles con los datos.* Prueba t de una muestra sobre R*, n = 4, 3 g.l.,
t₀,₉₇₅;₃ = 3,182:

| | R* por par | media x̄ | DE s | EE = s/√4 | t = (x̄ − R₀)/EE | p | IC 95 % = x̄ ± 3,182·EE |
|---|---|---|---|---|---|---|---|
| R_s | 0,502 · 0,602 · 0,836 · 0,477 | 0,604 | 0,164 | 0,082 | (0,604 − 0,50)/0,082 = +1,27 | 0,29 | [0,34, 0,86] ∋ 0,50 |
| R_d | 0,451 · 0,597 · 0,661 · 0,701 | 0,603 | 0,110 | 0,055 | (0,603 − 0,70)/0,055 = −1,78 | 0,17 | [0,43, 0,78] ∋ 0,70 |

*(b) La dispersión de R* se explica por el ruido de la referencia.* Linealizando el firmware alrededor de
R*, P(R) ≈ P(R*) + S·(R − R*), con S = dP/dR (pendiente medida por par: S_s = −41 a −68, S_d = +29 a +143
mmHg por unidad de R). Si la referencia tiene un error ε_ref (cambio real de la presión entre las dos
mediciones + error del monitor), R* = R_verdadera + ε_ref/S, de modo que σ_R ≈ σ_ref/|S|. Con
σ_ref ≈ 9 mmHg (la DE observada del error de PAS, que ya incluye ese ruido) y |S_s| ≈ 45:
σ_R ≈ 9/45 = **0,20 (estimación)**, del orden de la DE observada de R_s* (0,16). No hay evidencia de que
la R verdadera difiera entre pares ni de 0,50.

*(c) Ajustar no mejora el error fuera de muestra.* Dejando un par fuera y usando la mediana de R* del resto:
PAS +1,9 ± 12,3, PAD +0,2 ± 9,0, contra +5,2 ± 9,1 y +4,1 ± 7,0 de las vigentes (ver 2: diferencia no
significativa en ningún sentido). El sesgo de PAS de las vigentes lo pone el par 3 (+18,5); la mediana del
error es +2,0 (PAS) y +1,4 (PAD).

*(d) El sensor (k).* Un error de ganancia g escala PAS y PAD por igual (PAS_H = g·P(R_s), PAD_H = g·P(R_d)):
con dos datos por par (PAS, PAD) y tres incógnitas (g, R_s, R_d) no es identificable contra el Braun.
Las taras se movieron ~23 000 cuentas (≈ 0,8 mmHg) entre el 21-10 y el 13-11, y eso es offset, que la tara
al encender absorbe. Se mantiene k = −29 590 con HX_CAL_VERSION 1 hasta medir contra una columna de agua
(§3.1).

**Para el informe** (salida de `analizar_calibracion.py`): 4 pares, 1 persona, 2 sesiones; Holter − Braun
PAS +5,2 ± 9,1 mmHg (límites de Bland-Altman −12,7 a +23,1), PAD +4,1 ± 7,0 (−9,7 a +17,8). Es una
comparación preliminar, no una validación: ISO 81060-2 pide 85 sujetos, media ≤ 5 y DE ≤ 8 mmHg. Pares
secuenciales: parte de la diferencia es variación real de la presión entre mediciones.

### 3.3 Curva de descarga y bomba

Pitutito: τ ≈ 28 s (tasa en el segmento analizado 2,1–3,0 mmHg/s según el brazo). Bomba a fondo en el
brazo: 180 mmHg en 41–57 s. En la medición 5 la presión quedó **4 s estancada en ~174 mmHg con la bomba
a fondo**: revisar que el bloqueo cierre bien y que no haya fugas.

### 3.4 Regla de decisión y protocolo para los pares que faltan

**Regla (fijada antes de tomar los datos, para no ajustar a posteriori).** Cambiar una razón solo si se
cumplen las tres: (a) ≥ 8 pares válidos de ≥ 2 personas; (b) el IC 95 % de la media de R* excluye la
razón vigente; (c) la validación cruzada dejando fuera una persona no empeora la DE del error. El valor
nuevo es la mediana de R* (robusta a un par malo como el 3). `analizar_calibracion.py` evalúa la regla.

**Cuántos pares (estimación).** Semi-ancho del IC 95 % de R = t₀,₉₇₅;ₙ₋₁ · σ_R/√n. Con σ_R = 0,16 (hoy)
y n = 10: 2,262 · 0,16/√10 = 0,11. Para ±0,05 harían falta 44 pares (R_s) y 21 (R_d). El protocolo
R-T-R promedia dos lecturas del monitor y mide su deriva; si eso baja σ_ref de ~9 a ~5 mmHg (estimación),
σ_R ≈ 5/45 = 0,11 y con n = 10 el semi-ancho es 2,262 · 0,11/√10 = **0,08**. Es decir: 8–10 pares
detectan un error de R de ~0,1 o más (≈ 4–7 mmHg en la PAS); no afinan a ±0,05.

**Protocolo (método secuencial en el mismo brazo, R-T-R, como el de ISO 81060-2).**

*Preparación (una vez por sesión)*
1. Portátil con `portatil_v7` (sin cambios), log del monitor de PlatformIO en `logs/`, tara con la
   manguera desconectada. Objetivo fijo **160** (V8.2): solo sirven voluntarios con PAS bajo ~140 en el
   Braun (sobre eso el Holter da "inflado insuficiente" y el par se excluye; ESTIMACIÓN, §2). Con PAS ≈ 120
   quedan ~30 mmHg de flanco alto sobre la PAS, suficiente para R_s*. Las curvas 1–4 se tomaron a 180:
   el segmento analizado empieza en ~172 en vez de ~153 mmHg, lo que no cambia la PAS cuando hay margen
   (verificado truncando las curvas, §2).
2. Un reloj común (el del celular) para anotar la hora de cada lectura; el del Braun no está en hora.
3. Planilla: copiar `referencia.csv` con las columnas `medicion, fecha, persona, holter_pas, holter_pad,
   holter_pam, holter_pulso, monitor_pas, monitor_pad, monitor_pulso, monitor2_pas, monitor2_pad,
   valida, nota` y agregar `hora_R1, hora_T, hora_R2` en `nota`.

*Por persona (3 personas × 3 pares = 9 pares, ~15–20 min por persona, ESTIMACIÓN)*
4. Sentada, espalda apoyada, pies en el suelo, brazo izquierdo apoyado a la altura del corazón, sin hablar
   ni moverse. **5 min de reposo** antes de la primera lectura. Mismo brazo para los dos equipos; el
   brazalete del Holter siempre el mismo y bien ajustado (2 dedos de holgura).
5. Secuencia **R1 → T1 → R2 → T2 → R3 → T3 → R4** (R = Braun, T = Holter), 60 s sin brazalete entre
   lecturas. Cada T se compara con el promedio de la R anterior y la siguiente
   (`monitor_* = R_i`, `monitor2_* = R_{i+1}`). Antes de cada T, `c` activo (líneas `C,` en el log).
6. Durante T **nadie toca el brazo** (en el par 5 un apretón cortó la bomba en un 180 falso). Anotar
   cualquier movimiento, tos o conversación.

*Exclusiones (decididas antes de medir)*
7. `valida = no` si: |R_i − R_{i+1}| > 10 mmHg en PAS u 8 en PAD (la presión cambió demasiado; umbrales
   propios, ESTIMACIÓN ≈ 2× la variación esperada entre lecturas); el Holter abortó o tuvo
   `inflado insuficiente`; hubo movimiento o contacto anotado; el pulso del Holter difiere > 15 lpm del
   promedio del Braun. Nunca excluir por el valor de la diferencia Holter − referencia.

*Después*
8. `python tools/extraer_curvas.py <log> mediciones/calibracion --desde 6` → `medicion_6.csv`, … y el
   resultado del Holter de cada una (copiar a la planilla).
9. `python tools/analizar_calibracion.py mediciones/calibracion --verificar` → tabla por par, acuerdo,
   prueba t, validación cruzada por persona y la regla de decisión. Si la regla dice cambiar:
   `-D OSC_R_S=… -D OSC_R_D=…` en `portatil_v7` y actualizar el comentario de `osc_config_defecto()`.

---

## 4. Problema abierto del HX711 (resumen; detalle en `CONTINUAR_V7.md` §2)

Con la bomba encendida el HX711 se reinicia: una lectura con crudo ≈ 0, ~1 s sin datos, y vuelve. El
firmware lo tolera (pausa de la bomba, aborto a los 3 s). Falta el arreglo de hardware: medir con el
osciloscopio el VCC del módulo HX711 (CH1, disparo en flanco de bajada ~3,0 V) y DT/GPIO33 (CH2); si cae
VCC, desacoplar (10–100 µF + 100 nF junto al módulo) o regulador propio; si salta la masa, separar la masa
de la bomba.

---

## 5. Lo que queda (V8), en este orden

1. ~~**Cerrar la calibración** (§3)~~ — **HECHO (V8, 13-11-2026)**: se mantienen 0,50 / 0,70 y k (§3.2);
   faltan los pares del protocolo de §3.4 y, si se quiere, la columna de agua (§3.1).
2. **Confirmar el objetivo y la sobrepresión con 2–3 lecturas seguidas** (~0,2 s) y **límite físico de
   cambio por lectura** en `lib/medicion_pa` (hoy: salto > 15 mmHg se descarta, pero la 4.ª lectura seguida
   se acepta). Motivo: en la medición 5 un apretón del brazo cortó la bomba en un 180 falso y llegó a
   1 mmHg del límite de sobrepresión. Propuesta: aceptar si |p − p_ref| ≤ v_máx·(t − t_ref) + m, con
   v_máx ≈ 10 mmHg/s (bomba ~4,4; pitutito ≤ 6,4) y m ≈ 4 mmHg (pulso), y re-anclar solo tras ~6 lecturas
   coherentes (±3 mmHg); en la purga rápida se permite cualquier bajada.
3. ~~**Estados** (`CONTINUAR_V7.md` §5.2)~~ — **HECHO en V9 (15-11-2026)**, §6; falta la prueba en la placa (§6.6).
4. ~~**CRC32 vs. BLE** (§5.3)~~ — decidido en V10: se mantiene (§7.1).
5. **microSD**: la del cuidador hecha en V10 (§7); la portátil la prueba el usuario (fase 0).
6. ~~**Histórico y reanudación de la comunicación** (§5.5)~~ — hecho en V11 (§8); falta la placa.

Otros: batería real (el pin del divisor estaba puenteado a 3,3 V en las pruebas); CPU a 80 MHz; cambio
pendiente en `lib/fc` (`FC_TOLERANCIA`).

---

## 6. Estados y alarmas (V9, 15-11-2026)

Decisiones del grupo (15-11): (1) mientras se mide la presión, la bomba y las válvulas meten interferencia,
así que se **congelan** el análisis del ECG, la batería y el vibrador; (2) la única alarma de presión es la
**caída rápida al inflar** (aborta la medición); presión alta y baja se **informan en la página**, no son
alarmas; (3) los problemas del HX711 siguen **solo por serie**, operando como en V7; (4) **no hay alarma de
comunicación**: la portátil trabaja casi siempre desconectada, guardando en su microSD, y envía al
reconectarse (§5.5); (5) el apagado seguro por batería queda **solo diseñado** (§6.5).

### 6.1 FSM del sistema (`lib/estado`)

```
REPOSO ──(tara lista, o 10 s)──► ADQ_ECG ──(empieza una medición)──► MED_PRESION
(arranque)                          ▲                                    │ p < 30 o aborto
                                    │                                    ▼
                                    └────(p < 5 mmHg o 30 s)──── DESCARGA_BRAZALETE
```

El modo sale de `vivo_t.fase_presion`: ninguna → monitoreo (`EST_ADQ_ECG`); inflando, desinflando o
analizando → `EST_MED_PRESION`; purgando → `EST_DESCARGA_BRAZALETE`. `EST_FALLA` y `EST_APAGADO_SEGURO`
siguen sin uso. **`EST_ALARMA` ya no se emite**: el aviso (vibrador, OLED, dashboard) sale de las alarmas
activas (`estado_aviso()`: apagado / parpadeo si hay alguna sin confirmar / fijo si todas confirmadas), así
que una alarma ya no tapa una medición en curso. Las transiciones se registran como `EV_TRANSICION_FSM`
(no urgentes) y por serie (`#estado: … -> …`).

### 6.2 Congelamiento durante la medición (`lib/cadena`)

Ventana: desde que la fase deja de ser ninguna hasta 2 s después de que vuelve (fin de la purga; 2 s =
ESTIMACIÓN para el transitorio de las válvulas y los filtros). Dentro de la ventana:

| Qué | Comportamiento |
|---|---|
| ECG crudo | se sigue guardando y enviando; bloques marcados con `CAL_PRESION` (0x20) |
| Detector QRS y FC | no se alimentan; FC inválida (página: "--"); calidad del segundo = `CALIDAD_PAUSA_PRESION` (5) |
| Al salir | `qrs_reiniciar` + `fc_iniciar` (como al reconectar un electrodo): unos segundos aprendiendo |
| Alarmas de ECG y batería | condición desconocida: no se activan ni se apagan; la pausa toma como referencia el fin de la ventana |
| Batería | no se promedia (`bateria_agregar(…, congelar)`) |
| Vibrador | callado siempre (sin la excepción de V5–V8 para prioridad alta) |
| FC del `EV_PRESION` | pulso oscilométrico (la FC del ECG es inválida) |

Costo (ESTIMACIÓN): ~90 s por medición ≈ 10 % del tiempo con una medición cada 15 min; el crudo queda.

### 6.3 Alarmas

| Clase | Alarma | Prioridad | Se activa | En la ventana | `vivo_t` |
|---|---|---|---|---|---|
| fisiológica | Pausa | alta | > 3 s sin R (1 s) | congelada | `fallas` 0x01 |
| fisiológica | FC alta | media | FC > 120 (3 s) | congelada | `fallas` 0x02 |
| fisiológica | FC baja | media | FC < 40 (3 s) | congelada | `fallas` 0x04 |
| técnica | Electrodo | media | LO+/LO− (5 s) | congelada | `fallas_tecnicas` 0x01 |
| técnica | Calidad | baja | ruido o saturación (15 s) | congelada | `fallas_tecnicas` 0x02 |
| técnica | Batería baja | media | < 7,0 V (5 s) | congelada | `fallas_tecnicas` 0x04 |
| técnica | **Caída de presión** (nueva) | media | aborto por caída > 20 mmHg bajo el máximo al inflar | se activa igual | `fallas_tecnicas` 0x08 |
| técnica | **microSD** (nueva) | media | sin tarjeta, o errores nuevos de escritura (5 s) | sigue | `fallas_tecnicas` 0x10 |
| técnica | Batería crítica | alta | reservada (apagado seguro, §6.5) | — | `fallas_tecnicas` 0x20 |

La caída de presión es un hecho puntual: queda activa durante la descarga y **30 s más fuera de la ventana**
(para que el vibrador alcance a avisar), luego se apaga sola; confirmarla la silencia antes. Ojo: **sin
microSD** (como en las pruebas de V7) la alarma de microSD queda activa desde el arranque y vibra hasta que se
confirme; `-D SIN_SD` la quita junto con la tarjeta.

Presión alta (PAS ≥ 140 o PAD ≥ 90; o "inflado insuficiente" del análisis = PAS sobre ~140) y baja
(PAS ≤ 90): **aviso en la página** (`#pa-aviso` y marca en el historial), no vibra ni enciende la OLED.

### 6.4 Contrato (`contratos.h`): sin cambio de layout, cambian significados

`vivo_t.fallas` = fisiológicas (`VIVO_FIS_*`); `vivo_t.bomba_duty` → `vivo_t.fallas_tecnicas`
(`VIVO_TEC_*`); `EST_ALARMA` obsoleto; nuevos `AL_CAIDA_PRESION` (12), `AL_ALMACENAMIENTO` (13),
`AL_BATERIA_CRITICA` (14, reservado), `CALIDAD_PAUSA_PRESION` (5), `CAL_PRESION` (0x20).
`FORMATO_VERSION` sigue en 1. **Portátil, cuidador y `data/` se actualizan juntos** (una página vieja leería
el byte 18 como duty de la bomba).

### 6.5 Apagado seguro por batería (solo diseño, no implementado)

Disparo: promedio de batería **sin carga** (fuera de la ventana de §6.2) < v_crítico durante 30 s;
v_crítico ≈ 6,4 V = 3,2 V/celda en 2S (ESTIMACIÓN: verificar con la curva de descarga real). Antes, con
batería baja (7,0 V), rechazar mediciones de presión nuevas (la bomba es la carga mayor). Secuencia:
abortar y purgar hasta p < 5 mmHg → `EV_ALARMA` batería crítica (alta) → `logger_cerrar` (f_sync) →
indicación BLE si hay enlace → mensaje en la OLED → solenoides sin energía (NA: abiertas) →
`EST_APAGADO_SEGURO` → deep sleep (sale con reinicio o cargador). Bit reservado: `VIVO_TEC_BATERIA_CRITICA`.

### 6.6 Prueba en la placa (pendiente)

```
pio device list
pio run -e cuidador_v7 -t uploadfs --upload-port COM5
pio run -e cuidador_v7 -t upload --upload-port COM5
pio run -e portatil_v7 -t upload --upload-port COM4
pio device monitor -e portatil_v7 --port COM4
```

1. **Arranque**: `#presión: tara …` y luego `#estado: arranque -> monitoreo`; la página dice "monitoreo".
   Sin HX711: a los 10 s, `#estado: sin tara del HX711 a los 10 s; empieza el monitoreo igual`.
2. **Congelamiento**: con electrodos y brazalete, "Medir presión". Serie: `#estado: monitoreo -> medicion de
   presion (ECG, batería y vibrador en pausa)`; las líneas `[N s]` muestran `FC (inválida) 0.0 | calidad pausa
   (presion)`. Página: "medición de presión" → "descarga del brazalete" → "monitoreo"; calidad "En pausa:
   midiendo presión" y FC "--". La FC vuelve ~9 s después de la purga (medido en el PC con la cadena real y ECG
   sintético a 72 lpm: 2 s de guarda + 2 s de aprendizaje del QRS + 4 RR; en la placa puede variar). No debe aparecer ninguna alarma de ECG por la medición.
3. **Vibrador callado**: soltar un electrodo hasta que vibre (alarma de electrodo, 5 s), sin confirmar,
   reconectarlo y medir enseguida: no vibra durante toda la medición y la descarga, y no aparece ningún
   "termina" ni "ACTIVA" de electrodo mientras dura.
4. **Caída de presión**: durante el inflado, aflojar un instante la manguera (caída > 20 mmHg). Serie:
   `#ABORTO … motivo=inflado_insuficiente` y `alarma … CAIDA PA ACTIVA`. Página: alarma técnica "Caída de
   presión al inflar". Vibra al terminar la descarga (+2 s) durante ~30 s, o hasta confirmar.
5. **microSD**: sin tarjeta, a los ~5 s alarma técnica "Falla de la microSD" (confirmarla la silencia); con
   tarjeta FAT32, sin alarma.
6. **HX711**: los huecos siguen como en V7 (`#aviso presión: …`, pausa de la bomba), sin alarmas.
7. **Medir el costo**: `m` antes y después de una medición: `atraso máx` del lazo no debe empeorar respecto
   de V8.2.

## 7. Comunicación y almacenamiento (V10, 15-11-2026) — fase 1 de 4

### 7.1 Decisiones
- **CRC32 del bloque: se mantiene.** El enlace BLE ya protege cada paquete (CRC de 24 bits y
  retransmisión hasta acuse), así que *para el enlace* es redundante; pero el CRC32 cubre lo que
  BLE no ve: la microSD de ambos nodos, el reensamblado de fragmentos y la cadena completa
  portátil → SD → BLE → SD del cuidador → página. Costo: la placa lo mide al arrancar (línea `#crc32`).
- **Las notificaciones BLE no tienen acuse de aplicación** → el cuidador lleva su propia marca de
  avance por (sesión, flujo): M = mayor seq tal que [base, M] ⊆ recibidos ∪ ausentes. Fase 1 ya la
  calcula y la guarda; fase 2 la usa para pedir el histórico.
- **Hora:** el cuidador está siempre enchufado y con WiFi (supuesto confirmado) → NTP (UTC). La
  portátil recibe OP_SET_HORA al conectarse y cada hora. Bloques con hora relativa se re-fechan en
  el cuidador con `lib/cronologia` (mismo arranque si el salto de seq ≤ 60; ver 7.3).
- **Apagado seguro por batería:** solo diseñado (umbral v_crítico ≈ 6,4 V, **estimación**), no implementado.
- Sin cambios en el mapa de pines de la portátil ni en `contratos.h`.

### 7.2 Qué hay en V10
| Pieza | Qué hace |
|---|---|
| `lib/intervalos` | Conjunto de intervalos cerrados disjuntos (máx. 64); nunca afirma tener lo que no tiene (si se llena, rechaza y cuenta). |
| `lib/deposito` | microSD del cuidador: mismo formato de carpetas/casillas que `lib/almacen`, escritura por seq en cualquier orden, rangos `recibidos`/`ausentes` persistentes en `RANGOS_A/B.BIN` alternados con CRC32. |
| `lib/cronologia` | Arma épocas de hora (CORREGIDA / ESTIMADA / SIN_HORA) a partir de t0 de los bloques y eventos EV_SYNC_RTC. |
| `src/cuidador_v7/main.cpp` | microSD (SCK 18, MISO 19, MOSI 23, CS 5; **VCC del módulo a 5 V**), tarea `t_deposito` (cola de 24 bloques, fsync cada 2 s), WIFI_AP_STA + NTP, `/api/red` GET/POST (credenciales en NVS), `/api/deposito`, JSON de enlace con `sd`, `guardados`, `errores_sd`, `ntp`, medición del CRC32. |
| `src/portatil_v7/main.cpp` | Solo agrega la medición del CRC32 al arrancar. |
| `data/config.html`, `config.js` | Página para escribir la red WiFi de la casa y ver hora y microSD. |
| Pruebas | `test_intervalos` (5), `test_deposito` (7), `test_cronologia` (6), `probar_config.js` (9). Total nativo 234/234. |

Compilación (`compilar_v7.sh`): portátil 713,5 KiB flash / 107,3 KiB RAM estática; cuidador
1165,9 KiB / 96,4 KiB (de 1920 KiB, `min_spiffs`).

### 7.3 Prueba en placa (cuidador, COM5)
```
pio device list
pio run -e cuidador_v7 -t uploadfs --upload-port COM5
pio run -e cuidador_v7 -t upload   --upload-port COM5
pio device monitor -p COM5 -b 115200
```
1. Sin tarjeta: debe decir `#sd sin tarjeta … solo en vivo` y funcionar como V9.
2. Con tarjeta FAT32: `#sd tarjeta de N MB: depósito listo en /sd/cuidador`.
3. Conectarse a "Holter-Cuidador", abrir `http://192.168.4.1/config.html`, escribir la red de la
   casa. Esperar `#hora NTP: …`. La página puede cortarse unos segundos (el AP cambia de canal).
4. Encender la portátil (COM4). En el monitor del cuidador: `guardados` debe crecer igual que
   `bloques` (ECG ≈ 1 bloque/s) y `errores 0, descartes 0`.
5. Anotar la línea `#crc32` de ambos nodos y los kB/s con WiFi cliente activo (antes 33 kB/s sin WiFi).
6. Apagar el cuidador 15 s y volver a encender: `#sd N sesiones guardadas`; el hueco **aún no se
   rellena** (fase 2). Sacar la tarjeta y revisar la carpeta con `revisar_sesion.py` (mismo formato).

### 7.4 Lo que sigue
- **Fase 2:** protocolo del histórico (OP_PEDIR_DESDE por flujo con la marca M+1, característica
  HIST nueva, ventana de ~32 bloques con `ack_msg_t` tras el fsync, CAL_HUECO para lo que la
  portátil ya no tiene, prioridad del vivo) + simulador en PC de los dos nodos con cortes.
- **Fase 3:** reporte con desglose (tiempos de ECG y presión, cobertura) y gráfico continuo histórico + vivo.
- **Fase 4:** demo 30 s + 15 s apagado + reconexión, y prueba de ~10 min sin conexión.
- Fase 0 (lunes, usuario): almacenamiento de la portátil.

## 8. Histórico y reporte de lo acumulado (V11, 15-11-2026) — fases 2 y 3

### 8.1 Protocolo (contratos.h: agregados, sin cambio de layout)
- **Nueva característica `HIST`** (notify, `UUID_CAR_HIST`), fragmentada igual que DATOS. Va aparte para
  que el histórico no llegue a la página en vivo y para que sus fragmentos no se mezclen con los del vivo.
- **`OP_PEDIR_DESDE`**: `desde_seq` = primer seq; `t_ms` bits 0–31 = hasta (exclusivo) o `PEDIDO_ABIERTO`
  ("hasta donde empezó el vivo de esta conexión"); bits 32–47 = sesión (la portátil ignora otra sesión).
- **ACK** (`ack_msg_t`, ya existía): `hasta_seq` = mayor m con [desde, m] en la microSD del cuidador
  **después del fsync**. La portátil se salta lo confirmado aunque no lo haya enviado (lo tenía del vivo).
- **Marca de hueco** (por HIST): bloque con `n_items = 0` y `CAL_HUECO`; los seq [seq, t0_ms] no existen en
  la portátil (casillas en cero por reinicio o tarjeta ausente). El cuidador los marca como ausentes.

```
cuidador                                        portátil (t_logger + lib/hist_emisor)
   │ conecta, ve el 1.er bloque en vivo (sesión)      │
   │── OP_PEDIR_DESDE(flujo, M+1, ABIERTO, S) ───────►│ lee la microSD (almacen_leer)
   │◄──────────── HIST: bloques / marcas ─────────────│ hasta 64 sin confirmar
   │ guarda (lib/deposito), fsync cada 0,5 s          │
   │── ACK(flujo, marca) ────────────────────────────►│ avanza la ventana; sin ACK en 2 s repite
   │ cada 10 s: huecos bajo el mayor seq → pedido     │ (vivo perdido); sin ningún ACK en 15 s abandona
   │   cerrado [1.er hueco, último hueco]             │
```

### 8.2 Piezas
| Pieza | Qué hace |
|---|---|
| `lib/hist_emisor` | Portátil: pedidos por flujo, ventana deslizante de 64 seq, retransmisión a los 2 s sin avance, abandono a los 15 s sin ACK, marcas de hueco (hasta 256 seq por marca), turnos entre flujos. |
| `lib/logger` | t_logger atiende los avisos de t_comms (pedido, ACK, primer vivo, desconexión), lee con `almacen_leer` y deja hasta 4 bloques en una cola para t_comms. |
| `src/portatil_v7` | Característica HIST; t_comms envía el histórico solo cuando no hay vivo esperando; línea `histórico …` en el estado por serie. |
| `lib/sincro` | Cuidador: pedido abierto desde la marca al conectar, ACK cada 0,5 s (se repite cada 2 s aunque no suba), fin del pedido tras 12 s sin actividad, huecos cada 10 s, deja de pedir tras 3 pedidos sin respuesta. |
| `src/cuidador_v7` | Suscripción a HIST (si la portátil la tiene), t_deposito dueño del depósito y de sincro (fsync 0,5 s mientras pide), mutex con el servidor web, `/api/cobertura`, `/api/ecg`. JSON de enlace con `hist` y `pidiendo`. |
| `lib/informe` | Desglose para el reporte: rangos por flujo, tiempo de ECG (1 s por bloque) y de presión (Σ n_items/fs), mediciones y alarmas, tramos de ECG con hora real / corregida / estimada / sin hora (`lib/cronologia`, con bisección del momento en que la portátil recibió la hora). |
| `data/acumulado.js` | Reporte: estado del histórico, tabla por flujo, barra de cobertura, tramos y **ECG continuo** que junta microSD (verde) y vivo (oscuro) por seq; los huecos se rellenan solos al llegar el histórico. |

### 8.3 Simulador de los dos nodos (`test/test_hist_sim`, `almacen` y `deposito` reales)
Enlace de 33 kB/s (medido en V7.2 sin WiFi) con prioridad del vivo; cuidador con fsync/ACK cada 0,5 s.

| Escenario | Resultado en el PC |
|---|---|
| Demo: 30 s conectado, cuidador apagado 15 s, reconexión | 86/86 ECG iguales bloque a bloque, 0 faltan; 0–44 continuo a los 0,3 s de reconectar (aquí coincidió un f_sync de la portátil por un bloque de eventos; en el peor caso espera su f_sync: ≤ 10 s) |
| Portátil reiniciada sin conexión | 60 seq marcados como ausentes con 3 marcas, 0 faltan |
| 10 min sin conexión | al día en **10,8 s** (31,7 kB/s útiles), 0 retransmisiones |
| Vivo que pierde 1 de cada 7 bloques | todo lo de más de ~25 s atrás recuperado; el resto en la revisión siguiente |
| Portátil que no responde (sin microSD) | el cuidador deja de pedir tras 3 intentos por flujo |

**Estimaciones a verificar en la placa:** el ancho de banda con el WiFi cliente del cuidador activo
(coexistencia BLE/WiFi en la misma radio; antes 33 kB/s sin WiFi); el intervalo de conexión que pide el
cuidador es 15–30 ms (`setConnectionParams(12, 24, …)`), y si el histórico va lento se puede bajar a 7,5 ms
(6, 6); el fsync de 0,5 s en la microSD del cuidador (si tarda > ~0,6 s la cola de 20 (V11.1; era 40) se llena: contador
`descartes`, y la portátil retransmite).

### 8.4 Total verificado en el PC (15-11-2026)
249 tests nativos (nuevos: `test_hist_emisor` 7, `test_hist_sim` 5, `test_informe` 3), todas las pruebas
de la página (nueva: `probar_acumulado.js`, 11), los tres programas compilan: portátil 716,9 KiB /
109,0 KiB RAM estática, cuidador 1174,5 KiB / 105,1 KiB.

### 8.5 Prueba en la placa y demo (fase 4)
```
pio device list
pio run -e cuidador_v7 -t uploadfs --upload-port COM5     # páginas nuevas (acumulado.js)
pio run -e cuidador_v7 -t upload   --upload-port COM5
pio run -e portatil_v7 -t upload   --upload-port COM4
pio device monitor -p COM5 -b 115200                       # y otra terminal con COM4
```
Requisitos: **las dos placas con microSD** (FAT32) y la portátil y el cuidador con V11 (un cuidador V11 con
portátil V10 dice `#hist no se pedirá histórico (… firmware anterior a V10)`).

1. **Primera conexión.** Cuidador: `#hist pido flujo 0 desde 0 hasta el vivo (sesión N)` (y flujos 1–3).
   Portátil: `#hist pedido flujo 0 desde 0 hasta el vivo` y la línea `histórico ENVIANDO | enviados …`.
   Si la portátil llevaba tiempo grabando, el cuidador muestra `histórico PIDIENDO` y los kB/s suben.
2. **Demo 30 + 15.** Con todo conectado, abrir `reporte.html`; esperar ~30 s; **apagar el cuidador**
   (desenchufar) 15 s; volver a enchufar y reabrir la página. En la sección "ECG continuo" deben verse los
   ~45 s anteriores (verde, de la microSD) y lo nuevo en vivo (oscuro) a continuación; el hueco de los 15 s
   se rellena solo en ≤ ~10 s (lo que la portátil aún no sincronizaba). "últimos N seguidos" debe crecer sin
   cortes. En la tabla, ECG: faltan 0.
3. **Desconexión larga.** Alejar la portátil (o apagar el cuidador) ~10 min. Al volver: anotar cuánto tarda
   en pasar de `PIDIENDO` a `al día` (en el PC: ~11 s a 33 kB/s) y los kB/s del cuidador.
4. **Reinicio de la portátil desconectada.** Apagar el cuidador, reiniciar la portátil (botón EN), esperar
   20 s, encender el cuidador: debe salir `#hist la portátil no tiene ECG a–b (hueco)` con b − a + 1 = 60 y
   la tabla mostrar 60 en "No existen en la portátil".
5. **Comparar las tarjetas.** Sacar las dos microSD: `python tools/revisar_sesion.py <carpeta>` en
   `S000N` de la portátil y en `cuidador/S000N`: los mismos rangos de seq válidos. En el cuidador, las
   casillas que nunca recibió pueden salir como "inválidas" en vez de "en cero" (FatFs no garantiza el
   contenido de lo que se salta al escribir por posición; el cuidador no las lee porque no están en sus rangos).
6. Revisar en la portátil que `atraso máx` del lazo (`m`) no empeore mientras se envía el histórico.

## 9. Primeras pruebas en placa del cuidador y V11.1–V11.4 (16-11-2026)

### 9.1 Lo que pasó
| Versión | Síntoma en la placa | Causa | Arreglo |
|---|---|---|---|
| V11 | Reinicio en bucle: `assert failed: npl_freertos_mutex_pend … (mu->handle)` | RAM agotada al iniciar NimBLE (se iniciaba al final del `setup`) | V11.1: NimBLE primero; `#mem` por etapa |
| V11.1 | Arranca con 20 kB libres; al encontrar la portátil, `abort()` en `operator new` dentro de `NimBLERemoteService::characteristicDiscCB` | Sin RAM para descubrir el servicio | V11.2: WiFi solo AP sin red guardada, archivos del depósito sin buffer de stdio, colas más chicas |
| V11.2 | Conecta y recibe histórico (~19 kB/s promedio, heap estable ~24 kB), pero `#sd … rangos llenos` en bucle y la página no carga | La sesión S0001 acumulaba decenas de reinicios (huecos de 60) → más de 64 tramos; radio ocupada por el histórico | V11.3: 128 tramos, sin bucle al llenarse, resumen en vivo de 4 h |
| V11.4 | (decisión del grupo) | WiFi + BLE compiten por RAM y radio | Sin WiFi cliente ni NTP; red `Holter-Cuidador-G11`; freno del histórico con la página abierta |

Medido (16-11): CRC32 = **62,9 µs por bloque de 532 B** a 240 MHz en el cuidador (0,019 % de un núcleo a 3
bloques/s; se mantiene). Heap del cuidador V11.2: 165 092 al arrancar → 145 520 tras BLE → 105 032 tras microSD
→ 51 672 tras WiFi (solo AP) → 31 548 listo; ~24 kB conectado y recibiendo. Histórico 8–60 kB/s, `descartes`
~11 % de lo recibido (la cola a la microSD se llena; la portátil reenvía, no se pierde nada).

### 9.2 Decisiones
- **Hora:** del navegador del computador por ahora; **a futuro un módulo de reloj (p. ej. DS3231 por I2C,
  pines 21/22 libres en el cuidador)**. Revierte la decisión de octubre (hora de internet vía el cuidador):
  dejarlo como cambio de diseño en el informe.
- El punto de acceso WiFi del cuidador se mantiene (sin él no hay dashboard).
- Freno: con un WebSocket abierto o un pedido HTTP en los últimos 15 s, `sincro.ack_paso_max = 5` (el ACK sube
  a lo más 5 seq por flujo cada 0,5 s ≈ 10 bloques/s por flujo; al reconectar sale primero la ventana de 64).
  En el simulador: 2 min de atraso se recuperan en ~5 s, con ≤ ~10,6 kB/s tras el arranque.

### 9.3 Pendiente de estas pruebas
- Empezar una **sesión nueva en la portátil** (`n`) y repetir la guía (`GUIA_PRUEBAS_V11.md`, actualizada).
- Huecos de DET 10800–11723 en S0001 (empieza justo en el archivo `DET00003.BIN`): revisar con
  `revisar_sesion.py` si el ECG tiene el mismo hueco (¿tarjeta ausente o problema al crear el archivo?).
- Bajar `descartes` (cola a la microSD) cuando haya RAM: con el reloj en vez del WiFi cliente sobra algo.

### 9.4 V11.5 (16-11-2026): demo sin cargar al cuidador
Decisión: mostrar el histórico de la forma más barata. **En vivo**, el reporte solo consulta la cobertura
(`/api/cobertura`, cada 5 s): la barra muestra el hueco de la demo y cómo se rellena. **El ECG guardado** se
pide solo con el cuidador al día (al terminar de recuperar, al abrir la página o con el botón "Cargar ECG").
**Para el informe**, `tools/comparar_tarjetas.py` compara las dos microSD bloque a bloque (ECG y DETECTOR) y
dibuja el ECG de las dos una sobre otra con los huecos sombreados (probado con tarjetas generadas por
`lib/almacen` y `lib/deposito`: 88/90 idénticos y los 2 faltantes detectados). Firmware sin cambios
respecto de V11.4; cambian `data/` (subir con `uploadfs`) y `tools/`.

### 9.5 V11.6 (16-11-2026): "PIDIENDO" que no terminaba y página que no cargaba
- **Bug de `lib/sincro`:** el pedido abierto se daba por terminado cuando su marca dejaba de subir, pero los
  bloques en vivo la seguían subiendo: el cuidador quedaba en `histórico PIDIENDO` para siempre (fsync cada
  0,5 s, y el reporte nunca cargaba el ECG guardado). Ahora termina al llegar al primer bloque en vivo de la
  conexión. El simulador verifica que vuelve a "al día" (la verificación falla con la lógica anterior).
- **Página:** en la placa llegaron pedidos HTTP pero el WebSocket nunca se abrió (`navegadores 0`, `sin hora`),
  con 16–26 kB libres. Se sirve comprimida (`data/*.gz`, 39 → 13 kB la página principal; los genera
  `tools/comprimir_pagina.py`, que PlatformIO corre solo antes de compilar o de `uploadfs` del cuidador) y con
  caché de 10 min. Cada pedido imprime `#web <archivo> (heap …, bloque mayor …)` para ver cuál falla.

## 10. Cuidador por modos, versión preliminar (V11.7, 16-11-2026)

Parte de `PROMPT_CUIDADOR_MODOS.md` (el "nivel 2": WiFi apagado en RECOLECCIÓN y un botón para entrar a
VISUALIZACIÓN). Al revisar el código salió un diseño distinto, que es el que queda por defecto; el del botón
está implementado y se activa con una opción de compilación. **Nada de esto se ha probado en la placa**: lo
verificado es el PC (tests nativos, pruebas de la página y compilación para la ESP32).

### 10.1 Por qué no el nivel 2 tal como estaba

El problema tiene dos partes (§9): radio y RAM. El nivel 2 resuelve la radio, pero no le da RAM a la página:

1. La página se carga en VISUALIZACIÓN.
2. En VISUALIZACIÓN el WiFi está encendido (si no, no hay página) y la microSD montada (el reporte la lee).
3. Lo único "apagado" es el histórico, y pausarlo no libera RAM: su cola (`cola_dep`) y la tarea ya están reservadas.
4. Entonces la RAM libre al cargar la página es la misma con o sin modos: ~24–31 kB (medido en V11.2).

Apagar el WiFi en RECOLECCIÓN le da RAM a RECOLECCIÓN, que ya funcionaba con ~24 kB (V11.2: "conecta y recibe
histórico, heap estable"). A cambio: sin página ni alarmas en el dashboard por defecto (ALM-4), un botón, y
encender el WiFi en caliente con el heap ya fragmentado (riesgo sin medir).

**Lo que sí le da RAM a la página es ocupar menos siempre** (10.3), y la radio se puede repartir sin apagar
nada ni apretar nada (10.2).

### 10.2 Diseño: reparto automático de la radio

`lib/modo_cuidador` (módulo puro) decide el modo y qué hace el histórico; el `main` obedece.

| Situación (política automática, por defecto) | Modo | Histórico |
|---|---|---|
| Nadie asociado a la red del cuidador ni con la página abierta | RECOLECCIÓN | libre |
| Un equipo asociado, la página abierta (WebSocket) o un pedido HTTP en los últimos 15 s | VISUALIZACIÓN | frenado (V11.4: ~10 bloques/s por flujo) |
| Pedido pesado en los últimos 5 s (archivo de la página o `/api/ecg`), o un equipo recién asociado | VISUALIZACIÓN | **en pausa** |

- El WiFi no se apaga: la página y las alarmas en el dashboard quedan como en V11.6 (decisión abierta 3: no hay nada que justificar).
- La pausa dura lo que dura la carga. Con la página abierta el histórico avanza frenado, así el reporte ve
  rellenarse los huecos sin salir de la página (con una pausa fija mientras haya navegador, el hueco de la
  demo no se rellenaría nunca mientras alguien mira).
- `/api/cobertura` (cada 5 s) y los mensajes del WebSocket son livianos: mantienen el freno, no pausan.
- Sin cambio de hardware ni del mapa de pines.

**Política con botón** (`-D MODO_CON_BOTON`, el nivel 2 original): WiFi apagado en RECOLECCIÓN; BOOT (GPIO0)
entra y sale; histórico en pausa en VISUALIZACIÓN; vuelve sola a los 10 min sin nadie conectado, con tope de
30 min aunque haya navegador; LED en GPIO2. **Toca el mapa de pines del cuidador (GPIO0 entrada, GPIO2 salida):
confirmarlo antes de usarla.**

### 10.3 RAM recuperada

| Qué | Antes | Ahora | Ganancia |
|---|---|---|---|
| Temporal de `cargar_rangos` (`lib/deposito`) | 2 × 4 128 B estáticos | se verifican las dos copias sin cargarlas y se carga solo la válida | 8 256 B |
| Tablas de `tramos` (`lib/informe`) | 8 192 + 1 288 B estáticos (peor caso: 128 tramos) | `malloc` del tamaño real solo mientras se arma el JSON | 9 480 B |
| Variables nuevas (modos, totales recordados) | — | — | −336 B |
| **RAM estática (del enlazador: `.dram0.bss` 72 248 → 54 848 B)** | | | **17 400 B (exacto)** |
| Archivos de FatFs: `SD.begin(..., max_files)` | 5 | 3 (`SD_MAX_ARCHIVOS`) | ~8,3 kB (**estimación**: 2 × ~4,1 kB) |

Estimación del heap con la portátil conectada: 24 kB (medido en V11.2) + 17,4 kB + 8,3 kB ≈ **50 kB**. Los
17,4 kB son seguros (lo que deja de ser `.bss` pasa al heap); los 8,3 kB salen de `sizeof(FIL)` con sector
máximo de 4096 B y caché por archivo (`CONFIG_FATFS_PER_FILE_CACHE=1`, `CONFIG_WL_SECTOR_SIZE=4096` en el
`sdkconfig` del core 2.0.17): lo confirma la diferencia entre `#mem antes de SD.begin` y `#mem tras SD.begin`.

Con 3 archivos, `lib/deposito` mantiene 2 de datos abiertos y cierra el que lleva más tiempo sin usarse
(`deposito_limitar_abiertos`). ECG y DETECTOR (1 bloque/s cada uno) quedan abiertos; cada bloque de eventos o
de presión cuesta 3 reaperturas (test: 10 bloques de eventos intercalados = 30 cierres). Contador
`reaperturas` en el comando `m` y en `/api/deposito`.

**Cuánta RAM pide la página (estimación, por confirmar con las líneas `#web`):** cada respuesta HTTP en curso
reserva un buffer de 2 × 1 436 = 2 872 B (`ASYNC_RESPONCE_BUFF_SIZE`), hasta 5 760 B de cola de envío TCP
(`CONFIG_LWIP_TCP_SND_BUF_DEFAULT`) y ~1 kB de objetos: hasta ~9,6 kB. El navegador pide `estilo.css` y
`app.js` en paralelo y abre el WebSocket: 20–30 kB de pico. Calza con el síntoma de V11.5 (llegó el HTML y no
el resto, con 16–26 kB libres), pero es una hipótesis hasta medirla.

### 10.4 Pausa del histórico (`lib/sincro`, etapa 1)

Dejar de confirmar no pausa: sin ACK la portátil repite su ventana (64 bloques ≈ 34 kB) cada 2 s hasta
abandonar a los 15 s. En el simulador, una pausa hecha así deja pasar 878 bloques de histórico en 59 s.

`sincro_pausar(true)` reemplaza cada pedido en curso por un pedido cerrado de **un** seq (la portátil atiende
un pedido por flujo y uno nuevo reemplaza al anterior):

- si el pedido ya recibió algo: x = su marca, que ya está en la microSD; se confirma en el mismo paso y la
  portátil lo da por terminado sin enviar nada;
- si no recibió nada: x = el primer seq pedido; la portátil envía a lo más ese bloque.

Es el protocolo existente (`OP_PEDIR_DESDE` + ACK): **la portátil no cambia y no hay que regrabarla.** En pausa
no se pide nada; al reanudar se repite el pedido abierto interrumpido desde la marca + 1 y los huecos se
revisan de inmediato. Lo que llega mientras tanto se guarda igual.

| Escenario del simulador (`test_hist_sim`) | Resultado en el PC |
|---|---|
| 2 min de atraso, pausa de 60 s con el vivo andando | 0 bloques de histórico durante la pausa; marca del ECG detenida en 98; ECG al día 0,6 s después de reanudar; 256/256 iguales, 0 faltan |
| Página abierta desde antes de reconectar | no se pide nada hasta reanudar; 0 faltan |
| 20 pausas de 4 s cada 6 s con 5 min de atraso | 451/451 iguales, 0 faltan, ningún flujo desistido |
| Pausa con un vivo que pierde 1 de cada 7 bloques | los huecos se piden al reanudar; 0 faltan |

### 10.5 Dos correcciones que salieron al revisar

- **Respuestas de `/api/cobertura` y `/api/ecg` (error de V11–V11.6).** El `main` hacía
  `r->send(200, tipo, buf, n); free(buf);`, pero ESPAsyncWebServer no copia ese contenido: envía lo que cabe
  en el buffer TCP y lee el resto del mismo puntero cuando el navegador confirma. Una respuesta de más de
  ~5,6 kB terminaba leyéndose de memoria ya liberada (16 bloques de ECG son 8 512 B). Ahora el buffer queda a
  cargo de la respuesta y se libera cuando termina de enviarse (`enviar_propio`). Si se vio ECG guardado con
  basura al final de un trozo de 16 s, era esto.
- **`/api/cobertura` releía toda la sesión cada 5 s.** Los totales de presión y eventos se calculaban leyendo
  de la microSD todos sus bloques, con el depósito tomado. Ahora se recuerdan mientras no llegue un bloque
  nuevo de esos flujos (`informe_memo_aciertos`).

### 10.6 Piezas

| Pieza | Qué cambió |
|---|---|
| `lib/modo_cuidador` (nuevo) | Modos, las dos políticas, antirrebote, plazos con desborde de `millis`. 15 tests. |
| `lib/sincro` | `sincro_pausar`, `sincro_pausado`; estadística `pausas` y `cancelados`. 7 tests nuevos (`test_sincro`) y 4 escenarios en `test_hist_sim`. |
| `lib/deposito` | `deposito_limitar_abiertos`; rangos sin temporales. 3 tests nuevos. |
| `lib/informe` | Tablas en el heap; totales recordados. 1 test nuevo. |
| `src/cuidador_v7/main.cpp` | Modos, `red_encender`/`red_apagar`, `SD_MAX_ARCHIVOS`, `#mem` por etapa, comandos por serie, respuestas corregidas, estado con modo y heap. |
| `data/app.js`, `data/acumulado.js` | Aviso de histórico en pausa; "Cargar ECG" ya no espera a que termine el histórico (el cuidador lo pausa mientras responde). |
| `platformio.ini`, `tools/compilar_esp32` | Opciones de `cuidador_v7`; `modo_cuidador` en los scripts. |

Sin cambios: la portátil, `contratos.h` y el mapa de pines (salvo con `-D MODO_CON_BOTON`).

Verificado en el PC (16-11-2026): **280 tests nativos** (250 + 30 nuevos), todas las pruebas de la página
(`probar_acumulado.js`: 24), y compilan los tres programas: cuidador 1 172,1 KiB de flash y 79,4 KiB de RAM
estática (antes 1 164,8 y 96,4); portátil sin cambios (716,9 / 109,0). También compila con
`-D MODO_CON_BOTON` y con `-D SD_MAX_ARCHIVOS=5`.

### 10.7 Comandos por serie del cuidador (una tecla, sin Enter)

| Tecla | Qué hace |
|---|---|
| `?` | ayuda |
| `m` | heap, bloque mayor, lo que le sobró a la pila de cada tarea (`#pila`), modo y estadísticas |
| `w` | WiFi: normal → **apagado forzado** → encendido forzado → normal (con `#mem` en cada paso) |
| `h` | histórico: normal → libre forzado → frenado forzado → en pausa forzado → normal |
| `v` | como apretar el botón (solo con `-D MODO_CON_BOTON`) |

### 10.8 Prueba en la placa (etapa 0 y etapa 5 juntas)

Solo se graba el cuidador (COM9). La portátil queda con V11.6.

```
pio device list
```
```
pio run -e cuidador_v7 -t uploadfs --upload-port COM9
```
```
pio run -e cuidador_v7 -t upload --upload-port COM9
```
```
pio device monitor -p COM9 -b 115200
```

Detalle paso a paso en `GUIA_PRUEBAS_V11.md` §11. Lo que hay que copiar del monitor: todas las líneas `#mem`,
`#pila`, `#web` y `#modo`, y una línea de estado en cada situación.

| Medición | V11.2 / V11.6 | V11.7 (anotar) |
|---|---|---|
| `#mem tras BLE` | 145 520 | |
| `#mem antes de SD.begin` → `tras SD.begin` (diferencia) | ~25 kB (estimación) | esperado ~17 kB |
| `#mem tras la cola y la tarea de la microSD` | 105 032 | |
| `#mem tras WiFi.softAP` | 51 672 | |
| `listo, heap libre` | 31 548 | esperado ~57 kB |
| heap conectado y recibiendo histórico | ~24 kB | esperado ~50 kB |
| heap y bloque mayor en las líneas `#web` al cargar `index.html` y `reporte.html` | 16–26 kB | |
| `w`: heap con el WiFi apagado, y si vuelve a encender | — | |
| `m`: `#pila async_tcp` (nace con 16 384 B) | — | |
| kB/s del histórico: libre, frenado, y 0 en pausa | 8–60 | |

### 10.9 Decisiones abiertas (del grupo)

1. **Política por defecto:** automática (propuesta) o con botón. Con la automática, las decisiones 1–3 de
   `PROMPT_CUIDADOR_MODOS.md` §4 quedan resueltas sin hardware y sin tocar ALM-4.
2. **Con los datos de 10.8:** si `#pila async_tcp` muestra más de ~10 kB sin usar, bajar su pila a 8 192 B
   (`-D CONFIG_ASYNC_TCP_STACK_SIZE=8192`: 8 kB más de heap). Si el heap con el WiFi apagado sube poco, se
   descarta el modo con botón.
3. `-D CONFIG_BT_NIMBLE_ROLE_PERIPHERAL_DISABLED -D CONFIG_BT_NIMBLE_ROLE_BROADCASTER_DISABLED
   -D CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1` compila (−12,8 KiB de flash, −696 B estáticos); su efecto en el heap
   no se conoce sin la placa. No está activado.

### 10.10 Lo que sigue
- Placa: 10.8. Con esos números, cerrar 10.9 y actualizar la tabla de §9.
- Informe: el reparto de la radio y la RAM recuperada como decisión de diseño; `tools/comparar_tarjetas.py`
  para la evidencia de que no falta nada tras pausar y reanudar.
- Fuera de alcance (igual que antes): cambio de hardware del cuidador, módulo de reloj, portátil.

## 11. Almacenamiento y envío por partes (V11.8, 17-11-2026)

### 11.1 Lo que pasó con V11.7 en la placa
La página en vivo funcionó igual que antes. Al abrir `reporte.html` el cuidador se reinició (se cayó la red).
No hay log todavía. **Hipótesis, sin verificar:** el watchdog de la tarea de red. AsyncTCP registra su tarea
en el watchdog (`CONFIG_ASYNC_TCP_USE_WDT 1`) y el core la reinicia si un pedido tarda más de 5 s
(`CONFIG_ESP_TASK_WDT_TIMEOUT_S 5`, con `PANIC 1`). `/api/cobertura` leía de la microSD, dentro de esa tarea,
todos los bloques de presión y eventos de la sesión y el inicio y fin de cada tramo de ECG. La página en vivo
nunca llama a `/api/cobertura`, y el reporte la llama al abrir. En V11.6 el reporte tampoco había cargado en
la placa.

### 11.2 Decisiones (grupo, 17-11)
- **Lo que importa para esta entrega:** demostrar que la microSD del cuidador guarda y que el envío funciona
  por partes (empieza, se detiene, continúa sin perder nada). El ECG en vivo de la página principal se mantiene.
- **Política del histórico:** con alguien conectado a la red del cuidador (equipo asociado, página abierta o un
  pedido HTTP en los últimos 15 s), **en pausa**. Sin nadie, **libre**. Tope: tras 30 min de presencia continua
  pasa a frenado (un celular olvidado en la red no deja el histórico atrasado para siempre). Reemplaza la de
  V11.7 (pausa solo durante la carga y después frenado, sin probar en la placa).
- **Reporte del cuidador, liviano:** solo los rangos que el depósito tiene en RAM (`informe_cobertura_liviana`):
  por flujo recibidos, no existentes en la portátil y faltantes, más la barra del ECG. No lee la microSD: no
  puede disparar el watchdog ni pedir RAM grande (3 kB transitorios). Se quitan de la página el ECG leído de la
  microSD (`/api/ecg`, queda solo para pruebas a mano) y los tramos con hora, presión y eventos (`informe_cobertura`
  sigue en `lib/informe` para el PC y los tests). Eso queda en el PC: `tools/comparar_tarjetas.py`.
- Al arrancar, el cuidador abre la última sesión de su microSD: el reporte muestra lo guardado aunque la portátil no esté.

### 11.3 Cómo se demuestra
| Evidencia | Dónde | Qué muestra |
|---|---|---|
| Barra de cobertura y "Faltan N min" | `reporte.html` | el hueco detenido mientras alguien mira y relleno al volver |
| Líneas `#hist pausa: flujo N detenido en S`, `#hist pido flujo N desde M` | monitor del cuidador | que se detiene y que continúa desde la marca, no desde 0 |
| `RESULTADO: OK` y la figura | `comparar_tarjetas.py` | las dos microSD tienen los mismos bloques (CRC32) |
| Simulador (`test_hist_sim`) | PC | 20 pausas de 4 s durante una recuperación de 5 min: 451/451 iguales, 0 faltan |

### 11.4 Piezas
| Pieza | Cambio |
|---|---|
| `lib/modo_cuidador` | Política automática nueva (pausa con presencia, tope de 30 min). Tests reescritos: 16. |
| `lib/informe` | `informe_cobertura_liviana`. 1 test nuevo. |
| `src/cuidador_v7/main.cpp` | `/api/cobertura` liviano (con `guardados` y `errores`), última sesión abierta al arrancar (lista de hasta 64 sesiones: antes se cortaba en 8 antes de ordenar). |
| `data/reporte.html`, `data/acumulado.js`, `data/app.js` | Sección "Datos guardados en el nodo cuidador" con pausa y faltantes; sin ECG desde la microSD ni tramos. |
| `tools/probar_pagina/probar_acumulado.js` | Escenario enviar → detener → continuar: 13 verificaciones. |

Verificado en el PC (17-11-2026): 282 tests nativos, todas las pruebas de la página, compilan los tres
programas. Cuidador 1 170,1 KiB de flash y 78,1 KiB de RAM estática (`.dram0.bss` 53 568 B: 1 280 B menos que
V11.7, por las funciones del reporte que ya no se enlazan). Portátil sin cambios.

### 11.5 Prueba en la placa
`GUIA_PRUEBAS_V11.md` §11 (reescrita para V11.8).
