/* Tests del registro en archivos (lib/almacen) — pio test -e native -f test_almacen
 *
 * Usan una carpeta temporal del PC en lugar de la SD: almacen trabaja con fopen/fwrite/fsync,
 * que en la ESP32 escriben en la tarjeta montada en /sd. Los cortes de energía se simulan
 * recortando y dañando los archivos como quedarían en la tarjeta. */
#include <unity.h>
#include <string.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "almacen.h"
#include "crc32.h"

namespace fs = std::filesystem;

static fs::path RAIZ;
static std::string RAIZ_S;
static almacen_t A;
static int contador_carpetas = 0;

void setUp(void)
{
    RAIZ = fs::temp_directory_path() / ("holter_almacen_" + std::to_string(contador_carpetas++) + "_" +
                                         std::to_string((long)fs::file_time_type::clock::now().time_since_epoch().count()));
    fs::create_directories(RAIZ);
    RAIZ_S = RAIZ.string();
}

void tearDown(void)
{
    almacen_cerrar(&A);
    std::error_code ec;
    fs::remove_all(RAIZ, ec);
}

/* ------------------------------------------------------------ ayudas */

static almacen_config_t config(uint32_t salto = ALMACEN_SALTO_REINICIO)
{
    almacen_config_t c = almacen_config_defecto(RAIZ_S.c_str());
    c.salto_reinicio = salto;
    c.salto_evt = salto ? ALMACEN_SALTO_EVT : 0;
    c.salto_id = salto ? ALMACEN_SALTO_ID : 0;
    return c;
}

static int abrir(int sesion, uint32_t salto = ALMACEN_SALTO_REINICIO)
{
    almacen_config_t c = config(salto);
    return almacen_abrir(&A, &c, sesion);
}

static bloque_t ecg(uint32_t seq, uint16_t sesion = 1)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, seq, 1000ull * seq, 2, FE_ECG_ADC_INTERNO, sesion);
    for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(&b, (int16_t)(seq * 7 + i));
    bloque_cerrar(&b);
    return b;
}

static bloque_t det(uint32_t seq, uint16_t sesion = 1)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_DETECTOR, ECG_FS_HZ, seq, 1000ull * seq, sizeof(det_item_t), FE_ECG_ADC_INTERNO, sesion);
    det_item_t d;
    memset(&d, 0, sizeof d);
    d.resumen.tipo = DET_RESUMEN;
    d.resumen.fc_x10 = (uint16_t)(700 + seq % 50);
    bloque_agregar_det(&b, &d);
    for (uint32_t k = 0; k < seq % 3; k++) {                       /* 0 a 2 candidatos */
        memset(&d, 0, sizeof d);
        d.candidato.tipo = DET_CANDIDATO;
        d.candidato.decision = 6;
        d.candidato.pos = (int16_t)(50 * k);
        bloque_agregar_det(&b, &d);
    }
    bloque_cerrar(&b);
    return b;
}

static bloque_t evt(uint32_t seq, uint32_t id0, int n, uint16_t sesion = 1)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_EVENTOS, 0, seq, 0, sizeof(evento_t), FE_NINGUNO, sesion);
    for (int i = 0; i < n; i++) {
        evento_t e;
        memset(&e, 0, sizeof e);
        e.id = id0 + (uint32_t)i;
        e.tipo = EV_ALARMA;
        bloque_agregar_evento(&b, &e);
    }
    bloque_cerrar(&b);
    return b;
}

static void escribir_ok(const bloque_t &b)
{
    const int r = almacen_escribir(&A, &b);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ALM_OK, r, almacen_error_texto(r));
}

static fs::path archivo(const char *nombre, int sesion = 1)
{
    char carpeta[8];
    snprintf(carpeta, sizeof carpeta, "S%04d", sesion);
    return RAIZ / carpeta / nombre;
}

static uintmax_t tam(const char *nombre, int sesion = 1) { return fs::file_size(archivo(nombre, sesion)); }

static void leer_igual(uint8_t flujo, const bloque_t &esperado)
{
    bloque_t b;
    const uint32_t seq = bloque_cabecera_c(&esperado)->seq;
    const int r = almacen_leer(&A, flujo, seq, &b);
    TEST_ASSERT_EQUAL_INT_MESSAGE(ALM_OK, r, almacen_error_texto(r));
    TEST_ASSERT_EQUAL_MEMORY(esperado.datos, b.datos, bloque_largo(&esperado));
}

static void leer_falla(uint8_t flujo, uint32_t seq)
{
    bloque_t b;
    TEST_ASSERT_EQUAL_INT(ALM_ERR_NO_DISPONIBLE, almacen_leer(&A, flujo, seq, &b));
}

/* Modifica bytes de un archivo en una posición */
static void danar(const fs::path &p, uintmax_t pos, uint8_t valor)
{
    std::fstream f(p, std::ios::in | std::ios::out | std::ios::binary);
    f.seekp((std::streamoff)pos);
    f.put((char)valor);
}

/* ------------------------------------------------------------ sesiones */

void test_sesion_nueva_crea_carpeta_y_metadatos(void)
{
    sesion_meta_t m;
    memset(&m, 0, sizeof m);
    m.intervalo_presion_s = 900;
    almacen_config_t c = config();
    c.meta = &m;
    TEST_ASSERT_EQUAL_INT(ALM_OK, almacen_abrir(&A, &c, ALMACEN_SESION_NUEVA));
    TEST_ASSERT_EQUAL_UINT16(1, almacen_sesion(&A));
    TEST_ASSERT_TRUE(A.sesion_creada);
    TEST_ASSERT_FALSE(A.continua);
    TEST_ASSERT_EQUAL_UINT32(0, almacen_seq_siguiente(&A, FLUJO_ECG));
    TEST_ASSERT_EQUAL_UINT32(0, almacen_id_evento_base(&A));

    TEST_ASSERT_EQUAL_UINT32(sizeof(sesion_meta_t), tam("SESION.BIN"));
    sesion_meta_t leido;
    std::ifstream f(archivo("SESION.BIN"), std::ios::binary);
    f.read((char *)&leido, sizeof leido);
    TEST_ASSERT_EQUAL_HEX32(MAGIC_BLOQUE, leido.magic);
    TEST_ASSERT_EQUAL_UINT16(1, leido.sesion);
    TEST_ASSERT_EQUAL_UINT16(900, leido.intervalo_presion_s);
    const uint32_t crc = leido.crc32;
    leido.crc32 = 0;
    TEST_ASSERT_EQUAL_HEX32(crc32_calcular(&leido, sizeof leido), crc);

    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_INT(ALM_OK, abrir(ALMACEN_SESION_NUEVA));
    TEST_ASSERT_EQUAL_UINT16(2, almacen_sesion(&A));
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_INT(ALM_OK, abrir(ALMACEN_SESION_ULTIMA));      /* continúa la mayor */
    TEST_ASSERT_EQUAL_UINT16(2, almacen_sesion(&A));
    TEST_ASSERT_FALSE(A.sesion_creada);
    TEST_ASSERT_FALSE(A.continua);                                    /* estaba vacía */
}

void test_sesion_pedida_por_numero(void)
{
    TEST_ASSERT_EQUAL_INT(ALM_OK, abrir(5));                           /* no existe: se crea */
    TEST_ASSERT_EQUAL_UINT16(5, almacen_sesion(&A));
    TEST_ASSERT_TRUE(fs::exists(archivo("SESION.BIN", 5)));
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_INT(ALM_OK, abrir(ALMACEN_SESION_NUEVA));
    TEST_ASSERT_EQUAL_UINT16(6, almacen_sesion(&A));
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_SESIONES, abrir(ALMACEN_SESION_MAX + 1));
}

void test_raiz_inexistente_es_error_de_es(void)
{
    const std::string raiz = RAIZ_S + "/no_existe";                   /* debe vivir mientras se use */
    almacen_config_t c = almacen_config_defecto(raiz.c_str());
    TEST_ASSERT_EQUAL_INT(ALM_ERR_ES, almacen_abrir(&A, &c, ALMACEN_SESION_ULTIMA));
    TEST_ASSERT_FALSE(A.abierto);
    bloque_t b = ecg(0);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_CERRADO, almacen_escribir(&A, &b));
}

void test_raiz_demasiado_larga_no_se_trunca(void)
{
    const std::string raiz = RAIZ_S + "/" + std::string(ALMACEN_RUTA_MAX, 'x');
    almacen_config_t c = almacen_config_defecto(raiz.c_str());
    TEST_ASSERT_NOT_EQUAL(ALM_OK, almacen_abrir(&A, &c, ALMACEN_SESION_NUEVA));
    TEST_ASSERT_FALSE(A.abierto);
}

/* ------------------------------------------------------------ escritura y lectura */

void test_escribe_casillas_fijas_y_lee_lo_sincronizado(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = 0; s < 25; s++) { escribir_ok(ecg(s)); escribir_ok(det(s)); }
    /* Se sincronizó con el ECG 9 y el 19: hasta el seq 19 se puede leer, del 20 en adelante no */
    TEST_ASSERT_EQUAL_UINT32(2, almacen_estadisticas(&A)->sincronizaciones);
    leer_igual(FLUJO_ECG, ecg(0));
    leer_igual(FLUJO_ECG, ecg(18));
    leer_igual(FLUJO_DETECTOR, det(18));          /* el DET 19 se escribe después del ECG 19 */
    leer_falla(FLUJO_ECG, 20);
    leer_falla(FLUJO_DETECTOR, 19);
    TEST_ASSERT_EQUAL_INT(ALM_OK, almacen_sincronizar(&A));
    for (uint32_t s = 0; s < 25; s++) { leer_igual(FLUJO_ECG, ecg(s)); leer_igual(FLUJO_DETECTOR, det(s)); }
    leer_falla(FLUJO_ECG, 25);                    /* todavía no existe */
    escribir_ok(ecg(25));                         /* se sigue escribiendo después de leer */
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_UINT32(26 * TAM_BLOQUE_ECG, tam("ECG00000.BIN"));
    TEST_ASSERT_EQUAL_UINT32(25 * TAM_BLOQUE_DET, tam("DET00000.BIN"));
    TEST_ASSERT_EQUAL_UINT32(26, almacen_estadisticas(&A)->escritos[FLUJO_ECG]);
}

void test_el_relleno_de_un_bloque_parcial_queda_en_cero(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    escribir_ok(evt(0, 1, 2));                    /* 32 + 2·32 = 96 B útiles en una casilla de 512 */
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_UINT32(TAM_BLOQUE_EVT, tam("EVT00000.BIN"));
    std::ifstream f(archivo("EVT00000.BIN"), std::ios::binary);
    std::vector<char> v(TAM_BLOQUE_EVT);
    f.read(v.data(), TAM_BLOQUE_EVT);
    for (size_t i = 96; i < TAM_BLOQUE_EVT; i++) TEST_ASSERT_EQUAL_INT8(0, v[i]);
}

void test_los_eventos_se_sincronizan_de_inmediato(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = 0; s < 3; s++) escribir_ok(ecg(s));
    leer_falla(FLUJO_ECG, 0);
    escribir_ok(evt(0, 1, 1));                    /* p. ej. una alarma: f_sync de todo */
    leer_igual(FLUJO_EVENTOS, evt(0, 1, 1));
    leer_igual(FLUJO_ECG, ecg(2));
}

void test_un_hueco_queda_en_cero_y_se_lee_como_faltante(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    escribir_ok(ecg(0));
    escribir_ok(ecg(1));
    escribir_ok(ecg(5));                          /* se perdieron 2, 3 y 4 (p. ej. pool agotado) */
    TEST_ASSERT_EQUAL_UINT32(3, almacen_estadisticas(&A)->casillas_relleno);
    almacen_sincronizar(&A);
    leer_igual(FLUJO_ECG, ecg(1));
    leer_falla(FLUJO_ECG, 3);
    leer_igual(FLUJO_ECG, ecg(5));
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_UINT32(6 * TAM_BLOQUE_ECG, tam("ECG00000.BIN"));
    std::ifstream f(archivo("ECG00000.BIN"), std::ios::binary);
    std::vector<char> v(3 * TAM_BLOQUE_ECG);
    f.seekg(2 * TAM_BLOQUE_ECG);
    f.read(v.data(), (std::streamsize)v.size());
    for (char c : v) TEST_ASSERT_EQUAL_INT8(0, c);
}

void test_rechaza_atrasado_otra_sesion_y_corrupto(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    escribir_ok(ecg(3));
    bloque_t b = ecg(3);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_SEQ, almacen_escribir(&A, &b));     /* nunca se sobrescribe */
    b = ecg(2);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_SEQ, almacen_escribir(&A, &b));
    b = ecg(4, 99);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_SESION, almacen_escribir(&A, &b));
    b = ecg(4);
    b.datos[100] ^= 1;
    TEST_ASSERT_EQUAL_INT(ALM_ERR_BLOQUE, almacen_escribir(&A, &b));
    b = ecg(4 + ALMACEN_ADELANTO_MAX + 1);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_SEQ, almacen_escribir(&A, &b));
    TEST_ASSERT_EQUAL_UINT32(5, almacen_estadisticas(&A)->rechazados);
    escribir_ok(ecg(4));                          /* el rechazo no deja nada a medias */
}

void test_cambia_de_archivo_cada_hora(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = BLOQUES_POR_ARCHIVO - 2; s < BLOQUES_POR_ARCHIVO + 2; s++) escribir_ok(ecg(s));
    TEST_ASSERT_EQUAL_UINT32(BLOQUES_POR_ARCHIVO - 2, almacen_estadisticas(&A)->casillas_relleno);
    almacen_sincronizar(&A);
    leer_igual(FLUJO_ECG, ecg(BLOQUES_POR_ARCHIVO - 1));             /* archivo anterior, ya completo */
    leer_igual(FLUJO_ECG, ecg(BLOQUES_POR_ARCHIVO));                 /* archivo en escritura */
    leer_igual(FLUJO_ECG, ecg(BLOQUES_POR_ARCHIVO - 2));
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_UINT32(BLOQUES_POR_ARCHIVO * TAM_BLOQUE_ECG, tam("ECG00000.BIN"));
    TEST_ASSERT_EQUAL_UINT32(2 * TAM_BLOQUE_ECG, tam("ECG00001.BIN"));
}

/* ------------------------------------------------------------ cortes y recuperación */

void test_recupera_tras_un_corte_y_salta_seq(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = 0; s < 23; s++) {
        escribir_ok(ecg(s));
        escribir_ok(det(s));
        if (s == 5) escribir_ok(evt(0, 1, 3));    /* eventos con id 1, 2 y 3 */
    }
    almacen_cerrar(&A);
    /* Corte: la tarjeta quedó con el tamaño de la sincronización del ECG 19 más medio bloque
     * escrito durante el corte, y el bloque 19 dañado */
    fs::resize_file(archivo("ECG00000.BIN"), 20 * TAM_BLOQUE_ECG + 300);
    fs::resize_file(archivo("DET00000.BIN"), 20 * TAM_BLOQUE_DET);
    danar(archivo("ECG00000.BIN"), 19 * TAM_BLOQUE_ECG + 200, 0x55);

    TEST_ASSERT_EQUAL_INT(ALM_OK, abrir(ALMACEN_SESION_ULTIMA));
    TEST_ASSERT_EQUAL_UINT16(1, almacen_sesion(&A));
    TEST_ASSERT_TRUE(A.continua);
    /* Último válido: ECG 18, DET 19 → ambos siguen en 19 + 1 + 60 = 80 */
    TEST_ASSERT_EQUAL_UINT32(80, almacen_seq_siguiente(&A, FLUJO_ECG));
    TEST_ASSERT_EQUAL_UINT32(80, almacen_seq_siguiente(&A, FLUJO_DETECTOR));
    TEST_ASSERT_EQUAL_UINT32(0 + 1 + ALMACEN_SALTO_EVT, almacen_seq_siguiente(&A, FLUJO_EVENTOS));
    TEST_ASSERT_EQUAL_UINT32(3 + ALMACEN_SALTO_ID, almacen_id_evento_base(&A));
    TEST_ASSERT_EQUAL_UINT32(1, almacen_estadisticas(&A)->descartados_recuperacion);

    leer_igual(FLUJO_ECG, ecg(18));               /* lo recuperado se puede leer de inmediato */
    leer_falla(FLUJO_ECG, 19);
    leer_igual(FLUJO_EVENTOS, evt(0, 1, 3));

    bloque_t b = ecg(70);
    TEST_ASSERT_EQUAL_INT(ALM_ERR_SEQ, almacen_escribir(&A, &b));     /* dentro del salto: rechazado */
    escribir_ok(ecg(80));
    escribir_ok(det(80));
    almacen_cerrar(&A);
    TEST_ASSERT_EQUAL_UINT32(81 * TAM_BLOQUE_ECG, tam("ECG00000.BIN"));
    TEST_ASSERT_EQUAL_UINT32(81 * TAM_BLOQUE_DET, tam("DET00000.BIN"));

    abrir(ALMACEN_SESION_ULTIMA);                 /* el bloque dañado quedó en cero, no "a medias" */
    leer_falla(FLUJO_ECG, 19);
    leer_igual(FLUJO_ECG, ecg(18));
    leer_igual(FLUJO_ECG, ecg(80));
    TEST_ASSERT_EQUAL_UINT32(141, almacen_seq_siguiente(&A, FLUJO_ECG));
}

void test_sin_casillas_validas_retrocede_al_archivo_anterior(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = BLOQUES_POR_ARCHIVO - 3; s < BLOQUES_POR_ARCHIVO + 2; s++) escribir_ok(ecg(s));
    almacen_cerrar(&A);
    for (int k = 0; k < 2; k++) danar(archivo("ECG00001.BIN"), (uintmax_t)k * TAM_BLOQUE_ECG + 40, 0xAA);

    abrir(ALMACEN_SESION_ULTIMA);
    const uint32_t sig = BLOQUES_POR_ARCHIVO + ALMACEN_SALTO_REINICIO;   /* 3599 + 1 + 60 */
    TEST_ASSERT_EQUAL_UINT32(sig, almacen_seq_siguiente(&A, FLUJO_ECG));
    escribir_ok(ecg(sig));
    almacen_sincronizar(&A);
    leer_falla(FLUJO_ECG, BLOQUES_POR_ARCHIVO);    /* la basura del archivo 1 quedó en cero */
    leer_igual(FLUJO_ECG, ecg(BLOQUES_POR_ARCHIVO - 1));
    leer_igual(FLUJO_ECG, ecg(sig));
}

void test_archivos_sin_nada_valido_no_reusan_seq(void)
{
    abrir(ALMACEN_SESION_NUEVA);
    escribir_ok(ecg(0));
    almacen_cerrar(&A);
    danar(archivo("ECG00000.BIN"), 0, 0x00);      /* rompe el magic */
    abrir(ALMACEN_SESION_ULTIMA);
    TEST_ASSERT_EQUAL_UINT32(BLOQUES_POR_ARCHIVO, almacen_seq_siguiente(&A, FLUJO_ECG));
}

void test_volver_a_montar_sin_salto(void)
{
    /* La tarjeta falló sin que el equipo se reiniciara: la cadena sigue con sus propios seq,
     * así que el logger vuelve a abrir la misma sesión sin salto (si no, rechazaría ~60 s) */
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = 0; s < 15; s++) escribir_ok(ecg(s));
    almacen_cerrar(&A);
    fs::resize_file(archivo("ECG00000.BIN"), 10 * TAM_BLOQUE_ECG);       /* solo lo sincronizado */
    TEST_ASSERT_EQUAL_INT(ALM_OK, abrir(1, 0));
    TEST_ASSERT_EQUAL_UINT32(10, almacen_seq_siguiente(&A, FLUJO_ECG));
    escribir_ok(ecg(17));                         /* la cadena ya iba en el 17 */
    TEST_ASSERT_EQUAL_UINT32(7, almacen_estadisticas(&A)->casillas_relleno);
}

void test_la_recuperacion_ignora_bloques_de_otra_sesion(void)
{
    /* p. ej. archivos copiados a mano entre carpetas: un bloque válido de otra sesión no cuenta */
    abrir(ALMACEN_SESION_NUEVA);
    for (uint32_t s = 0; s < 5; s++) escribir_ok(ecg(s));
    almacen_cerrar(&A);
    const bloque_t ajeno = ecg(4, 7);
    std::fstream f(archivo("ECG00000.BIN"), std::ios::in | std::ios::out | std::ios::binary);
    f.seekp(4 * TAM_BLOQUE_ECG);
    f.write((const char *)ajeno.datos, TAM_BLOQUE_ECG);
    f.close();
    abrir(ALMACEN_SESION_ULTIMA);
    TEST_ASSERT_EQUAL_UINT32(3 + 1 + ALMACEN_SALTO_REINICIO, almacen_seq_siguiente(&A, FLUJO_ECG));
    leer_falla(FLUJO_ECG, 4);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_sesion_nueva_crea_carpeta_y_metadatos);
    RUN_TEST(test_sesion_pedida_por_numero);
    RUN_TEST(test_raiz_inexistente_es_error_de_es);
    RUN_TEST(test_raiz_demasiado_larga_no_se_trunca);
    RUN_TEST(test_escribe_casillas_fijas_y_lee_lo_sincronizado);
    RUN_TEST(test_el_relleno_de_un_bloque_parcial_queda_en_cero);
    RUN_TEST(test_los_eventos_se_sincronizan_de_inmediato);
    RUN_TEST(test_un_hueco_queda_en_cero_y_se_lee_como_faltante);
    RUN_TEST(test_rechaza_atrasado_otra_sesion_y_corrupto);
    RUN_TEST(test_cambia_de_archivo_cada_hora);
    RUN_TEST(test_recupera_tras_un_corte_y_salta_seq);
    RUN_TEST(test_sin_casillas_validas_retrocede_al_archivo_anterior);
    RUN_TEST(test_archivos_sin_nada_valido_no_reusan_seq);
    RUN_TEST(test_volver_a_montar_sin_salto);
    RUN_TEST(test_la_recuperacion_ignora_bloques_de_otra_sesion);
    return UNITY_END();
}
