# Holter G11 — Continuidad V12.1: firmware final de la portátil (04-12-2026)

**V12.1** (la vigente) = V12 con `lib/fsm_presion`, `lib/fc` y la CPU como en V11.9 (ver §2 y §5). El
equipo se presenta por serie como `#Holter V12.1`. La primera prueba de 20 min (`caracterizacion/c20_v12`)
se hizo con la **V12** (confirmación del objetivo con 3 lecturas); las siguientes, con la V12.1.

Proyecto II, IEE2913 (PUC), Grupo 11 · Firmware: Cristóbal Plaza (Cris). Reemplaza a `CONTINUAR_V7_2.md`
como documento vigente (ese queda como historia de V7–V11.8).

## 1. Punto de partida
V11.9 = `portatil_pcb` (portatil_v7 con `-D MAPA_PCB`), **probada en la PCB** y funcionando. Se conserva
intacta (`src/portatil_v7`, entorno `portatil_pcb`) para comparar.

## 2. Qué hay en V12 (`src/portatil_v12`, entorno `portatil_final`)

| Tema | Requisito | Qué se hizo | Dónde |
|---|---|---|---|
| LED de alarma | ALM | El motor vibrador se reemplazó por un LED en el mismo GPIO (13 en la PCB). Doble destello (150 ms on, 150 off, 150 on, cada 2 s) mientras haya una alarma activa sin confirmar; se apaga al desactivarse o confirmarse. Parpadea también durante la medición de presión | `lib/aviso`, `test_aviso` |
| Presión automática | PRE, MON | La primera medición es manual; después, una cada 60 min desde que empieza la última; una manual reinicia la cuenta; reintento a los 5 min si una automática falla; con batería baja se salta (y se publica como "sin medición: batería baja"). Tras reiniciar el equipo vuelve a hacer falta una manual | `lib/agenda_pa`, `test_agenda_pa` |
| Alarmas técnicas de presión | ALM-3 | Alarma de **falla neumática** (bit `VIVO_TEC_FALLA_NEUMATICA` 0x40, prioridad media, aviso de 30 s como la caída). El código del evento dice cuál: sobrepresión (aborto por sobrepresión), falla de bomba (no llega a 160 en 120 s), falla de válvula (la medición supera el tiempo total, o la purga termina por tiempo con presión) | `lib/alarmas`, `lib/cadena`, `lib/neumatica`, `lib/fsm_presion` |
| Pérdida prolongada de comunicación | ALM-3 | La portátil no la emite (trabaja desconectada a propósito). El cuidador informa `sin_ble_s` y la página muestra la alarma técnica pasados 30 min sin enlace | `src/cuidador_v7`, `data/app.js` |
| Apagado seguro | PWR-6, EMB-5 | Batería < 6,40 V (sin carga) durante 30 s → alarma alta `AL_BATERIA_CRITICA` → aborta y purga → `EST_APAGADO_SEGURO` → cierra la microSD → mensaje 15 s en la OLED → bomba y solenoides sin energía → deep sleep (vuelve con RESET). Lecturas < 5,0 V se toman como desconocidas (no apagan por un divisor suelto). Con batería baja (7,0 V) no se inicia ninguna medición. `-D SIN_APAGADO_SEGURO` deja solo la alarma; `Z` por serie lo simula | `lib/bateria`, `lib/estado`, `lib/alarmas`, `atender_apagado()` |
| Presión | PRE | `lib/fsm_presion` igual a V11.9 salvo el límite de inflado de 120 s (falla de bomba) y los motivos 9 y 10. La confirmación del objetivo con 3 lecturas se probó y se **revirtió** el 04-12: en la PCB provocaba abortos por "caída de presión al inflar" (la bomba se corta en la primera lectura ≥ 160 y, mientras la FSM esperaba confirmar, la presión que ve el sensor bajaba) | `lib/fsm_presion` |
| FC y CPU | ECG-4, PWR-7 | **Sin cambios respecto de V11.9** (certificados en la PCB): `lib/fc` con `FC_TOLERANCIA = 0,20` y la CPU a 240 MHz. Se evaluó un criterio nuevo de RR y el paso a 80 MHz, pero se dejaron fuera a pedido (04-12) para no tocar lo que ya funciona; ver §5 | — |
| Página | MON-2 | Curva de presión más grande (240–360 px de alto, panel a dos columnas en pantallas anchas); próxima medición automática aproximada; tiempo estimado para completar el histórico en el reporte; nombres de las alarmas nuevas | `data/`, `probar_v12.js` |
| Caracterización | PWR-7 y otros | La línea por segundo agrega LED (ms), válvulas, agenda, CPU y la máscara de alarmas técnicas; `tools/caracterizar.py` las lee | `docs/GUIA_CARACTERIZACION.md` |

`contratos.h`: sin cambio de layout. Se agregaron `VIVO_TEC_FALLA_NEUMATICA` (0x40) y los significados de
`AL_SOBREPRESION`, `AL_FALLA_BOMBA`, `AL_FALLA_VALVULA` y `AL_BATERIA_CRITICA`; `fp_motivo_t` suma
`FP_MOTIVO_BATERIA_BAJA` (9) y `FP_MOTIVO_APAGADO` (10) al final. **La página (`data/`) se sube junto con
la portátil V12** (una página vieja no conoce los bits 0x20 y 0x40).

## 3. Evidencia (verificado en el PC el 04-12-2026; la placa falta)

- 315 tests nativos sin fallas (V11.9: 293). Nuevos: `test_aviso` (3), `test_agenda_pa` (7) y casos V12
  en `test_alarmas`, `test_cadena`, `test_bateria` y `test_neumatica`.
- Pruebas de la página: 171 verificaciones correctas (`npm test`, incluye `probar_v12.js`).
- Compilan `portatil_v12` (con y sin `SIN_APAGADO_SEGURO`, con `PA_INTERVALO_MIN=8`):
  720,5 KiB de flash, 109,2 KiB de RAM estática; `portatil_v7` y `cuidador_v7` siguen compilando.


## 4. Qué probar en la placa (antes de dar V12 por cerrada)
1. `b`: tensión de batería contra el multímetro (si no coincide, `BAT_GANANCIA` o `SIN_APAGADO_SEGURO`).
2. LED: soltar un electrodo → doble destello a los ~5 s; confirmar en la página → se apaga.
3. Agenda (`portatil_final_prueba`): `g` dice "desarmada"; medir a mano; a los 8 min, automática.
4. Falla de bomba: brazalete desconectado de la manguera (fuga) → a los 120 s aborta y da "Falla de bomba".
5. Apagado: `Z` → a los ~30 s, purga, OLED "APAGADO SEGURO", deep sleep; RESET vuelve.
6. Cuidador apagado > 30 min → la página muestra "Sin comunicación…" (o probar con `SIN_COM_S` menor).
7. La caracterización de 20 min (`GUIA_CARACTERIZACION.md`): lazo dentro de 4 ms, histórico al día.

## 5. Lo que queda
- **Procesamiento offline (OFF-1…6)**: herramienta de PC (`tools/offline/`) con reconstrucción, filtrado de
  fase cero justificado, detección offline, segmentos malos, gráficos y resumen. No está hecha.
- `EST_FALLA` sigue sin uso (las fallas técnicas son alarmas; la crítica es el apagado seguro).
- Umbrales a verificar con datos: v_crítico 6,40 V (curva de descarga), 120 s de inflado (con la bomba a 160),
  30 min sin comunicación, tiempos del LED. Todos son decisiones de diseño o estimaciones marcadas en el código.
- Energía y autonomía (PWR-7): corrientes por estado con los multímetros (`GUIA_CARACTERIZACION.md`).
- Calibración de la presión (pares del protocolo §3.4 de `CONTINUAR_V7_2.md`) y la del divisor de batería.
- Evaluado y NO incluido (04-12, decisión de no tocar lo certificado):
  - Criterio de RR por clase de error (perdido ≥ 1,5·mediana; doble detección = dos RR cortos que suman la
    mediana; corto sin pareja < 0,6·mediana). Con `tools/analisis/fc_harness.cpp` sobre divisor_01,
    sin_divisor_02, respiracion_02, movimiento_02 y caminar_01, los segundos con |error| > 2 lpm contra la
    media de los RR reales pasaban de 63 a 0 (latidos reales) y de 87 a 73 (8 % perdidos y 6 % dobles
    inyectados, una semilla). Queda como propuesta (TEMAS_PENDIENTES §12.1) si se quiere más adelante.
  - CPU a 80 MHz: medir primero con la caracterización (comparar con `FCPU=80000000L`).
- Cierre del repositorio: archivar entornos y carpetas viejas (V5, V6, bancos). Preguntar antes de borrar.
