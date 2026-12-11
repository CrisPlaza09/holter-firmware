#pragma once
/* ble_cuidador.h — Central BLE del nodo cuidador (ARQUITECTURA §9).
 * Escanea buscando UUID_SERVICIO_HOLTER, se conecta sola, negocia MTU,
 * se suscribe a DATOS, VIVO y ALARMA, reensambla los bloques fragmentados,
 * verifica el CRC y entrega todo por la cola de salida. Si se pierde la
 * conexión vuelve a escanear. Al conectar envía la hora (si la conoce). */
#include <stdint.h>
#include <stdbool.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

typedef struct {
    QueueHandle_t salida;     /* msg_puente_t hacia el servidor web      */
    QueueHandle_t comandos;   /* cmd_portatil_t desde el servidor web    */
} ble_cuidador_colas_t;

typedef struct {
    bool     conectado;
    uint32_t bloques_ok;
    uint32_t errores_crc;
    uint32_t bloques_perdidos;   /* saltos en el seq de ECG */
    uint32_t bytes_rx;
} ble_cuidador_estado_t;

void ble_cuidador_iniciar(const ble_cuidador_colas_t *colas);
ble_cuidador_estado_t ble_cuidador_estado(void);
