/* tools/probar_pagina/simular_cuidador.cpp — Genera los mensajes que el nodo cuidador
 * enviaría por el WebSocket, usando la cadena real (lib/cadena) sobre ECG sintético.
 * Los lee probar_pagina.js para probar la página de data/ sin placas.
 *
 * Escenario: hora sincronizada en t = 2 s; ritmo normal hasta 25 s; pausa (línea plana)
 * de 25 a 33 s; ritmo normal de nuevo hasta el final.
 *
 * Uso: simular_cuidador SALIDA.bin SEGUNDOS [--confirmar ID SEGUNDO] [--hueco DESDE CUANTOS]
 *                                            [--reporte REPORTE.bin] [--sin-pausa]
 *                                            [--presion CAPTURA.csv SEGUNDO] [--bateria V0 V1]
 *   --sin-pausa  ritmo normal todo el tiempo
 *   --presion    V5: reproduce una captura real del banco de presión (mediciones/ejemplos/*.csv:
 *                t_ms y crudo del HX711) desde ese segundo, por lib/medicion_pa como el firmware
 *                portatil_v5: tara con el crudo en el offset de la captura, bloques FLUJO_PRESION,
 *                presión y fase en vivo_t, análisis con lib/osc y EV_PRESION.
 *                Por stderr: "presion <id> <codigo> <sis_x10> <dia_x10> <s>".
 *   --auto       V6: medición automática pedida por el cuidador en ese SEGUNDO (como portatil_v6:
 *                lib/medicion_pa en modo automático + lib/neumatica con el PI), sobre el brazalete
 *                simulado de lib/brazalete_sim (K0 opcional, mmHg/s; 4,3 por defecto). La presión
 *                pasa por el HX711 simulado (cuentas, k = −29 590). vivo_t lleva la fase (incluida
 *                la purga) y el duty de la bomba. Por stderr: "presion …" como --presion y
 *                "neumatica <s> <fase>" en cada cambio de fase.
 *   --bateria    V5: la batería baja linealmente de V0 a V1 voltios durante la simulación. Cada
 *                segundo, la tensión en el pin del divisor (÷5) pasa por lib/bateria (el estimador
 *                de la portátil, con la tabla de Estimador_SoC.ino) y llega a la cadena como en
 *                portatil_v5. Por stderr: "bateria <s> <mV> <soc> <estado>" cada 10 s.
 *   --hueco    el cuidador no recibe nada durante esos segundos (fuera de alcance)
 *   --reporte  escribe al final el reporte acumulado ([4][resumen serializado]), el mismo
 *              mensaje que prueba_cuidador envía a reporte.html
 * Formato: registros [tipo: 0 binario / 1 texto][largo uint16 LE][bytes]
 * Por stderr: una línea "alarma <id> <codigo> <activa>" por cada alarma.
 *
 * g++ -std=c++17 -O2 -I../../lib/cadena -I../../lib/qrs -I../../lib/fc -I../../lib/calidad
 *     -I../../lib/alarmas -I../../lib/bloques -I../../lib/contratos -I../../lib/ecg_sintetico
 *     simular_cuidador.cpp ../../lib/cadena/cadena.cpp ../../lib/qrs/qrs.cpp (y fc, calidad, alarmas, bloques)
 *     ../../lib/contratos/crc32.cpp ../../lib/ecg_sintetico/ecg_sintetico.cpp -o simular_cuidador */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "cadena.h"
#include "ecg_sintetico.h"
#include "resumen.h"
#include "medicion_pa.h"
#include "bateria.h"
#include "neumatica.h"
#include "brazalete_sim.h"
#include <vector>

enum { MSG_BLOQUE = 1, MSG_VIVO = 2, MSG_EVENTO = 3, MSG_REPORTE = 4 };   /* mensajes_cuidador.h */
static FILE *f;

static void registro(uint8_t tipo, const void *d, uint16_t n)
{
    fputc(tipo, f);
    fputc(n & 0xFF, f); fputc(n >> 8, f);
    fwrite(d, 1, n, f);
}

static void binario(uint8_t msg, const void *d, size_t n)
{
    static uint8_t b[1 + TAM_BLOQUE_MAX];
    b[0] = msg;
    memcpy(b + 1, d, n);
    registro(0, b, (uint16_t)(n + 1));
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "uso: %s salida.bin segundos [--confirmar id s] [--hueco s n] [--reporte f]\n", argv[0]); return 2; }
    f = fopen(argv[1], "wb");
    const int segundos = atoi(argv[2]);
    uint32_t id_conf = 0;
    int seg_conf = -1, hueco_desde = -1, hueco_n = 0;
    const char *arch_reporte = nullptr;
    bool sin_pausa = false;
    const char *arch_presion = nullptr;
    int seg_presion = 0;
    float bat_v0 = 0, bat_v1 = 0;
    bool con_bateria = false;
    int seg_auto = -1;
    double auto_k0 = -1.0;            /* < 0: el de brazalete_sim_config_defecto */
    for (int k = 3; k < argc; k++) {
        if (!strcmp(argv[k], "--confirmar") && k + 2 < argc) { id_conf = (uint32_t)atoi(argv[k + 1]); seg_conf = atoi(argv[k + 2]); k += 2; }
        else if (!strcmp(argv[k], "--hueco") && k + 2 < argc) { hueco_desde = atoi(argv[k + 1]); hueco_n = atoi(argv[k + 2]); k += 2; }
        else if (!strcmp(argv[k], "--reporte") && k + 1 < argc) { arch_reporte = argv[++k]; }
        else if (!strcmp(argv[k], "--sin-pausa")) { sin_pausa = true; }
        else if (!strcmp(argv[k], "--bateria") && k + 2 < argc) { bat_v0 = (float)atof(argv[k + 1]); bat_v1 = (float)atof(argv[k + 2]); con_bateria = true; k += 2; }
        else if (!strcmp(argv[k], "--presion") && k + 2 < argc) { arch_presion = argv[k + 1]; seg_presion = atoi(argv[k + 2]); k += 2; }
        else if (!strcmp(argv[k], "--auto") && k + 1 < argc) {
            seg_auto = atoi(argv[++k]);
            if (k + 1 < argc && argv[k + 1][0] != '-') auto_k0 = atof(argv[++k]);
        }
        else { fprintf(stderr, "opción desconocida: %s\n", argv[k]); return 2; }
    }
    static resumen_t res;
    resumen_iniciar(&res);

    static cadena_t c;
    cadena_config_t cfg = cadena_config_defecto();
    cfg.detectar_saturacion = false;
    cadena_iniciar(&c, &cfg);
    ecg_sint_t g;
    ecg_sint_config_t gc = ecg_sint_config_defecto();
    ecg_sint_iniciar(&g, &gc);

    /* V5: captura de presión (t_ms, crudo) */
    std::vector<uint32_t> pt; std::vector<int32_t> px;
    int32_t p_offset = 0;
    if (arch_presion) {
        FILE *fp = fopen(arch_presion, "r");
        if (!fp) { fprintf(stderr, "no se pudo abrir %s\n", arch_presion); return 2; }
        char l[160];
        while (fgets(l, sizeof l, fp)) {
            long a, b; float m;
            if (sscanf(l, "# offset_raw: %ld", &a) == 1) p_offset = (int32_t)a;
            else if (l[0] >= '0' && l[0] <= '9' && sscanf(l, "%ld,%ld,%f", &a, &b, &m) == 3) { pt.push_back((uint32_t)a); px.push_back((int32_t)b); }
        }
        fclose(fp);
    }
    static float pa_p[4000], pa_o[4000];
    static osc_trabajo_t pa_w;
    static medicion_pa_t med;
    medicion_pa_config_t mc = seg_auto >= 0 ? medicion_pa_config_auto() : medicion_pa_config_defecto();
    medicion_pa_iniciar(&med, &mc, pa_p, pa_o, 4000, 0, cfg.sesion);
    /* V6: brazalete simulado, bomba con PI y válvula */
    static neumatica_t neu;
    neumatica_config_t nc = neumatica_config_defecto();
    neumatica_iniciar(&neu, &nc);
    brazalete_sim_config_t bsc = brazalete_sim_config_defecto();
    if (auto_k0 > 0) bsc.K0 = auto_k0;
    static brazalete_sim_t braz;
    brazalete_sim_iniciar(&braz, &bsc);
    const int32_t AUTO_OFFSET = -597672;
    const float AUTO_K = -29590.0f;
    uint8_t duty = 0;
    bool pin_purga = false, pin_bloqueo = false;
    uint32_t prox_hx = 0;
    uint8_t fase_vivo = 0;
    uint16_t presion_vivo = 0;
    size_t pi = 0;
    const uint32_t t_pa0 = (uint32_t)seg_presion * 1000u;   /* ms de la cadena en que empieza la captura */
    int tara_hecha = 0;

    static bateria_t bat;
    bateria_config_t bc = bateria_config_defecto();
    bateria_iniciar(&bat, &bc);

    uint32_t bloques = 0, bytes = 0;
    for (int s = 0; s < segundos; s++) {
        if (s == 2) cadena_fijar_hora(&c, 1790000000000ull);       /* 21-09-2026, como Date.now() */
        if (s == seg_conf) cadena_confirmar(&c, id_conf, 1);
        const cadena_salida_t *sal = nullptr;
        std::vector<std::vector<uint8_t>> pa_bloques;               /* se envían antes que el segundo */
        for (int i = 0; i < 250; i++) {
            bool r;
            float x = ecg_sint_muestra(&g, &r);
            if (!sin_pausa && s >= 25 && s < 33) x = gc.offset_mv;  /* pausa */
            if (seg_auto >= 0) {                                 /* V6: como el lazo de portatil_v6 */
                const uint32_t ahora = (uint32_t)s * 1000u + (uint32_t)i * 4u;
                for (int k = 0; k < 4; k++) brazalete_sim_paso(&braz, duty, pin_purga, pin_bloqueo, 0.001);
                medicion_pa_salida_t ms;
                memset(&ms, 0, sizeof ms);
                bool lectura = false, publicar = false;
                resultado_presion_t rp;
                if (ahora >= prox_hx) {
                    prox_hx = ahora + 87;
                    const int32_t crudo = (int32_t)(AUTO_OFFSET + (float)brazalete_sim_medida(&braz) * AUTO_K);
                    medicion_pa_muestra(&med, crudo, ahora, cadena_tiempo_ms(&c, c.n), 0, &ms);
                    if (ms.muestra_valida) neumatica_muestra(&neu, &med.fsm, med.p_actual, ahora);
                    lectura = true;
                }
                if (s == seg_auto && i == 0) {                    /* el cuidador pide medir */
                    const mpa_inicio_t r = medicion_pa_comenzar(&med, ahora, &ms);
                    fprintf(stderr, "comenzar %d %s\n", s, medicion_pa_inicio_nombre(r));
                }
                if (ms.bloque) { const uint8_t *d = ms.bloque->datos; pa_bloques.emplace_back(d, d + bloque_largo(ms.bloque)); }
                if (ms.analizar) { medicion_pa_analizar(&med, &pa_w, 0, &rp, nullptr, nullptr, nullptr, nullptr); publicar = true; }
                if (ms.hay_resultado) { rp = ms.resultado; publicar = true; }
                if (ms.muestra_valida || ms.evento != FP_EV_NINGUNO) presion_vivo = ms.presion_x10;
                neu_salida_t ns;
                neumatica_tick(&neu, &med.fsm, ahora, &ns);
                duty = ns.duty;
                pin_purga = ns.purga;
                pin_bloqueo = ns.bloqueo;
                if (ns.cambio_fase) fprintf(stderr, "neumatica %d %s\n", s, neumatica_fase_nombre(ns.fase));
                uint8_t fase = fsm_presion_fase(&med.fsm);
                if (neu.fase == NEU_PURGANDO) fase = FASE_PRES_PURGANDO;
                if (fase != fase_vivo || lectura) { fase_vivo = fase; cadena_fijar_presion_vivo(&c, presion_vivo, fase); }
                cadena_fijar_bomba_vivo(&c, duty);
                if (publicar) {
                    uint32_t id = cadena_publicar_presion(&c, &rp);
                    fprintf(stderr, "presion %u %u %u %u %d\n", (unsigned)id, rp.codigo, rp.sis_x10, rp.dia_x10, s);
                }
            }
            if (arch_presion) {
                const uint32_t ahora = (uint32_t)s * 1000u + (uint32_t)i * 4u;
                medicion_pa_salida_t ms;
                bool hay = false;
                int32_t crudo = 0;
                if (tara_hecha < 22 && ahora >= 87u * (uint32_t)tara_hecha) { crudo = p_offset; hay = true; tara_hecha++; }
                else if (tara_hecha >= 22 && pi < pt.size() && ahora >= t_pa0 + pt[pi]) { crudo = px[pi++]; hay = true; }
                if (hay) {
                    medicion_pa_muestra(&med, crudo, ahora, cadena_tiempo_ms(&c, c.n), 0, &ms);
                    if (ms.bloque) {
                        const uint8_t *d = ms.bloque->datos;
                        pa_bloques.emplace_back(d, d + bloque_largo(ms.bloque));
                    }
                    resultado_presion_t rp;
                    bool publicar = false;
                    if (ms.analizar) { medicion_pa_analizar(&med, &pa_w, 0, &rp, nullptr, nullptr, nullptr, nullptr); publicar = true; }
                    if (ms.hay_resultado) { rp = ms.resultado; publicar = true; }
                    if (ms.muestra_valida || ms.evento != FP_EV_NINGUNO) cadena_fijar_presion_vivo(&c, ms.presion_x10, ms.fase);
                    if (publicar) {
                        uint32_t id = cadena_publicar_presion(&c, &rp);
                        fprintf(stderr, "presion %u %u %u %u %d\n", (unsigned)id, rp.codigo, rp.sis_x10, rp.dia_x10, s);
                    }
                }
            }
            cadena_muestra(&c, x, false, &sal);
        }
        if (con_bateria) {   /* como portatil_v5: una lectura por segundo, al cerrar el segundo */
            const float v = bat_v0 + (bat_v1 - bat_v0) * (float)s / (float)segundos;
            bateria_agregar(&bat, (uint16_t)(v * 1000.0f / 5.0f + 0.5f), false);
            cadena_fijar_bateria(&c, bateria_tension_mv(&bat), bateria_soc(&bat), (uint8_t)bateria_estado(&bat));
            if (s % 10 == 0) fprintf(stderr, "bateria %d %u %u %d\n", s, bateria_tension_mv(&bat), bateria_soc(&bat), (int)bateria_estado(&bat));
        }
        const bool recibe = !(s >= hueco_desde && s < hueco_desde + hueco_n);
        if (!recibe) {                                          /* fuera de alcance */
            const char *j = "{\"tipo\":\"enlace\",\"ble\":false,\"bloques\":0,\"perdidos\":0,\"crc\":0,\"kBps\":0.00}";
            registro(1, j, (uint16_t)strlen(j));
            continue;
        }
        for (auto &b : pa_bloques) {                                /* V5: FLUJO_PRESION */
            binario(MSG_BLOQUE, b.data(), b.size());
            bloques++; bytes += (uint32_t)b.size();
        }
        /* mismo orden que prueba_portatil → prueba_cuidador: EVENTOS, ECG, DETECTOR */
        for (uint8_t k = 0; k < sal->n_eventos; k++) {
            resumen_agregar_bloque(&res, sal->eventos[k]->datos, bloque_largo(sal->eventos[k]));
            binario(MSG_BLOQUE, sal->eventos[k]->datos, bloque_largo(sal->eventos[k]));
            bloques++; bytes += (uint32_t)bloque_largo(sal->eventos[k]);
        }
        resumen_agregar_bloque(&res, sal->detector->datos, bloque_largo(sal->detector));
        binario(MSG_BLOQUE, sal->ecg->datos, bloque_largo(sal->ecg));
        binario(MSG_BLOQUE, sal->detector->datos, bloque_largo(sal->detector));
        binario(MSG_VIVO, &sal->vivo, sizeof(vivo_t));
        for (uint8_t i = 0; i < sal->n_urgentes; i++) {
            binario(MSG_EVENTO, &sal->urgentes[i], sizeof(evento_t));
            if (sal->urgentes[i].tipo == EV_ALARMA)
                fprintf(stderr, "alarma %u %u %u %d\n", (unsigned)sal->urgentes[i].id,
                        sal->urgentes[i].p.alarma.codigo, sal->urgentes[i].p.alarma.activa, s);
        }
        bloques += 2;
        uint32_t seg = (uint32_t)(bloque_largo(sal->ecg) + bloque_largo(sal->detector));
        bytes += seg;
        char j[160];
        snprintf(j, sizeof j, "{\"tipo\":\"enlace\",\"ble\":true,\"bloques\":%u,\"perdidos\":0,\"crc\":0,\"kBps\":%.2f}",
                 bloques, seg / 1024.0);
        registro(1, j, (uint16_t)strlen(j));
    }
    fclose(f);
    if (arch_reporte) {
        resumen_enlace(&res, bloques, hueco_n > 0 ? (uint32_t)hueco_n : 0, 0);
        static uint8_t buf[1 + sizeof(resumen_cabecera_t) + RESUMEN_MAX_MIN * sizeof(resumen_minuto_t)
                           + RESUMEN_MAX_ALARMAS * sizeof(registro_alarma_t)
                           + RESUMEN_MAX_PRESIONES * sizeof(registro_presion_t) + sizeof(resumen_bateria_t)];
        buf[0] = MSG_REPORTE;
        size_t n = resumen_serializar(&res, buf + 1, sizeof(buf) - 1);
        FILE *fr = fopen(arch_reporte, "wb");
        fwrite(buf, 1, n + 1, fr);
        fclose(fr);
    }
    return 0;
}
