#pragma once
/* config_portatil.h — Configuración central del dispositivo portátil.
 * Pines (hardware-decisions), tareas (ARQUITECTURA §12), tamaños y opciones.
 * Las opciones de compilación se eligen en platformio.ini (build_flags). */

/* ---------- Fuente de ECG (elegir una en platformio.ini) ---------- */
#if !defined(FUENTE_ECG_ADC_INTERNO) && !defined(FUENTE_ECG_SINTETICA) && !defined(FUENTE_ECG_ADS1115)
#define FUENTE_ECG_ADC_INTERNO          /* por defecto: AD8232 → GPIO34 */
#endif

/* ---------- Pines: lib/config/pines_portatil.h (protoboard o -D MAPA_PCB) ---------- */
#include "pines_portatil.h"
#define PIN_ECG_ADC          PIN_ECG
#define PIN_ALARMA           PIN_VIBRADOR
#define PIN_HX711_DT         PIN_HX_DT
#define PIN_HX711_SCK        PIN_HX_SCK
#define PIN_BATERIA_ADC      PIN_BATERIA
#define PIN_VALVULA          PIN_PURGA     /* normalmente abierta */
#define PIN_I2C_SDA          PIN_SDA       /* OLED SSD1306 0x3C, único dispositivo del bus */
#define PIN_I2C_SCL          PIN_SCL

/* ---------- ADC interno ---------- */
#define ADC_MV_MIN_VALIDO    150  /* rango útil con atenuación de 11 dB */
#define ADC_MV_MAX_VALIDO    3100

/* ---------- Tareas: núcleo, prioridad, stack (bytes) ---------- */
#define NUCLEO_TIEMPO_REAL   1
#define NUCLEO_COMMS         0

#define PRIO_SAFETY          24
#define PRIO_ACQ             23
#define PRIO_BP              21
#define PRIO_DSP             20
#define PRIO_LOGGER          10
#define PRIO_COMMS           5
#define PRIO_HOUSEKEEPING    6

#define STACK_ACQ            4096
#define STACK_DSP            6144
#define STACK_BP             4096
#define STACK_LOGGER         6144   /* FatFs arma los nombres largos en el stack (~0,5 KB) */
#define STACK_COMMS          6144
#define STACK_SAFETY         3072
#define STACK_HOUSEKEEPING   3072

/* ---------- Colas y buffers ---------- */
#define LARGO_COLA_MUESTRAS  64   /* ≈ 0,25 s de ECG */
#define LARGO_COLA_BLOQUES   16
#define LARGO_COLA_EVENTOS   32
#define LARGO_COLA_ALARMAS   8
#define LARGO_COLA_CONFIRM   8
#define N_POOL_BLOQUES       16   /* 16 × 532 B ≈ 8,5 KB */

/* ---------- microSD (lib/logger, lib/almacen) ---------- */
#define SD_PUNTO_MONTAJE     "/sd"
#define SD_FRECUENCIA_HZ     4000000  /* 4 MHz: holgado para cables de protoboard; la tasa
                                         media necesaria es ~0,7 kB/s */
#define SD_MAX_ARCHIVOS      6        /* 4 flujos + SESION.BIN + lectura del histórico */
#define SD_REINTENTO_MS      5000     /* volver a montar tras una falla */

/* ---------- Eventos ---------- */
#define EVT_FLUSH_MS         10000   /* cerrar bloque de eventos incompleto */

/* ---------- Presión (V5: inflado manual, lib/medicion_pa y lib/fsm_presion) ---------- */
#define PRESION_INTERVALO_S      0      /* 0 = manual (sesion_meta_t); 900 con la bomba */
#define PRESION_SOBREPRESION_X10 2500   /* 250 mmHg (fsm_presion: p_sobre) */
#define PRESION_INFLADO_MAX_S    180    /* fsm_presion: t_max_ms */

/* ---------- Energía (V5: lib/bateria) ---------- */
#define BATERIA_RELACION_DIVISOR 5.0f   /* (30 k + 7,5 k) / 7,5 k; recalibrar con multímetro */
#define BATERIA_MV_VACIA         6000
#define BATERIA_MV_LLENA         8400

/* ---------- Depuración ---------- */
#define SERIAL_BAUDIOS       921600
/* -D DEPURAR_TELEPLOT en platformio.ini imprime ecg/bp/latidos para Teleplot */
