# Módulo `osc` — estimación oscilométrica de la presión arterial

Proyecto II, IEE2913 (PUC), Grupo 11 · 23-10-2026 · Firmware: Cris

Este documento justifica el algoritmo de `lib/osc` (PRE-5), describe cómo se verificó y lista lo
que falta. La referencia Python con la misma especificación es `tools/oscilometria.py`.

---

## 1. Por qué oscilométrico y no Korotkoff

Se evaluó el detector de Korotkoff de un compañero (`bp_core.h`). Ese método busca los sonidos de
flujo turbulento con un pasa-altos de 15 Hz y supone fs = 200 Hz. Con el HX711 (11,5 Hz medidos, 80 Hz
como máximo) el límite de Nyquist es 5,75 Hz: un pasa-altos de 15 Hz no existe a esa frecuencia
(ω₀ = 2π·15/11,5 > π). Al correrlo sobre brazo1 y brazo2 el filtro diverge (envolvente = NaN).

Las oscilaciones oscilométricas tienen su fundamental en la frecuencia cardíaca (≈ 1,3 Hz) y su
energía útil bajo ≈ 4 Hz, dentro de la banda disponible. Además usan el mismo sensor de presión, sin
micrófono.

| | Korotkoff | Oscilométrico (este módulo) |
|---|---|---|
| Medida directa | PAS y PAD (primer y último sonido) | PAM (máximo de la envolvente) |
| Estimado | PAM (fórmula) | PAS y PAD (razones empíricas R_s, R_d) |
| Muestreo necesario | cientos de Hz | ≈ 10 Hz basta |

## 2. Algoritmo

Entrada: el segmento de medición (bomba apagada, purga abierta), en mmHg y a fs uniforme. Se procesa
en bloque al terminar el desinflado.

| Etapa | Qué hace | Por qué |
|---|---|---|
| [1] P_c(t) | Butterworth pasa-bajos orden 2, 0,4 Hz, fase cero | Presión del brazalete sin el pulso. Corte bajo la FC mínima (40 lpm = 0,67 Hz). Fase cero: P_c y o(t) quedan alineadas en el tiempo |
| [2] o(t) | Butterworth pasa-banda 0,5–4 Hz, orden 2 por borde, fase cero | El desinflado baja 2,5–6 mmHg por latido, del orden de la oscilación (0,3–0,8 mmHg) o mayor: sin quitarlo, la amplitud mediría la rampa |
| [3] Latidos | Máximos de o(t) separados ≥ 0,45 s (133 lpm), sin picos débiles; A_k = máx − mín previo; P_k = P_c en el máximo | Un latido por intervalo; ver §3 para los picos débiles |
| [4] Orden | Latidos ordenados por P_k | El eje de la envolvente es la presión, no el tiempo: el desinflado es exponencial, no lineal |
| [5] Rechazo | A_k ≥ 2 × mediana de los 4 latidos vecinos → atípico | Un golpe al tubo o un movimiento produce una oscilación mucho mayor que las vecinas |
| [6] Envolvente | Mediana de 3 y luego media de 3, bordes replicados | La mediana quita picos aislados que pasaron [5]; la media suaviza |
| [7] Presiones | PAM = P en el máximo de A_s. PAS = cruce de R_s·A_max sobre la PAM; PAD = cruce de R_d·A_max bajo ella, con interpolación lineal | Ver §4 |

**Filtros en tiempo de ejecución.** Los coeficientes se diseñan para la fs real (bilineal con
pre-distorsión, idéntico a `scipy.signal.butter`). El filtrado imita a `scipy.signal.filtfilt`:
extensión impar de 3·(orden + 1) muestras en cada borde y estado inicial en régimen permanente. Se
hace en el lugar, guardando solo las 16 últimas muestras y 15 salidas de la extensión. Estados y
coeficientes van en `double`.

## 3. Decisiones que no estaban en la versión exploratoria (v1)

Cada una salió de un caso concreto que fallaba:

1. **Filtrar solo el segmento de medición.** El buffer de la portátil no contiene el inflado. Sobre
   brazo1 y brazo2 el resultado no cambia (PAM/PAS/PAD iguales a v1 al décimo).
2. **Picos débiles.** Con FC = 60 lpm el sintético detectaba 75 "latidos" en lugar de ~56: entre latidos
   queda más de 0,45 s de cola diastólica casi plana, y el ruido forma máximos locales. Se quita, de a
   uno y empezando por el más débil, todo pico cuya subida sea < 0,25 veces la de **ambos** vecinos.
   Con "alguno de los vecinos" el artefacto de brazo1 (≈ 40 mmHg) eliminaba en cadena todos los latidos
   normales de la zona baja (de 68 latidos quedaban 38).
3. **Rechazo con la mediana de los vecinos, sin el propio latido.** Con una ventana de 5 que incluye al
   latido y bordes replicados, un artefacto en el último latido aparecía 3 veces en su propia ventana y
   se volvía su propia referencia: la PAM salía a 33 mmHg.
4. **Pulso con promedio, no mediana.** A 11,5 Hz cada intervalo está cuantizado a 87 ms. En brazo1 los
   intervalos se reparten entre 8, 9, 10 y 11 muestras y la mediana salta entre 69 y 77 lpm según qué
   latidos entren. Se usa 60·fs / promedio de los intervalos a ≤ 20 % de la mediana (el mismo argumento
   de telescopaje que en `lib/fc`). Para el resultado se prefiere la FC del ECG si existe.
5. **Detección de movimiento** (§5).

## 4. Las razones R_s y R_d

La PAM tiene justificación física: la complacencia arterial es máxima cuando la presión transmural es
≈ 0, y ahí la oscilación es máxima (Posey 1969; Mauck 1980). En modelos, el máximo cae algunos mmHg
bajo la PAM real.

PAS y PAD **no** tienen un criterio físico de encendido o apagado: las oscilaciones existen sobre la
PAS (golpe contra el borde proximal) y decaen de forma gradual bajo la PAD. Las razones son empíricas:
R_s = 0,50 (literatura 0,45–0,57) y R_d = 0,70 (0,6–0,82). Dependen del brazalete y del paciente, y
son la principal fuente de error del método. Sensibilidad medida en las capturas:

| | brazo1 | brazo2 |
|---|---|---|
| PAS con R_s 0,45 / 0,50 / 0,55 | 125 / 123 / 122 | 137 / 126 / 121 |
| PAD con R_d 0,6 / 0,7 / 0,8 | 68 / 71 / 74 | 73 / 83 / 86 |

En brazo2 el flanco alto es casi plano entre 126 y 135 mmHg (A_s ≈ 0,40 ≈ R_s·A_max): la PAS depende
mucho de R_s. Hay que inflar ≥ 30 mmHg sobre la PAS esperada.

**No ajustar R_s y R_d con las mismas mediciones con que se valida.** Con 4–5 mediciones de
referencia se fijan los valores de literatura y se reporta el error; un ajuste requiere un conjunto
aparte.

## 5. Condiciones de aborto

| Código | Condición | Motivo |
|---|---|---|
| `pocos_latidos` | < 6 latidos | No hay envolvente |
| `movimiento` | > 15 % de atípicos **o** irregularidad > 0,12 | Ver abajo |
| `amplitud_baja` | A_max < 0,15 mmHg | ≈ 14× el ruido en reposo (0,011 mmHg) |
| `sin_maximo` | < 4 latidos válidos a algún lado del máximo | El máximo está en un extremo |
| `sin_cruce_pas` | A_s no baja de R_s·A_max arriba | **Se infló poco**: repetir con +40 mmHg |
| `sin_cruce_pad` | A_s no baja de R_d·A_max abajo | Se terminó antes de la PAD |

Avisos no fatales: tasa media de desinflado > 6 o < 1 mmHg/s.

**Irregularidad** = RMS(A_k − A_s,k) / A_max: dispersión de los latidos en torno a la envolvente,
normalizada por el máximo. Se normaliza por A_max y no latido a latido porque en las colas A_s es
pequeña y el cociente se dispara con el ruido.

Umbrales, a partir de 500 desinflados sintéticos (100 por tasa de golpes al azar: 0; 0,1; 0,2; 0,5 y
1 golpe/s, de 0,5–3 mmHg, sin relación con el pulso):

| Señal | Irregularidad | Atípicos |
|---|---|---|
| Sintética sin movimiento | 0,01–0,02 | 0–6 % |
| brazo1 / brazo2 (reales) | 0,066 / 0,028 | 6 % / 0 % |

Con irregularidad > 0,12 o atípicos > 15 %: 0 de 100 mediciones limpias descartadas; de las 203
mediciones con movimiento que habrían entregado un error > 5 mmHg, 12 pasan (6 %). **Provisional:**
solo hay dos capturas reales y brazo1 está a 1,8× del umbral. Revisar con cada captura nueva.

## 6. Verificación

`pio test -e native -f test_osc` (15 tests):

1. **Implementación.** Coeficientes iguales a scipy (error relativo < 10⁻⁶ a 11,5; 11,494; 80 y
   125 Hz). filtfilt igual a scipy (error máximo 1,5·10⁻⁵ mmHg sobre 150 mmHg: resolución del float).
2. **Equivalencia con Python sobre las capturas reales.** Mismos latidos (índice a índice), mismos
   rechazados y PAM/PAS/PAD iguales a ±0,01 mmHg. `datos_osc.h` lo genera
   `tools/generar_test_osc.py`.
3. **Método, con sintéticos de envolvente conocida.** Envolvente gaussiana asimétrica con
   A(PAS) = R_s·A_max y A(PAD) = R_d·A_max por construcción, desinflado exponencial τ = 36 s, ruido
   0,011 mmHg rms. En 200 casos (5 combinaciones de PAS/PAD/FC × 40 semillas), a 11,5 Hz:

   | | Sesgo | DE | Máx. abs. |
   |---|---|---|---|
   | PAS | −0,21 | 0,69 | 2,1 mmHg |
   | PAM | +0,43 | 2,34 | 6,5 mmHg |
   | PAD | −0,04 | 0,56 | 1,7 mmHg |

   A 80 Hz, la DE de PAS y PAD baja a 0,3 mmHg. **La PAM es la menos precisa en posición**: la
   envolvente es plana en el máximo y el ruido de cada latido mueve el argmax. Se probó ajustar una
   parábola alrededor del máximo: baja la DE a ≈ 0,9 mmHg pero agrega un sesgo de +1 a +2 mmHg que
   depende de la asimetría supuesta de la envolvente. No se adoptó.
4. **Abortos.** Inflado bajo la PAS → `sin_cruce_pas`; fin sobre la PAD → `sin_maximo`/`sin_cruce_pad`;
   sin oscilaciones → `amplitud_baja`; golpes aislados → se rechazan y el resultado sigue correcto;
   movimiento sostenido → nunca entrega una presión errada (19 de 20 semillas dan `movimiento`, la otra `sin_maximo`; el test exige ≥ 15).

**Lo que esto NO verifica:** que R_s y R_d sean correctas para una persona. Los sintéticos se
construyen con las mismas razones que usa el algoritmo. El error real solo se mide contra un equipo de
referencia (ISO 81060-2 como referencia: error medio ≤ 5 mmHg, DE ≤ 8 mmHg).

Resultados sobre las capturas (`tools/osc_harness`):

| | brazo1 | brazo2 |
|---|---|---|
| PAM / PAS / PAD | 87,8 / 123,2 / 70,8 | 94,0 / 126,3 / 82,6 |
| PAD + (PAS − PAD)/3 | 88,3 | 97,2 |
| Latidos (rechazados) | 65 (4) | 52 (0) |
| Pulso oscilométrico | 71 lpm | 84 lpm |
| Irregularidad | 0,066 | 0,028 |

## 7. Recursos

- `osc_trabajo_t`: 11,5 KB, estático. `p[]` y `o[]`: n floats cada uno, del llamador. A 11,5 Hz y 90 s
  son 8 KB; a 80 Hz serían 58 KB, así que habría que diezmar antes.
- Cómputo: una vez por medición, sobre ≈ 1000 muestras. filtfilt en `double`, que en la ESP32 se
  emula por software: **por medir en la placa** (estimación: decenas de ms a 240 MHz).

## 8. Pendiente

1. **Mediciones con referencia comercial** (4–5, con `ref` en `capturar.py`) → error medio y DE.
2. **Segmentación con las R del ECG**: ventanas W_k = [R_k + 50 ms, R_{k+1} + 50 ms]. Reemplazaría
   [3] y haría más robusto el rechazo de movimiento. Necesita una captura con ECG y presión
   simultáneos.
3. **Contrato:** `cabecera_bloque_t.fs_hz` es `uint16_t` y no representa 11,5 Hz. `codigo_presion`
   no distingue "se infló poco" (`sin_cruce_pas`), que la FSM necesita para reintentar con +40 mmHg;
   hoy `osc_a_resultado_presion` lo traduce a `PRES_ERR_SIN_OSCILACIONES`. Decidir si se agrega un código.
4. Integración en `t_bp` (FSM de presión), leyendo el HX711 sin espera activa.
5. Cerrar la purga a τ ≈ 45 s. Tasa media medida: 2,6 y 3,0 mmHg/s, pero 5–7 mmHg/s entre 170 y
   120 mmHg.
