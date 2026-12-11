# Holter V6/V7 — Medición de presión automática (bomba con PI) · diseño, conexiones y pruebas

Proyecto II, IEE2913 (PUC), Grupo 11 · 10-11-2026 · Firmware V6 (formato de datos 1, sin cambios de layout).

V6 reemplaza el inflado manual de V5 por una medición automática que pide el nodo cuidador. Lo demás
(ECG, BLE, microSD, batería, vibrador, OLED) no cambia. Igual que en V5, cada prueba agrega una pieza y no
se avanza si falla.

**Primer mensaje sugerido para el chat que guíe las pruebas:**

> Adjunto `holter_v6.zip` y esta guía. Vamos en la prueba N. Antes de cada paso dime qué buscamos, con los
> comandos en bloques separados. Yo te pego la salida del monitor serie (y los logs de `logs/`).

---

## 1. Circuito neumático y secuencia

Tres válvulas (aclarado el 10-11-2026): dos solenoides **normalmente abiertas** y una mecánica, el
**pitutito**, que da el desinflado lento.

```
bomba ──┬── brazalete
        ├── sensor (HX711)
        ├── solenoide de PURGA RÁPIDA (NA, GPIO13) ─────────────────────── aire
        └── solenoide de BLOQUEO (NA, GPIO26) ── pitutito (mecánica) ──── aire
```

El pitutito fuga en proporción a la presión (τ ≈ 28 s, medido en brazo1 y brazo2). Si queda conectado al
inflar, la bomba a fondo se estanca cerca de 120 mmHg; por eso el bloqueo lo aísla durante el inflado.

| Fase | Bomba (GPIO14) | Bloqueo (GPIO26) | Purga rápida (GPIO13) | Termina |
|---|---|---|---|---|
| Reposo | 0 | sin energía (abierta) | sin energía (abierta) | pedido del cuidador |
| Inflando | a fondo (sin PWM) | energizada (cerrada) | energizada (cerrada) | p ≥ 180 mmHg |
| Desinflando | 0 | sin energía: el pitutito desinfla | energizada (cerrada) | p < 30 mmHg (se analiza) |
| Purgando | 0 | sin energía | sin energía: vacía el brazalete | p < 5 mmHg o 30 s |

Cualquier aborto (botón, sobrepresión de 250 mmHg, 90 s sin llegar a 180, 500 ms sin lecturas del sensor)
pasa directo a Purgando con la bomba en 0. Con las dos solenoides NA, un reset o un corte de energía deja
el brazalete descargándose.

| Pieza | Qué hace | Probado sin placa |
|---|---|---|
| `lib/neumatica` (nuevo) | Bomba (a fondo o PI), bloqueo y purga según la fase; protecciones; modo mantener (calibración) | `test_neumatica` (9), lazo cerrado con la planta simulada |
| `lib/inflado_pi` (nuevo, opcional) | PI de la bomba con `-D INFLADO_PI`: rampa con gobernador, anti-windup, zona muerta | `test_inflado_pi` (7) |
| `lib/brazalete_sim` (nuevo, solo pruebas) | Bomba con zona muerta, pitutito según el bloqueo, purga rápida, pulso de 0,8 mmHg | usado por tests y página |
| `lib/fsm_presion`, `lib/medicion_pa` | Inicio por comando, objetivo 180, 90 s de inflado máximo; brazo1 por comando da 123,2/70,8 | `test_fsm_presion` (+4), `test_medicion_pa` (+3) |
| `data/` | Botón "Medir presión", duty de la bomba, fase "Descargando el brazalete", aviso si no empieza | `probar_inflado.js` (25) |

En el PC: 205 tests nativos y 129 verificaciones de la página. Compilado para la ESP32 (core 2.0.17):
`portatil_v6` 710 KiB de flash y 106,7 KiB de RAM estática.

### 1.1 Inflado a fondo (por defecto) y el PI (opcional)

Decisión del 10-11-2026: la bomba infla a fondo y se apaga en la primera lectura sobre 180 mmHg, sin PWM
(GPIO14 en alto o en bajo). El sobrepaso es lo que sube la presión entre dos lecturas, K·87 ms ≈ 0,4 mmHg
con K ≈ 4,3 mmHg/s. En la planta simulada: 180 mmHg a los 47 s, pico 180,2 mmHg, y de 180 a 30 mmHg por el
pitutito en 50 s. Una medición con `p` deja la bomba al 100 % en el log, así que sirve también para
identificar K y la curva de descarga.

El PI sigue en `lib/inflado_pi` y se activa con `-D INFLADO_PI` (inflado con rampa controlada, PWM por
LEDC). Su diseño, por si se vuelve a usar:

Con el bloqueo cerrado no hay fuga al inflar, y la planta es casi un integrador: `dp/dt = K·u − a_i·p`
con `a_i ≈ 0`. Con `C(s) = Kp + Ki/s`:

```
s(s + a_i) + K(Kp·s + Ki) = 0   →   s² + (a_i + K·Kp)s + K·Ki = (s + ω)²
Kp = (2ω − a_i)/K               Ki = ω²/K
E/R = s²/(s² + K·Kp·s + K·Ki)  →  error ante la rampa (R = v/s²): e_ss = 0  (lazo de tipo 2)
```

ω = 0,5 rad/s porque la bomba es débil: Kp = 2ω/K crece cuando K es chico, y las oscilaciones del pulso
pasan al duty como Kp·A; con ω = 0,5 eso es ≈ 0,19 de duty para A = 0,8 mmHg. Margen de fase ≈ 69° con
130 ms de retardo. Sin derivada, porque amplificaría el pulso.

Valores provisionales: K ≈ 4,3 mmHg/s (**estimado**: si la bomba se estanca en 120 mmHg con el pitutito,
K = 120/28) da Kp = 0,233 y Ki = 0,058, con rampa de 3 mmHg/s (u ≈ 0,7). En la planta simulada: 180 mmHg a
los 60 s, pico 180,1, error rms 0,9 mmHg; desinflado por el pitutito de 180 a 30 en 50 s (τ·ln 6); y llega
igual con K ×0,7 y ×2.

---

## 2. Conexiones (mapa V6)

| Periférico | Pin del módulo | ESP32 | Circuito y notas |
|---|---|---|---|
| AD8232 | OUTPUT · LO+ · LO− | GPIO34 · GPIO4 · GPIO16 | Sin cambio. SDN fijo a 3,3 V |
| HX711 | DT · SCK | GPIO33 · GPIO25 | Canal B. VCC 3,3 V |
| Batería (divisor 30 k / 7,5 k) | S | GPIO32 | Sin cambio |
| OLED SSD1306 | SDA · SCL | GPIO21 · GPIO22 | Dirección 0x3C |
| Motor vibrador | gate | GPIO27 | MOSFET o transistor, diodo de rueda libre |
| **Bomba** | base | **GPIO14** | TIP122: 1 kΩ a la base, 10 kΩ base–GND, diodo de rueda libre en la bomba. Encendida o apagada (PWM solo con `-D INFLADO_PI`). Sacar el botón de la bomba |
| **Purga rápida** (solenoide NA) | base | **GPIO13** | TIP122 igual que la bomba, diodo en la bobina. Alta = cerrada |
| **Bloqueo del pitutito** (solenoide NA) | base | **GPIO26** (nuevo) | TIP122 igual, diodo en la bobina. Alta = cerrada |
| microSD | SCK · MISO · MOSI · CS | GPIO18 · 19 · 23 · 5 | Sin cambio |
| LED de la DevKit | | GPIO2 | Solo pruebas |

Libres: GPIO17, 35, 36, 39 (35/36/39 solo entrada). GPIO26 dejó de estar reservado al descartar el DS3231.
Sin la solenoide de bloqueo instalada, compilar con `-D SIN_BLOQUEO`.

Si se usa el PI, los 5 kHz de PWM son una **estimación** para el TIP122, un Darlington, que conmuta en microsegundos y no a 20 kHz:
revisar la hoja de datos y la temperatura del transistor. El informe del 60 % ya sospecha que los
Darlington (≈ 1–2 V de caída) limitan la bomba; si se cambian por MOSFET o 2N2222, se puede subir la
frecuencia y hay que volver a identificar K.

---

## 3. Mediciones para calibrar (en `prueba_inflado_v6`)

```
pio run -e prueba_inflado_v6 -t upload && pio device monitor -e prueba_inflado_v6
```

Cada corrida queda en `logs/` (log2file). Tara siempre con la manguera desconectada.

| Calibración | Comando | Qué mandar | Qué sale |
|---|---|---|---|
| Sensor | `k40`, `k80`, `k120`, `k160`, `k200` (brazalete en un cilindro rígido) | Las líneas `K,crudo,mmHg` y lo que marca el manómetro en cada punto | k (cuentas/mmHg) por mínimos cuadrados y el residuo → `-D HX_K_CUENTAS` |
| Curva de descarga (pitutito) | La parte de desinflado de cualquier `i` o `p` | El log | a (τ) y si la descarga es exponencial o no |
| Bomba | `p` en el brazo (la bomba va al 100 %); `i60` solo si se quiere el PI | Los logs | K (y zona muerta y ganancias si se usa el PI), con `tools/sintonizar_pi.py` |

`k` infla hasta ese valor, apaga la bomba y deja las dos solenoides cerradas: la presión queda
quieta para leer el manómetro con calma. `a` termina y purga.

## 4. Prueba V6-2 — Medición automática (`p`)

Tres maniobras en el brazo, idealmente junto al monitor comercial.

| Verificar | Aceptación |
|---|---|
| Llegada | presión máxima ≤ 183 mmHg; tiempo de inflado anotado (simulado: ~47 s) |
| Bloqueo | se abre justo en 180 (`# neumatica: desinflando … pitutito conectado`) |
| Bomba apagada al desinflar | columna `duty` de las líneas `N` en fase 2 siempre 0 |
| Purga rápida | de 30 a 5 mmHg en pocos segundos |
| Abortar (`a`) | bomba en 0, las dos solenoides sin energía |
| Fuga | `p` con el bloqueo desconectado: se estanca cerca de 120 y aborta a los 90 s |
| Sin sensor | soltar DT del HX711 al inflar: aborta en < 0,6 s |

## 5. Prueba V6-3 — Integrado (`portatil_v6` + `cuidador_v6`)

| Verificar | Aceptación |
|---|---|
| Botón "Medir presión" | Inflando · N mmHg · bomba X %, luego Desinflando, Descargando el brazalete y el resultado |
| Rechazo | Con el brazalete inflado o sin tara, la página avisa a los ~4 s |
| ECG durante el inflado | La calidad no pasa a "ruido" por la bomba; `descartes` en 0 |
| Batería | No baja durante la medición (se congela con bomba o solenoides energizadas) |

---

## 6. Decisiones abiertas

1. Inflado a fondo (decidido el 10-11). El PI queda disponible con `-D INFLADO_PI` si se quiere una rampa.
2. Objetivo 180 mmHg, 90 s de inflado máximo y 30 s de purga máxima (provisionales).
3. Drivers: TIP122 o cambio a MOSFET/2N2222 (cambia K y el tiempo de inflado).
4. Medición periódica cada 15 min desde la portátil: no está hecha.
5. El botón manual de la bomba (`lib/bomba`, GPIO15) queda sin uso; GPIO15 es pin de arranque.

---

## 7. V7 — Causa de cada aborto (depuración)

V7 es V6 con la bomba a fondo y, además, la causa de cada aborto impresa en detalle. Entornos
`prueba_inflado_v7`, `portatil_v7` y `cuidador_v7` (mismas opciones que V6).

Cada aborto imprime una línea como esta:

```
#ABORTO medición 3 | motivo=sin_lecturas (el sensor (HX711) dejo de entregar lecturas) | estaba=inflando |
p=59.6 mmHg (max 59.6, objetivo 180, sobrepresion 250) | a los 13.6 s del inicio | lecturas: 150 guardadas,
0 descartadas | ultima lectura hace 600 ms | HX711 11 lecturas/s (seg. anterior) | bomba 255/255, purga cerrada,
pitutito bloqueado | batería 7.62 V (pin 1524 mV) | origen: …
```

| `motivo=` | Qué pasó | Código en EV_PRESION |
|---|---|---|
| `sobrepresion` | p > 250 mmHg o HX711 saturado | `PRES_ERR_SOBREPRESION` |
| `tiempo_inflado` | no llegó al objetivo en 90 s | `PRES_ERR_TIMEOUT_INFLADO` |
| `tiempo` | la medición completa pasó 180 s | `PRES_ERR_TIMEOUT_INFLADO` |
| `inflado_insuficiente` | cayó 20 mmHg bajo el máximo antes del objetivo | `PRES_ERR_INFLADO_INSUFICIENTE` |
| `comando` | botón del cuidador o `a` (lo dice `origen:`) | `PRES_ABORTADA` |
| `sin_lecturas` | 500 ms sin datos del HX711 | `PRES_ABORTADA` |
| `buffer_lleno` | 4000 muestras | `PRES_ABORTADA` |

Además, durante la medición se avisa cada lectura descartada (salto de más de 15 mmHg que no se repite) y
cada segundo con menos de 8 lecturas del HX711. Si los avisos aparecen justo al arrancar la bomba o al
conmutar una solenoide, el problema es de alimentación o de interferencia, no del algoritmo; la tensión de
batería en la línea del aborto ayuda a ver si el riel se hundió.

El motivo viaja en `resultado_presion_t.motivo` (antes `reservado`, sin cambio de layout) y el dashboard lo
muestra: "abortada: el sensor dejó de responder".
