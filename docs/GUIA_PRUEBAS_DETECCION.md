# Holter v3 (QRS v2.2) — Guía de pruebas de detección de pulsos

Proyecto II, IEE2913 (PUC), Grupo 11 · Documento para el chat que guía las pruebas en vivo.

## 0. Para el chat que lea esto

**Qué se prueba.** La detección de latidos del QRS v2.2 con la placa real, en distintas
condiciones de señal, y cuánto ayuda (o no) cambiar el hardware de la etapa del ECG.

**Qué cambió en v2.2 y por qué.** Con la señal real, la punta de cada QRS toca el borde del ADC.
La regla anterior trataba cualquier muestra en el borde como saturación y en la captura
`divisor_01` provocaba un círculo vicioso: el aprendizaje excluía todos los QRS, SPKI quedaba en
~100 (los QRS reales dan ~6000), los QRS se descartaban como artefacto y las ondas T pasaban el
umbral: **0 de 8 latidos aceptados eran reales**. Desde v2.2, solo cuenta como saturación una
**racha de ≥ 8 muestras seguidas** (32 ms), con el mismo criterio en el detector y en la calidad.
Resultado en `divisor_01`: 52 latidos, Se = P+ = 100 %. El umbral de 8 está acotado por datos:
el recorte de `divisor_01` llegó a 4 muestras y la saturación de movimiento más corta de
`reposo_01` fue de 9; los tests aceptan umbrales de 6 a 9.

**Lo que falta confirmar hoy:** (1) el umbral de 8 con la señal **sin divisor**, que es el doble de
grande y recorta más tiempo (esa captura se perdió al subirla); (2) la detección en movimiento
(`caminar_01`); (3) si un cambio de hardware saca la señal del recorte.

**Cómo trabajar:**
1. Una captura a la vez. Antes de cada una: qué se busca y el protocolo exacto.
2. Cris captura, grafica y corre el arnés y `evaluar_deteccion.py`, y pega el resumen y el
   gráfico. El chat lo interpreta con los criterios de la sección 4.
3. Toda conclusión se apoya en los números. Si algo parece raro, mirar el gráfico de etapas en
   los tiempos que lista la herramienta antes de sacar conclusiones.
4. Si hay que cambiar código: correr los tests, repetir el arnés sobre `reposo_01` y `divisor_01`
   (regresión) y compilar para ESP32 antes de pedir que se suba (sección 7).
5. La herramienta de evaluación es una **heurística**: su referencia sirve en señal limpia. En
   movimiento, lo que manda es el gráfico.

**Archivos:** `holter_v3.zip` (código, capturas `reposo_01` y `divisor_01`, `docs/GUIA_CODIGO.md`),
y en el conocimiento del proyecto `contratos.h` y `ARQUITECTURA.md`.

**Datos fijos:** Windows, VSCode + PlatformIO, proyecto en `D:\u\semestre10\capstone\holter`,
portátil en COM4 a 921600 baudios.

---

## 1. Preparación

```
pio test -e native
pio run -e prueba_qrs -t upload --upload-port COM4
g++ -std=c++17 -O2 -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas -Ilib/contratos tools/arnes/arnes.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp lib/alarmas/alarmas.cpp -o arnes.exe
```

Comprobar que todo funciona con las capturas de regresión (deben dar Se = P+ = 100 %):

```
.\arnes.exe capturas\divisor_01
python tools\evaluar_deteccion.py capturas\divisor_01
.\arnes.exe capturas\reposo_01
python tools\evaluar_deteccion.py capturas\reposo_01
```

**Seguridad:** con electrodos puestos, **el notebook desenchufado del cargador** (PWR-4).

**Importante al subir capturas al chat:** los archivos de cada captura tienen los mismos nombres
(`x.csv`, `bp.csv`…). Subirlas **como zip, una por captura** (`caminar_01.zip`); si se suben
sueltas, la segunda reemplaza a la primera.

---

## 2. Flujo de cada captura

```
python tools\guardar_qrs.py --puerto COM4 --carpeta capturas\NOMBRE --segundos 40
python tools\graficar_etapas.py capturas\NOMBRE
.\arnes.exe capturas\NOMBRE
python tools\evaluar_deteccion.py capturas\NOMBRE
```

- `guardar_qrs.py` graba lo que calcula la placa (el QRS v2.2 corre en la ESP32).
- `graficar_etapas.py` muestra las 5 etapas con los R estimados y las decisiones.
- El arnés reinyecta el crudo en el PC con la cadena completa (incluye la calidad y su acción
  sobre el detector, que el banco `prueba_qrs` no tiene) y escribe `reinyeccion/`.
- `evaluar_deteccion.py` resume: amplitud y márgenes, recorte, referencia independiente, Se/P+,
  umbrales, decisiones, FC y RR, y avisos.

**Qué pegar al chat:** la salida completa de `evaluar_deteccion.py` y el gráfico de etapas.

---

## 3. Capturas

### 3.1 Con el hardware actual (sin divisor)

| Captura | Protocolo | Qué responde |
|---|---|---|
| `sin_divisor_02` | Quieto 40 s | **Clave:** ¿el recorte sin divisor supera 8 muestras? ¿se pierden latidos? |
| `movimiento_02` | Quieto 10 s, moverse 10 s, **quieto 20 s** | Recuperación tras el movimiento |
| `caminar_01` | Caminar en el lugar 30 s | Falsos positivos en movimiento rítmico; umbrales de artefacto (0,90 y 3×) |
| `respiracion_02` | Respirar lento y hondo | Deriva de línea base: ¿empuja la señal al borde? |
| `electrodo_suelto_02` | Soltar un electrodo 10 s y reponerlo | Reinicio del detector y recuperación |

### 3.2 Variantes de hardware (si hay tiempo o material)

Una captura de 40 s en reposo por variante, para comparar con `sin_divisor_02`:

| Variante | Qué cambia | Qué se espera |
|---|---|---|
| Otra posición de electrodos | La derivación cambia mucho la amplitud del R (en general la derivación II da el R más grande; la I, uno menor) | Menos recorte sin tocar el circuito |
| Divisor a tierra (como `divisor_01`) | Escala la señal **y la línea base** | La S sigue tocando el piso (ya visto) |
| **Divisor referido a REFOUT** (k ≈ 0,3) | Escala la señal manteniendo la base en ~1,65 V | Sin recorte y con margen en ambos lados |
| Menor ganancia en la 2.ª etapa del AD8232 | Igual que el anterior, en el circuito | Solución para la PCB |

Cálculo del factor (para justificarlo en el informe). Con la base en 1,65 V y el rango lineal del
ADC ~0,15–2,45 V (11 dB; **verificar** en la documentación de Espressif), el margen hacia arriba es
0,80 V y hacia abajo 1,50 V: manda el R. Con A_R ≈ 1,7 V (medido en `divisor_01`: (1647 − 816)/0,49)
se necesita k·A_R ≤ 0,80 → k ≤ 0,47; dejando ~0,3 V para la deriva, **k ≈ 0,3**. Antes de armar el
divisor a REFOUT, **verificar en la hoja de datos del AD8232** que REFOUT soporta la corriente del
divisor (resistencias de ~100 kΩ) y cuidar la impedancia que ve el ADC (condensador pequeño o
seguidor).

---

## 4. Criterios para interpretar `evaluar_deteccion.py`

| Sección / aviso | Bien | Revisar |
|---|---|---|
| 1. Amplitud | Máximo < 2450 mV y mínimo > 150 mV; base ≈ 1650 mV | "supera 2450 mV": zona no lineal; "base lejos de 1650": divisor a tierra |
| 2. Recorte | Ninguno, o rachas ≤ 5 | Rachas de 6–7: cerca del umbral; **≥ 8 en latidos limpios**: esos latidos se descartan (revisar el umbral o el hardware) |
| 3. Referencia | FC de referencia creíble (comparar con el pulso real) | Si la FC de referencia no calza, la referencia no sirve para esa captura: mirar el gráfico |
| 4. Se / P+ (segundos válidos) | **≥ 97 %** ambos | Revisar el gráfico en los tiempos listados; distinguir error del detector de error de la referencia |
| 4. Todo el registro | Solo informativo | Incluye arranque y movimiento |
| 5. Razón THR1 / QRS | 0,15–0,40 | < 0,05: umbrales colapsados; > 0,6: riesgo de perder latidos pequeños |
| 6. Decisiones | Artefactos solo en movimiento | Artefactos por saturación en segundos válidos |
| 6. RR | Sin RR ≈ 2× la mediana (latido perdido) ni ≈ ½ (doble detección) | Anotar los tiempos |

**Casos ya conocidos (no son errores nuevos):**
- Al arrancar, si el primer segundo satura, la calidad reaprende a los ~4 s y se pierden ~2
  latidos (costo aceptado; en `reposo_01`, a los 4,04 y 4,93 s).
- En `reposo_01`, un falso positivo en pleno movimiento (29,24 s): no afecta la FC ni las alarmas.
- Las ondas T aparecen como candidatos "ruido" a ~400–470 ms del R: es correcto.

---

## 5. Prueba en vivo (opcional, al final)

Con el flujo completo (`prueba_portatil` + `prueba_cuidador` + página, ver
`docs/GUIA_PRUEBAS_LUNES.md` sección B), comparar la FC de la página con una **referencia externa**:
un oxímetro de pulso o un reloj con sensor de pulso, o contar el pulso radial durante 60 s.
Criterio ECG-4: ±2 lpm en reposo. Anotar también si la página marca "Señal válida" con la señal
actual (si marca saturación en reposo, el recorte sigue siendo sostenido en algún punto).

---

## 6. Tabla de resultados

| Captura / variante | Recorte máx. (muestras) | Se | P+ | Razón THR1 | FC detector vs referencia | Observaciones |
|---|---|---|---|---|---|---|
| divisor_01 (regresión) | 4 | 100 % | 100 % | 0,25 | 82,3 vs 81,1 | base 816 mV |
| reposo_01 (regresión) | 71 (movimiento) | 100 % | 100 % | 0,27 | 72,9 vs 71,1 | > 2450 mV |
| sin_divisor_02 | | | | | | |
| movimiento_02 | | | | | | |
| caminar_01 | | | | | | |
| respiracion_02 | | | | | | |
| electrodo_suelto_02 | | | | | | |
| (variantes de hardware) | | | | | | |
| En vivo: FC página vs oxímetro | — | — | — | — | | |

**Decisiones que deberían salir de la sesión:**
1. ¿El umbral de 8 muestras se mantiene con la señal sin divisor?
2. ¿Qué variante de hardware se adopta (posición de electrodos, divisor a REFOUT o ganancia)?
3. ¿Hace falta ajustar los umbrales de artefacto (0,90 de correlación, 3× de amplitud) con `caminar_01`?

---

## 7. Si hay que cambiar código

- Tests: `pio test -e native` (el umbral de saturación tiene tests que lo acotan a 6–9 muestras:
  si los datos piden otro valor, cambiar también los tests y justificarlo con las capturas).
- Regresión: arnés + `evaluar_deteccion.py` sobre `reposo_01` y `divisor_01` → Se = P+ = 100 %.
- Compilación para ESP32 desde el chat: `bash tools/compilar_esp32/preparar.sh` (una vez) y
  `tools/compilar_esp32/construir.py` (ver el encabezado de `preparar.sh`).
- Entregar el cambio completo en el chat (Cris lo pega en VSCode) y guardar la captura que lo
  motivó en `capturas/` como nueva captura de regresión.
