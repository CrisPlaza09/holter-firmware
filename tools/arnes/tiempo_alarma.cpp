/* tools/arnes/tiempo_alarma.cpp — Tiempo hasta la alarma de la cadena completa
 * (qrs → fc → calidad → alarmas), al estilo de la prueba "time to alarm" de AAMI EC13.
 *
 * ECG sintético a 80 lpm; en t = 60 s el ritmo salta a otro valor, o se detiene
 * (pausa). Se mide el tiempo desde el cambio hasta la activación de la alarma
 * (para la pausa, desde el último R real). Cada caso se repite con 20 semillas y
 * con varias persistencias de FC. Todo se evalúa una vez por segundo, como en dsp.
 *
 * g++ -std=c++17 -O2 -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas -Ilib/contratos -Ilib/ecg_sintetico
 *     tools/arnes/tiempo_alarma.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp
 *     lib/alarmas/alarmas.cpp lib/ecg_sintetico/ecg_sintetico.cpp -o tiempo_alarma */
#include <cstdio>
#include <vector>
#include <algorithm>
#include "qrs.h"
#include "fc.h"
#include "calidad.h"
#include "alarmas.h"
#include "ecg_sintetico.h"

#define FS 250
#define T_CAMBIO 60

/* Devuelve el tiempo hasta la alarma en s (−1 si no se activó en 60 s) y cuenta
 * las alarmas fisiológicas que se activaron ANTES del cambio (falsas). */
static float correr(float fc_nueva, uint8_t indice, uint16_t persistencia, uint32_t semilla, int *falsas)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    c.fc_lpm = 80.0f; c.semilla = semilla;
    ecg_sint_t g; ecg_sint_iniciar(&g, &c);
    static qrs_estado_t q; qrs_iniciar(&q);
    fc_estado_t f; fc_iniciar(&f);
    calidad_estado_t cal; calidad_iniciar(&cal);
    alarmas_config_t ac = alarmas_config_defecto(); ac.persistencia_fc_s = persistencia;
    alarmas_t al; alarmas_iniciar(&al, &ac);
    bool detenido = false, hay_r = false;
    uint32_t n_ultimo_r = 0, r_real = 0, artef = 0;
    for (uint32_t n = 0; n < (T_CAMBIO + 60) * FS; n++) {
        if (n == T_CAMBIO * FS) { if (fc_nueva > 0) g.cfg.fc_lpm = fc_nueva; else detenido = true; }
        bool es_r;
        float x = ecg_sint_muestra(&g, &es_r);
        if (detenido) x = c.offset_mv; else if (es_r) r_real = n;
        uint32_t nr;
        if (qrs_step(&q, x, n, &nr)) { fc_agregar_latido(&f, nr); hay_r = true; n_ultimo_r = nr; }
        const qrs_etapas_t *e = qrs_etapas(&q);
        if (e->decision == QRS_DEC_ARTEFACTO && e->motivo != QRS_ART_SATURACION) artef++;
        if (n % FS != FS - 1) continue;
        /* cierre del segundo: fc → calidad → alarmas, como hará dsp */
        fc_resultado_t fr = fc_calcular(&f, n);
        calidad_entrada_t ce = {0, 0, (uint16_t)artef, qrs_relacion_ruido(&q), qrs_aprendiendo(&q)};
        calidad_salida_t cs = calidad_evaluar_1s(&cal, &ce);
        qrs_bloquear_reaprendizaje(&q, cs.bloquear_reaprendizaje);
        if (cs.reaprender) qrs_reaprender(&q, n);
        artef = 0;
        alarmas_entrada_t ae = {fr.valida, (uint16_t)(fr.fc_lpm * 10 + 0.5f), cs.clase, n, hay_r, n_ultimo_r};
        alarma_transicion_t t[ALM_N];
        uint8_t k = alarmas_evaluar_1s(&al, &ae, t);
        for (uint8_t i = 0; i < k; i++) {
            if (!t[i].activa) continue;
            if (n < T_CAMBIO * FS) { if (al.a[t[i].indice].clase == AL_FISIOLOGICA) (*falsas)++; continue; }
            if (t[i].indice == indice) {
                uint32_t desde = (fc_nueva > 0) ? T_CAMBIO * FS : r_real;
                return (n + 1 - desde) / (float)FS;
            }
        }
    }
    return -1;
}

static void caso(const char *nombre, float fc_nueva, uint8_t indice, uint16_t persistencia)
{
    std::vector<float> v; int nunca = 0, falsas = 0;
    for (uint32_t s = 1; s <= 20; s++) {
        float t = correr(fc_nueva, indice, persistencia, s * 7919u, &falsas);
        if (t < 0) nunca++; else v.push_back(t);
    }
    std::sort(v.begin(), v.end());
    if (v.empty()) { printf("  %-24s nunca se activa (20/20)\n", nombre); return; }
    printf("  %-24s %5.1f  %5.1f  %5.1f   %s%s\n", nombre, v.front(), v[v.size() / 2], v.back(),
           nunca ? "(algunas nunca) " : "", falsas ? "¡alarmas falsas antes del cambio!" : "");
}

int main()
{
    printf("Tiempo hasta la alarma (s): mín / mediana / máx en 20 semillas. Salto en t = %d s desde 80 lpm.\n", T_CAMBIO);
    const uint16_t pers[] = {1, 3, 5, 10};
    for (uint16_t p : pers) {
        printf("\npersistencia FC = %u s\n", p);
        caso("80 -> 130 lpm (FC alta)", 130, ALM_FC_ALTA, p);
        caso("80 -> 200 lpm (FC alta)", 200, ALM_FC_ALTA, p);
        caso("80 -> 35 lpm (FC baja)",   35, ALM_FC_BAJA, p);
        caso("80 -> 25 lpm (FC baja)",   25, ALM_FC_BAJA, p);
    }
    printf("\npausa (no depende de la persistencia de FC)\n");
    caso("80 -> 0 (pausa)", -1, ALM_PAUSA, 5);
    return 0;
}
