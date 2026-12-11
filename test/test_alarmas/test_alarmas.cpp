/* Tests de la lógica de alarmas — pio test -e native -f test_alarmas */
#include <unity.h>
#include <string.h>
#include "alarmas.h"

void setUp(void) {}
void tearDown(void) {}

/* Simulador mínimo del segundo a segundo: lleva n_ahora y el último R */
typedef struct {
    alarmas_t al;
    alarmas_config_t c;
    alarmas_entrada_t e;
    alarma_transicion_t t[ALM_N];
} banco_t;

static void iniciar(banco_t *b)
{
    b->c = alarmas_config_defecto();
    alarmas_iniciar(&b->al, &b->c);
    b->e.fc_valida = true; b->e.fc_x10 = 750; b->e.clase_calidad = CALIDAD_VALIDA;
    b->e.n_ahora = 249; b->e.hay_r = true; b->e.n_ultimo_r = 200;
    b->e.congelado = false;
}

/* Un segundo con latidos normales (el último R cae 0,2 s antes del cierre) */
static uint8_t seg(banco_t *b, uint16_t fc_x10, uint8_t calidad = CALIDAD_VALIDA, bool fc_valida = true)
{
    b->e.n_ahora += 250;
    b->e.n_ultimo_r = b->e.n_ahora - 50;
    b->e.fc_x10 = fc_x10; b->e.fc_valida = fc_valida; b->e.clase_calidad = calidad;
    return alarmas_evaluar_1s(&b->al, &b->e, b->t);
}

/* Un segundo sin latidos */
static uint8_t seg_sin_r(banco_t *b, uint8_t calidad = CALIDAD_VALIDA)
{
    b->e.n_ahora += 250;
    b->e.fc_valida = false; b->e.clase_calidad = calidad;
    return alarmas_evaluar_1s(&b->al, &b->e, b->t);
}

/* ------------------------------------------------------------ originales */

void test_persistencia_fc_alta(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_fc_s - 1; s++) TEST_ASSERT_EQUAL_UINT8(0, seg(&b, 1300));
    TEST_ASSERT_EQUAL_UINT8(1, seg(&b, 1300));
    TEST_ASSERT_EQUAL_UINT8(ALM_FC_ALTA, b.t[0].indice);
    TEST_ASSERT_TRUE(b.t[0].activa);
    TEST_ASSERT_EQUAL_INT32(1300, b.t[0].valor);
}

void test_histeresis_y_desactivacion(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_fc_s; s++) seg(&b, 1300);
    /* 118 lpm: bajo el umbral pero dentro de la histéresis → sigue activa */
    for (int s = 0; s < 20; s++) TEST_ASSERT_EQUAL_UINT8(0, seg(&b, 1180));
    /* 100 lpm durante histeresis_s → se desactiva */
    uint8_t n = 0;
    for (int s = 0; s < b.c.histeresis_s; s++) n += seg(&b, 1000);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_FALSE(b.t[0].activa);
}

void test_confirmacion(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_electrodo_s; s++) seg_sin_r(&b, CALIDAD_DESCONECTADO);
    TEST_ASSERT_TRUE(b.al.a[ALM_ELECTRODO].activa);
    alarmas_asignar_id(&b.al, ALM_ELECTRODO, 77);
    TEST_ASSERT_TRUE(alarmas_hay_sin_confirmar(&b.al));
    TEST_ASSERT_EQUAL_INT(ALM_ELECTRODO, alarmas_confirmar(&b.al, 77));
    TEST_ASSERT_FALSE(alarmas_hay_sin_confirmar(&b.al));
    TEST_ASSERT_EQUAL_INT(-1, alarmas_confirmar(&b.al, 12345));
    TEST_ASSERT_EQUAL_INT(-1, alarmas_confirmar(&b.al, 0));    /* 0 = sin asignar */
}

/* ------------------------------------------------------------ FC */

void test_fc_baja_simetrica(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_fc_s - 1; s++) TEST_ASSERT_EQUAL_UINT8(0, seg(&b, 350));
    TEST_ASSERT_EQUAL_UINT8(1, seg(&b, 350));
    TEST_ASSERT_EQUAL_UINT8(ALM_FC_BAJA, b.t[0].indice);
    for (int s = 0; s < 20; s++) TEST_ASSERT_EQUAL_UINT8(0, seg(&b, 420));   /* banda */
    uint8_t n = 0;
    for (int s = 0; s < b.c.histeresis_s; s++) n += seg(&b, 600);
    TEST_ASSERT_EQUAL_UINT8(1, n);
}

void test_interrupcion_reinicia_persistencia(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_fc_s - 1; s++) seg(&b, 1300);
    seg(&b, 900);                                     /* un segundo normal */
    for (int s = 0; s < b.c.persistencia_fc_s - 1; s++) TEST_ASSERT_EQUAL_UINT8(0, seg(&b, 1300));
    TEST_ASSERT_EQUAL_UINT8(1, seg(&b, 1300));
}

void test_fc_invalida_congela(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_fc_s - 1; s++) seg(&b, 1300);
    for (int s = 0; s < 10; s++) TEST_ASSERT_EQUAL_UINT8(0, seg(&b, 1300, CALIDAD_VALIDA, false));
    TEST_ASSERT_EQUAL_UINT8(1, seg(&b, 1300));        /* retoma donde quedó */
}

/* ------------------------------------------------------------ supresión por calidad */

void test_calidad_mala_no_activa_fisiologicas(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < 30; s++) seg(&b, 1500, CALIDAD_RUIDO);
    TEST_ASSERT_FALSE(b.al.a[ALM_FC_ALTA].activa);
    for (int s = 0; s < 30; s++) seg_sin_r(&b, CALIDAD_SATURACION);
    TEST_ASSERT_FALSE(b.al.a[ALM_PAUSA].activa);
}

void test_calidad_mala_no_apaga_una_activa(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_fc_s; s++) seg(&b, 1300);
    TEST_ASSERT_TRUE(b.al.a[ALM_FC_ALTA].activa);
    for (int s = 0; s < 30; s++) {
        seg(&b, 800, CALIDAD_SATURACION);             /* FC normal, pero no confiable */
        TEST_ASSERT_TRUE(b.al.a[ALM_FC_ALTA].activa);
    }
    TEST_ASSERT_TRUE(b.al.a[ALM_CALIDAD].activa);     /* la que sí corresponde */
}

/* ------------------------------------------------------------ pausa */

void test_pausa_se_activa_pasado_el_umbral(void)
{
    banco_t b; iniciar(&b);
    seg(&b, 750);
    uint32_t r = b.e.n_ultimo_r;
    int s = 0;
    while (!b.al.a[ALM_PAUSA].activa && s < 10) { seg_sin_r(&b); s++; }
    TEST_ASSERT_TRUE(b.al.a[ALM_PAUSA].activa);
    uint32_t sin_r = b.e.n_ahora - r;
    TEST_ASSERT_TRUE(sin_r > 850u);                   /* 3 s + margen */
    TEST_ASSERT_TRUE(sin_r <= 850u + 250u);           /* a lo más 1 s después */
    TEST_ASSERT_EQUAL_UINT8(PRIO_ALTA, b.al.a[ALM_PAUSA].prioridad);
    TEST_ASSERT_EQUAL_UINT8(AL_PAUSA, b.al.a[ALM_PAUSA].codigo);
}

void test_rr_de_2_9_s_no_es_pausa(void)
{
    /* ~21 lpm: el R llega a los 2,9 s y se decide ~0,28 s después */
    banco_t b; iniciar(&b);
    uint32_t r = 1000;
    b.e.n_ahora = 1000;
    for (int k = 0; k < 60; k++) {
        b.e.n_ahora += 250;
        uint32_t proximo = r + 725;                    /* 2,9 s */
        if (b.e.n_ahora >= proximo + 70) r = proximo;  /* decidido 280 ms después */
        b.e.n_ultimo_r = r; b.e.hay_r = true;
        b.e.fc_valida = true; b.e.fc_x10 = 207; b.e.clase_calidad = CALIDAD_VALIDA;
        alarmas_evaluar_1s(&b.al, &b.e, b.t);
        TEST_ASSERT_FALSE(b.al.a[ALM_PAUSA].activa);
    }
    TEST_ASSERT_TRUE(b.al.a[ALM_FC_BAJA].activa);      /* sí es bradicardia */
}

void test_sin_pausa_falsa_al_recuperar_calidad(void)
{
    /* Tras 20 s de saturación el último R es antiguo; al volver la calidad no
     * debe declararse pausa de inmediato. */
    banco_t b; iniciar(&b);
    seg(&b, 750);
    for (int s = 0; s < 20; s++) seg_sin_r(&b, CALIDAD_SATURACION);
    for (int s = 0; s < 3; s++) {
        seg_sin_r(&b, CALIDAD_VALIDA);
        TEST_ASSERT_FALSE(b.al.a[ALM_PAUSA].activa);
    }
    seg_sin_r(&b, CALIDAD_VALIDA);                     /* ya pasaron > 3,4 s válidos */
    TEST_ASSERT_TRUE(b.al.a[ALM_PAUSA].activa);
}

void test_pausa_se_apaga_con_latidos(void)
{
    banco_t b; iniciar(&b);
    seg(&b, 750);
    for (int s = 0; s < 6; s++) seg_sin_r(&b);
    TEST_ASSERT_TRUE(b.al.a[ALM_PAUSA].activa);
    uint8_t n = 0;
    for (int s = 0; s < b.c.histeresis_s; s++) n += seg(&b, 750);
    TEST_ASSERT_EQUAL_UINT8(1, n);
    TEST_ASSERT_FALSE(b.t[0].activa);
    TEST_ASSERT_EQUAL_UINT8(ALM_PAUSA, b.t[0].indice);
}

/* ------------------------------------------------------------ técnicas */

void test_electrodo_y_calidad_no_se_duplican(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < 40; s++) seg_sin_r(&b, CALIDAD_DESCONECTADO);
    TEST_ASSERT_TRUE(b.al.a[ALM_ELECTRODO].activa);
    TEST_ASSERT_FALSE(b.al.a[ALM_CALIDAD].activa);
    TEST_ASSERT_FALSE(b.al.a[ALM_PAUSA].activa);       /* línea plana por electrodo ≠ pausa */
}

void test_calidad_persistencia_larga(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_calidad_s - 1; s++) seg(&b, 750, CALIDAD_SATURACION);
    TEST_ASSERT_FALSE(b.al.a[ALM_CALIDAD].activa);    /* un movimiento de 14 s no alarma */
    seg(&b, 750, CALIDAD_SATURACION);
    TEST_ASSERT_TRUE(b.al.a[ALM_CALIDAD].activa);
    TEST_ASSERT_EQUAL_UINT8(AL_TECNICA, b.al.a[ALM_CALIDAD].clase);
    TEST_ASSERT_EQUAL_UINT8(PRIO_BAJA, b.al.a[ALM_CALIDAD].prioridad);
}

void test_reactivacion_es_una_alarma_nueva(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_electrodo_s; s++) seg_sin_r(&b, CALIDAD_DESCONECTADO);
    alarmas_asignar_id(&b.al, ALM_ELECTRODO, 5);
    alarmas_confirmar(&b.al, 5);
    for (int s = 0; s < b.c.histeresis_s; s++) seg(&b, 750);
    TEST_ASSERT_FALSE(b.al.a[ALM_ELECTRODO].activa);
    for (int s = 0; s < b.c.persistencia_electrodo_s; s++) seg_sin_r(&b, CALIDAD_DESCONECTADO);
    TEST_ASSERT_TRUE(b.al.a[ALM_ELECTRODO].activa);
    TEST_ASSERT_FALSE(b.al.a[ALM_ELECTRODO].confirmada);
    TEST_ASSERT_EQUAL_INT(-1, alarmas_confirmar(&b.al, 5));  /* el id viejo ya no sirve */
    TEST_ASSERT_TRUE(alarmas_hay_sin_confirmar(&b.al));
}

void test_pausa_activa_no_se_apaga_por_artefacto(void)
{
    /* Una pausa real seguida de movimiento (p. ej. alguien atiende al paciente):
     * el artefacto no debe apagarla */
    banco_t b; iniciar(&b);
    seg(&b, 750);
    for (int s = 0; s < 6; s++) seg_sin_r(&b);
    TEST_ASSERT_TRUE(b.al.a[ALM_PAUSA].activa);
    for (int s = 0; s < 20; s++) {
        seg_sin_r(&b, CALIDAD_SATURACION);
        TEST_ASSERT_TRUE(b.al.a[ALM_PAUSA].activa);
    }
}

void test_calidad_activa_se_conserva_con_electrodo_suelto(void)
{
    banco_t b; iniciar(&b);
    for (int s = 0; s < b.c.persistencia_calidad_s; s++) seg(&b, 750, CALIDAD_RUIDO);
    TEST_ASSERT_TRUE(b.al.a[ALM_CALIDAD].activa);
    for (int s = 0; s < 20; s++) {
        seg_sin_r(&b, CALIDAD_DESCONECTADO);
        TEST_ASSERT_TRUE(b.al.a[ALM_CALIDAD].activa);
    }
}

void test_nombres(void)
{
    TEST_ASSERT_EQUAL_STRING("pausa", alarmas_nombre(ALM_PAUSA));
    TEST_ASSERT_EQUAL_STRING("calidad", alarmas_nombre(ALM_CALIDAD));
    TEST_ASSERT_EQUAL_STRING("?", alarmas_nombre(ALM_N));
}


/* ---------------- V5: batería y presión */

static uint8_t seg_simple(alarmas_t *al, alarma_transicion_t *t, uint32_t *n)
{
    alarmas_entrada_t e;
    memset(&e, 0, sizeof(e));
    e.fc_valida = true; e.fc_x10 = 750; e.clase_calidad = CALIDAD_VALIDA;
    *n += 250; e.n_ahora = *n; e.hay_r = true; e.n_ultimo_r = *n - 50;
    return alarmas_evaluar_1s(al, &e, t);
}

/* Un segundo con latidos normales; `congelado` = medición de presión en curso (V9) */
static uint8_t seg_c(alarmas_t *al, alarma_transicion_t *t, uint32_t *n, bool congelado,
                     uint16_t fc_x10 = 750, uint8_t calidad = CALIDAD_VALIDA, bool con_r = true)
{
    alarmas_entrada_t e;
    memset(&e, 0, sizeof(e));
    e.fc_valida = con_r; e.fc_x10 = fc_x10; e.clase_calidad = calidad;
    *n += 250; e.n_ahora = *n; e.hay_r = true; e.n_ultimo_r = con_r ? *n - 50 : 100;
    e.congelado = congelado;
    return alarmas_evaluar_1s(al, &e, t);
}

void test_v9_sin_datos_externos_no_hay_alarmas_nuevas(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N]; uint32_t n = 249;
    for (int i = 0; i < 30; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_simple(&al, t, &n));
    TEST_ASSERT_FALSE(alarmas_hay_activa(&al));
    TEST_ASSERT_EQUAL_UINT8(AL_BATERIA_BAJA, al.a[ALM_BATERIA].codigo);
    TEST_ASSERT_EQUAL_UINT8(AL_CAIDA_PRESION, al.a[ALM_CAIDA_PRESION].codigo);
    TEST_ASSERT_EQUAL_UINT8(AL_ALMACENAMIENTO, al.a[ALM_ALMACENAMIENTO].codigo);
    TEST_ASSERT_EQUAL_UINT8(AL_TECNICA, al.a[ALM_CAIDA_PRESION].clase);
    TEST_ASSERT_EQUAL_UINT8(AL_TECNICA, al.a[ALM_ALMACENAMIENTO].clase);
}

void test_v5_bateria_baja_con_persistencia_e_histeresis(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N]; uint32_t n = 249;
    alarmas_fijar_bateria(&al, ALM_EXT_FUERA, 6900);
    for (int i = 0; i < c.persistencia_bateria_s - 1; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_simple(&al, t, &n));
    TEST_ASSERT_EQUAL_UINT8(1, seg_simple(&al, t, &n));
    TEST_ASSERT_EQUAL_UINT8(ALM_BATERIA, t[0].indice);
    TEST_ASSERT_TRUE(t[0].activa);
    TEST_ASSERT_EQUAL_INT32(6900, t[0].valor);
    alarmas_fijar_bateria(&al, ALM_EXT_DESCONOCIDA, 0);         /* sin lectura: congela */
    for (int i = 0; i < 20; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_simple(&al, t, &n));
    TEST_ASSERT_TRUE(al.a[ALM_BATERIA].activa);
    alarmas_fijar_bateria(&al, ALM_EXT_NORMAL, 7300);
    for (int i = 0; i < c.persistencia_bateria_s - 1; i++) seg_simple(&al, t, &n);
    TEST_ASSERT_EQUAL_UINT8(1, seg_simple(&al, t, &n));
    TEST_ASSERT_FALSE(t[0].activa);
}

/* La batería es técnica: no depende de la calidad del ECG */
void test_v5_bateria_no_depende_del_ecg(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N];
    alarmas_fijar_bateria(&al, ALM_EXT_FUERA, 6900);
    alarmas_entrada_t e; memset(&e, 0, sizeof(e));
    e.clase_calidad = CALIDAD_DESCONECTADO;
    for (int i = 0; i < 6; i++) { e.n_ahora += 250; alarmas_evaluar_1s(&al, &e, t); }
    TEST_ASSERT_TRUE(al.a[ALM_BATERIA].activa);
}

/* V9: durante la medición de presión, las alarmas de ECG y de batería no cambian */
void test_v9_congelado_no_activa_ni_apaga(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N]; uint32_t n = 249;
    for (int i = 0; i < 5; i++) seg_c(&al, t, &n, false, 1300);             /* FC alta activa */
    TEST_ASSERT_TRUE(al.a[ALM_FC_ALTA].activa);
    alarmas_fijar_bateria(&al, ALM_EXT_FUERA, 6800);
    for (int i = 0; i < 90; i++)                                           /* 90 s congelado: */
        TEST_ASSERT_EQUAL_UINT8(0, seg_c(&al, t, &n, true, 700, CALIDAD_DESCONECTADO, false));
    TEST_ASSERT_TRUE(al.a[ALM_FC_ALTA].activa);                           /* no se apaga        */
    TEST_ASSERT_FALSE(al.a[ALM_ELECTRODO].activa);                        /* no se activan      */
    TEST_ASSERT_FALSE(al.a[ALM_PAUSA].activa);
    TEST_ASSERT_FALSE(al.a[ALM_BATERIA].activa);
    /* Al salir, sin R todavía (el QRS reaprende): no hay pausa falsa en los primeros 3 s */
    for (int i = 0; i < 3; i++) seg_c(&al, t, &n, false, 0, CALIDAD_VALIDA, false);
    TEST_ASSERT_FALSE(al.a[ALM_PAUSA].activa);
    /* y la batería vuelve a contar */
    for (int i = 0; i < c.persistencia_bateria_s; i++) seg_c(&al, t, &n, false);
    TEST_ASSERT_TRUE(al.a[ALM_BATERIA].activa);
}

/* V9: caída de presión al inflar: hecho puntual, aviso de t_aviso_caida_s fuera del congelamiento */
void test_v9_caida_de_presion(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N]; uint32_t n = 249;
    alarmas_caida_presion(&al);
    TEST_ASSERT_EQUAL_UINT8(1, seg_c(&al, t, &n, true));                   /* se activa aunque se purgue */
    TEST_ASSERT_EQUAL_UINT8(ALM_CAIDA_PRESION, t[0].indice);
    TEST_ASSERT_TRUE(t[0].activa);
    for (int i = 0; i < 20; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_c(&al, t, &n, true));   /* descarga: no descuenta */
    TEST_ASSERT_TRUE(al.a[ALM_CAIDA_PRESION].activa);
    for (int i = 0; i < c.t_aviso_caida_s; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_c(&al, t, &n, false));
    TEST_ASSERT_TRUE(al.a[ALM_CAIDA_PRESION].activa);
    TEST_ASSERT_EQUAL_UINT8(1, seg_c(&al, t, &n, false));                  /* se apaga sola */
    TEST_ASSERT_FALSE(t[0].activa);
    TEST_ASSERT_FALSE(al.a[ALM_CAIDA_PRESION].activa);
    /* confirmarla la silencia, pero sigue activa hasta que termina el aviso */
    alarmas_caida_presion(&al);
    seg_c(&al, t, &n, false);
    alarmas_asignar_id(&al, ALM_CAIDA_PRESION, 42);
    TEST_ASSERT_TRUE(alarmas_hay_sin_confirmar(&al));
    TEST_ASSERT_EQUAL_INT(ALM_CAIDA_PRESION, alarmas_confirmar(&al, 42));
    TEST_ASSERT_FALSE(alarmas_hay_sin_confirmar(&al));
    TEST_ASSERT_TRUE(alarmas_hay_activa(&al));
}

/* V9: microSD */
void test_v9_almacenamiento(void)
{
    uint32_t ant = 0;
    TEST_ASSERT_EQUAL_UINT8(ALM_EXT_FUERA, alarmas_condicion_almacenamiento(false, 0, &ant));   /* sin tarjeta */
    TEST_ASSERT_EQUAL_UINT8(ALM_EXT_NORMAL, alarmas_condicion_almacenamiento(true, 0, &ant));
    TEST_ASSERT_EQUAL_UINT8(ALM_EXT_FUERA, alarmas_condicion_almacenamiento(true, 3, &ant));    /* errores nuevos */
    TEST_ASSERT_EQUAL_UINT8(ALM_EXT_NORMAL, alarmas_condicion_almacenamiento(true, 3, &ant));   /* no crecieron */

    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N]; uint32_t n = 249;
    alarmas_fijar_almacenamiento(&al, ALM_EXT_FUERA);
    for (int i = 0; i < c.persistencia_almacenamiento_s - 1; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_c(&al, t, &n, true));
    TEST_ASSERT_EQUAL_UINT8(1, seg_c(&al, t, &n, true));                   /* no depende de la medición */
    TEST_ASSERT_EQUAL_UINT8(ALM_ALMACENAMIENTO, t[0].indice);
    alarmas_fijar_almacenamiento(&al, ALM_EXT_NORMAL);
    for (int i = 0; i < c.persistencia_almacenamiento_s - 1; i++) seg_c(&al, t, &n, false);
    TEST_ASSERT_EQUAL_UINT8(1, seg_c(&al, t, &n, false));
    TEST_ASSERT_FALSE(t[0].activa);
}

/* V9: vivo_t separa fisiológicas y técnicas; la principal es la de mayor prioridad */
void test_v9_mascaras_y_principal(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al; alarmas_iniciar(&al, &c);
    uint8_t f, tec;
    alarmas_vivo(&al, &f, &tec);
    TEST_ASSERT_EQUAL_UINT8(0, f); TEST_ASSERT_EQUAL_UINT8(0, tec);
    TEST_ASSERT_EQUAL_UINT8(ALARMAS_SIN_PRINCIPAL, alarmas_principal(&al));
    al.a[ALM_CALIDAD].activa = true;                                       /* baja */
    TEST_ASSERT_EQUAL_UINT8(ALM_CALIDAD, alarmas_principal(&al));
    al.a[ALM_ALMACENAMIENTO].activa = true;                                /* media */
    TEST_ASSERT_EQUAL_UINT8(ALM_ALMACENAMIENTO, alarmas_principal(&al));
    al.a[ALM_ELECTRODO].activa = true;                                     /* media, índice menor */
    TEST_ASSERT_EQUAL_UINT8(ALM_ELECTRODO, alarmas_principal(&al));
    al.a[ALM_PAUSA].activa = true;                                         /* alta */
    TEST_ASSERT_EQUAL_UINT8(ALM_PAUSA, alarmas_principal(&al));
    al.a[ALM_CAIDA_PRESION].activa = true;
    alarmas_vivo(&al, &f, &tec);
    TEST_ASSERT_EQUAL_UINT8(VIVO_FIS_PAUSA, f);
    TEST_ASSERT_EQUAL_UINT8(VIVO_TEC_ELECTRODO | VIVO_TEC_CALIDAD | VIVO_TEC_CAIDA_PRESION | VIVO_TEC_ALMACENAMIENTO, tec);
}

void test_v9_nombres(void)
{
    TEST_ASSERT_EQUAL_STRING("bateria", alarmas_nombre(ALM_BATERIA));
    TEST_ASSERT_EQUAL_STRING("caida_presion", alarmas_nombre(ALM_CAIDA_PRESION));
    TEST_ASSERT_EQUAL_STRING("almacenamiento", alarmas_nombre(ALM_ALMACENAMIENTO));
    TEST_ASSERT_EQUAL_STRING("falla_neumatica", alarmas_nombre(ALM_FALLA_NEUMATICA));   /* V12 */
    TEST_ASSERT_EQUAL_STRING("bateria_critica", alarmas_nombre(ALM_BATERIA_CRITICA));   /* V12 */
    TEST_ASSERT_EQUAL_INT(10, ALM_N);
}

/* V12: la falla neumática se congela en la medición (no descuenta) y se apaga a los 30 s fuera */
void test_v12_falla_neumatica_aviso(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al;
    alarmas_iniciar(&al, &c);
    alarma_transicion_t t[ALM_N]; uint32_t n = 249;
    alarmas_falla_neumatica(&al, AL_SOBREPRESION);
    TEST_ASSERT_EQUAL_UINT8(1, seg_c(&al, t, &n, true));             /* se activa aun congelado */
    TEST_ASSERT_EQUAL_UINT8(ALM_FALLA_NEUMATICA, t[0].indice);
    TEST_ASSERT_EQUAL_UINT8(AL_SOBREPRESION, al.a[ALM_FALLA_NEUMATICA].codigo);
    for (int i = 0; i < 50; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_c(&al, t, &n, true));   /* congelado: sigue */
    for (int i = 0; i < c.t_aviso_falla_s; i++) TEST_ASSERT_EQUAL_UINT8(0, seg_c(&al, t, &n, false));
    TEST_ASSERT_EQUAL_UINT8(1, seg_c(&al, t, &n, false));
    TEST_ASSERT_FALSE(t[0].activa);
    alarmas_falla_neumatica(&al, AL_FALLA_BOMBA);                     /* la siguiente cambia el código */
    seg_c(&al, t, &n, false);
    TEST_ASSERT_EQUAL_UINT8(AL_FALLA_BOMBA, al.a[ALM_FALLA_NEUMATICA].codigo);
}

/* V12: batería crítica es la principal (prioridad alta) */
void test_v12_bateria_critica_principal(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t al;
    alarmas_iniciar(&al, &c);
    al.a[ALM_ALMACENAMIENTO].activa = true;
    al.a[ALM_BATERIA_CRITICA].activa = true;
    TEST_ASSERT_EQUAL_UINT8(ALM_BATERIA_CRITICA, alarmas_principal(&al));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_persistencia_fc_alta);
    RUN_TEST(test_histeresis_y_desactivacion);
    RUN_TEST(test_confirmacion);
    RUN_TEST(test_fc_baja_simetrica);
    RUN_TEST(test_interrupcion_reinicia_persistencia);
    RUN_TEST(test_fc_invalida_congela);
    RUN_TEST(test_calidad_mala_no_activa_fisiologicas);
    RUN_TEST(test_calidad_mala_no_apaga_una_activa);
    RUN_TEST(test_pausa_se_activa_pasado_el_umbral);
    RUN_TEST(test_rr_de_2_9_s_no_es_pausa);
    RUN_TEST(test_sin_pausa_falsa_al_recuperar_calidad);
    RUN_TEST(test_pausa_se_apaga_con_latidos);
    RUN_TEST(test_electrodo_y_calidad_no_se_duplican);
    RUN_TEST(test_calidad_persistencia_larga);
    RUN_TEST(test_reactivacion_es_una_alarma_nueva);
    RUN_TEST(test_pausa_activa_no_se_apaga_por_artefacto);
    RUN_TEST(test_calidad_activa_se_conserva_con_electrodo_suelto);
    RUN_TEST(test_nombres);
    RUN_TEST(test_v9_sin_datos_externos_no_hay_alarmas_nuevas);
    RUN_TEST(test_v5_bateria_baja_con_persistencia_e_histeresis);
    RUN_TEST(test_v5_bateria_no_depende_del_ecg);
    RUN_TEST(test_v9_congelado_no_activa_ni_apaga);
    RUN_TEST(test_v9_caida_de_presion);
    RUN_TEST(test_v9_almacenamiento);
    RUN_TEST(test_v9_mascaras_y_principal);
    RUN_TEST(test_v9_nombres);
    RUN_TEST(test_v12_falla_neumatica_aviso);
    RUN_TEST(test_v12_bateria_critica_principal);
    return UNITY_END();
}
