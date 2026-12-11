/* Tests del empaquetado de bloques — pio test -e native -f test_bloques */
#include <unity.h>
#include <string.h>
#include "bloques.h"
#include "crc32.h"

void setUp(void) {}
void tearDown(void) {}

static void llenar_ecg(bloque_t *b)
{
    bloque_iniciar(b, FLUJO_ECG, ECG_FS_HZ, 42, 1758200000000ull, 2, FE_ECG_ADC_INTERNO, 7);
    for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(b, (int16_t)(1650 + i));
    bloque_cerrar(b);
}

void test_bloque_ecg_lleno_y_largo(void)
{
    bloque_t b;
    llenar_ecg(&b);
    TEST_ASSERT_TRUE(bloque_lleno(&b));
    TEST_ASSERT_FALSE(bloque_agregar_i16(&b, 0));
    TEST_ASSERT_EQUAL_UINT32(TAM_BLOQUE_ECG, bloque_largo(&b));
    TEST_ASSERT_EQUAL_INT16(1650 + 249, bloque_leer_i16(&b, 249));
}

void test_ida_y_vuelta_crc(void)
{
    bloque_t b;
    llenar_ecg(&b);
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, bloque_largo(&b)));
}

void test_corrupcion_detectada(void)
{
    bloque_t b;
    llenar_ecg(&b);
    b.datos[100] ^= 0x01;                          /* un bit del payload */
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, bloque_largo(&b)));
    llenar_ecg(&b);
    b.datos[8] ^= 0x01;                            /* un bit del seq */
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, bloque_largo(&b)));
}

void test_bloque_eventos_parcial(void)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_EVENTOS, 0, 3, 0, sizeof(evento_t), FE_NINGUNO, 7);
    evento_t e; memset(&e, 0, sizeof(e));
    e.id = 99; e.tipo = EV_FC; e.p.fc.fc_x10 = 725;
    TEST_ASSERT_TRUE(bloque_agregar_evento(&b, &e));
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_UINT32(TAM_CABECERA + 32, bloque_largo(&b));
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, bloque_largo(&b)));
    TEST_ASSERT_EQUAL_UINT16(725, bloque_leer_evento(&b, 0).p.fc.fc_x10);
}

/* ------------------------------------------------------------ presión y eventos */

void test_presion_negativos_y_parcial(void)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_PRESION, PRES_FS_HZ, 5, 1000, 4, FE_INA333_ADS, 7);
    const int32_t v[] = {-8388608, -1, 0, 1, 8388607, 2147483647};
    for (int i = 0; i < 6; i++) TEST_ASSERT_TRUE(bloque_agregar_i32(&b, v[i]));
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_UINT32(TAM_CABECERA + 6 * 4, bloque_largo(&b));
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, bloque_largo(&b)));
    for (int i = 0; i < 6; i++) TEST_ASSERT_EQUAL_INT32(v[i], bloque_leer_i32(&b, (uint16_t)i));
}

void test_eventos_llenos_miden_512(void)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_EVENTOS, 0, 1, 0, sizeof(evento_t), FE_NINGUNO, 7);
    evento_t e; memset(&e, 0, sizeof(e));
    for (int i = 0; i < EVT_POR_BLOQUE; i++) { e.id = (uint32_t)(i + 1); TEST_ASSERT_TRUE(bloque_agregar_evento(&b, &e)); }
    TEST_ASSERT_FALSE(bloque_agregar_evento(&b, &e));
    TEST_ASSERT_TRUE(bloque_lleno(&b));
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_UINT32(TAM_BLOQUE_EVT, bloque_largo(&b));
    TEST_ASSERT_EQUAL_UINT32(15, bloque_leer_evento(&b, 14).id);
}

void test_tipo_incorrecto_rechazado(void)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, 1, 0, 2, FE_ECG_ADC_INTERNO, 7);
    TEST_ASSERT_FALSE(bloque_agregar_i32(&b, 5));
    evento_t e; memset(&e, 0, sizeof(e));
    TEST_ASSERT_FALSE(bloque_agregar_evento(&b, &e));
    TEST_ASSERT_EQUAL_UINT32(TAM_CABECERA, bloque_largo(&b));
    /* bytes_item que no corresponde al flujo: no acepta nada */
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, 1, 0, 4, FE_ECG_ADC_INTERNO, 7);
    TEST_ASSERT_FALSE(bloque_agregar_i32(&b, 5));
    TEST_ASSERT_FALSE(bloque_agregar_i16(&b, 5));
}

void test_lectura_fuera_de_rango_da_cero(void)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, 1, 0, 2, FE_ECG_ADC_INTERNO, 7);
    bloque_agregar_i16(&b, 1234);
    TEST_ASSERT_EQUAL_INT16(1234, bloque_leer_i16(&b, 0));
    TEST_ASSERT_EQUAL_INT16(0, bloque_leer_i16(&b, 1));
    TEST_ASSERT_EQUAL_INT32(0, bloque_leer_i32(&b, 0));     /* tipo equivocado */
}

void test_cabecera_campos(void)
{
    bloque_t b;
    llenar_ecg(&b);
    bloque_marcar_calidad(&b, CAL_LEADS_OFF);
    bloque_marcar_calidad(&b, CAL_HUECO);
    const cabecera_bloque_t *c = bloque_cabecera_c(&b);
    TEST_ASSERT_EQUAL_HEX32(MAGIC_BLOQUE, c->magic);
    TEST_ASSERT_EQUAL_UINT32(42, c->seq);
    TEST_ASSERT_TRUE(c->t0_ms == 1758200000000ull);
    TEST_ASSERT_EQUAL_UINT16(7, c->sesion);
    TEST_ASSERT_EQUAL_UINT8(CAL_LEADS_OFF | CAL_HUECO, c->calidad);
    /* marcar después de cerrar invalida el CRC: hay que marcar antes de cerrar */
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, bloque_largo(&b)));
    bloque_cerrar(&b);
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, bloque_largo(&b)));
}

/* ------------------------------------------------------------ verificación */

void test_cerrar_dos_veces_da_el_mismo_crc(void)
{
    bloque_t b;
    llenar_ecg(&b);
    uint32_t c1 = bloque_cabecera_c(&b)->crc32;
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_HEX32(c1, bloque_cabecera_c(&b)->crc32);
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, bloque_largo(&b)));
}

void test_verificar_rechaza_cabeceras_malas(void)
{
    bloque_t b;
    llenar_ecg(&b);
    TEST_ASSERT_FALSE(bloque_verificar(NULL, 532));
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, 31));
    /* Cada campo estructural se prueba CON el CRC recalculado: así el rechazo
     * viene de la regla de estructura y no del CRC. */
    llenar_ecg(&b); bloque_cabecera(&b)->magic = 0x12345678u; bloque_cerrar(&b);
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, bloque_largo(&b)));
    llenar_ecg(&b); bloque_cabecera(&b)->version = FORMATO_VERSION + 1; bloque_cerrar(&b);
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, bloque_largo(&b)));
    llenar_ecg(&b); bloque_cabecera(&b)->flujo = FLUJO_N; bloque_cerrar(&b);
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, 532));
    llenar_ecg(&b); bloque_cabecera(&b)->bytes_item = 4; bloque_cabecera(&b)->n_items = 125; bloque_cerrar(&b);
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, 532));     /* ECG con ítems de 4 B */
}

void test_n_items_corrupto_no_lee_fuera(void)
{
    /* n_items = 60000 obligaría a leer 120 kB. Con el CRC recalculado sobre un
     * buffer grande, lo único que puede rechazarlo es la regla de capacidad; y en
     * el bloque normal, si se calculara el CRC antes de validar, AddressSanitizer
     * detendría el test con una lectura fuera del buffer. */
    bloque_t b;
    llenar_ecg(&b);
    bloque_cabecera(&b)->n_items = 60000;
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, sizeof(b.datos)));
    /* 251 ítems con CRC correcto: solo la regla de capacidad puede rechazarlo.
     * Importa porque el receptor copia el bloque a un bloque_t de 532 B. */
    static uint8_t grande[600];
    memset(grande, 0, sizeof(grande));
    llenar_ecg(&b);
    memcpy(grande, b.datos, sizeof(b.datos));
    cabecera_bloque_t c;
    memcpy(&c, grande, sizeof(c));
    c.n_items = ECG_MUESTRAS_POR_BLOQUE + 1;
    c.crc32 = 0;
    memcpy(grande, &c, sizeof(c));
    c.crc32 = crc32_calcular(grande, TAM_CABECERA + (size_t)c.n_items * 2);
    memcpy(grande, &c, sizeof(c));
    TEST_ASSERT_FALSE(bloque_verificar(grande, sizeof(grande)));
}

void test_bloque_incompleto_rechazado(void)
{
    /* Un bloque que llegó cortado (p. ej. falta un fragmento BLE) */
    bloque_t b;
    llenar_ecg(&b);
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, TAM_BLOQUE_ECG - 1));
    TEST_ASSERT_FALSE(bloque_verificar(b.datos, 32 + 240));
}

void test_relleno_de_la_sd_aceptado(void)
{
    /* En la SD cada bloque ocupa su casilla fija: el relleno se acepta */
    bloque_t b;
    memset(b.datos, 0xAA, sizeof(b.datos));        /* basura de un uso anterior */
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, 9, 0, 2, FE_ECG_ADC_INTERNO, 7);
    for (int i = 0; i < 100; i++) bloque_agregar_i16(&b, (int16_t)i);
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_UINT32(TAM_CABECERA + 200, bloque_largo(&b));
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, TAM_BLOQUE_ECG));
    for (size_t i = bloque_largo(&b); i < TAM_BLOQUE_ECG; i++) TEST_ASSERT_EQUAL_UINT8(0, b.datos[i]);
}

void test_bloque_en_direccion_impar(void)
{
    /* El bloque puede estar en cualquier dirección (p. ej. dentro de un buffer de
     * reensamblado BLE). Con -fsanitize=alignment, un acceso casteado desalineado
     * detiene el test aquí mismo, como lo haría el Xtensa. */
    CT_STATIC_ASSERT(alignof(bloque_t) == 1, "bloque_t no debe exigir alineación");
    static uint8_t buf[sizeof(bloque_t) + 8];
    for (int off = 1; off < 4; off++) {
        bloque_t *b = (bloque_t *)(buf + off);
        bloque_iniciar(b, FLUJO_PRESION, PRES_FS_HZ, 77, 123456789ull, 4, FE_INA333_ADS, 3);
        for (int i = 0; i < PRES_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i32(b, i * 1000 - 50000);
        bloque_cerrar(b);
        TEST_ASSERT_TRUE(bloque_verificar(b->datos, bloque_largo(b)));
        TEST_ASSERT_EQUAL_INT32(124 * 1000 - 50000, bloque_leer_i32(b, 124));
        TEST_ASSERT_EQUAL_UINT32(77, bloque_cabecera_c(b)->seq);
    }
}

void test_detector_mide_128_y_acepta_12_items(void)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_DETECTOR, ECG_FS_HZ, 7, 7000, sizeof(det_item_t), FE_ECG_ADC_INTERNO, 1);
    det_item_t d; memset(&d, 0, sizeof d);
    d.resumen.tipo = DET_RESUMEN; d.resumen.fc_x10 = 723;
    TEST_ASSERT_TRUE(bloque_agregar_det(&b, &d));
    for (int i = 1; i < DET_ITEMS_POR_BLOQUE; i++) {
        memset(&d, 0, sizeof d);
        d.candidato.tipo = DET_CANDIDATO; d.candidato.pos = (int16_t)(i * 20 - 60); d.candidato.corr_x1000 = -2000;
        TEST_ASSERT_TRUE(bloque_agregar_det(&b, &d));
    }
    TEST_ASSERT_FALSE(bloque_agregar_det(&b, &d));                   /* el 13.º no cabe */
    TEST_ASSERT_FALSE(bloque_agregar_i16(&b, 5));                    /* tipo equivocado */
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_UINT32(TAM_BLOQUE_DET, bloque_largo(&b));
    TEST_ASSERT_TRUE(bloque_verificar(b.datos, bloque_largo(&b)));
    TEST_ASSERT_EQUAL_UINT16(723, bloque_leer_det(&b, 0).resumen.fc_x10);
    TEST_ASSERT_EQUAL_INT16(-40, bloque_leer_det(&b, 1).candidato.pos);  /* negativas se conservan */
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_bloque_ecg_lleno_y_largo);
    RUN_TEST(test_ida_y_vuelta_crc);
    RUN_TEST(test_corrupcion_detectada);
    RUN_TEST(test_bloque_eventos_parcial);
    RUN_TEST(test_presion_negativos_y_parcial);
    RUN_TEST(test_eventos_llenos_miden_512);
    RUN_TEST(test_tipo_incorrecto_rechazado);
    RUN_TEST(test_lectura_fuera_de_rango_da_cero);
    RUN_TEST(test_cabecera_campos);
    RUN_TEST(test_cerrar_dos_veces_da_el_mismo_crc);
    RUN_TEST(test_verificar_rechaza_cabeceras_malas);
    RUN_TEST(test_n_items_corrupto_no_lee_fuera);
    RUN_TEST(test_bloque_incompleto_rechazado);
    RUN_TEST(test_relleno_de_la_sd_aceptado);
    RUN_TEST(test_bloque_en_direccion_impar);
    RUN_TEST(test_detector_mide_128_y_acepta_12_items);
    return UNITY_END();
}
