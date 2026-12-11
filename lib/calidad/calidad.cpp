/* calidad.cpp — ver calidad.h.
 *
 * CALIDAD_ARTEFACTOS_RUIDO = 2 por segundo: un solo artefacto por forma puede
 * ser un latido real de otra morfología (p. ej. una extrasístole ventricular),
 * que es fisiológico y no debe marcar la señal como ruidosa. Dos en el mismo
 * segundo ya exceden cualquier ritmo plausible de latidos ectópicos. No hay
 * captura con artefactos por forma todavía: revisar con caminar_01. */
#include "calidad.h"

static uint8_t evidencia(const calidad_entrada_t *e)
{
    if (e->muestras_fuera > 0)                            return CALIDAD_DESCONECTADO;
    if (e->muestras_saturadas > 0)                        return CALIDAD_SATURACION;
    if (e->relacion_ruido > CALIDAD_UMBRAL_RUIDO ||
        e->artefactos_forma >= CALIDAD_ARTEFACTOS_RUIDO)  return CALIDAD_RUIDO;
    return CALIDAD_VALIDA;                                /* segundo limpio */
}

bool calidad_es_mala(uint8_t clase)
{
    return clase == CALIDAD_DESCONECTADO || clase == CALIDAD_SATURACION || clase == CALIDAD_RUIDO;
}

void calidad_iniciar(calidad_estado_t *st)
{
    st->clase = CALIDAD_APRENDIENDO;
    st->segundos_limpios = 0;
}

calidad_salida_t calidad_evaluar_1s(calidad_estado_t *st, const calidad_entrada_t *e)
{
    calidad_salida_t s = { CALIDAD_VALIDA, false, false };
    const uint8_t ev = evidencia(e);

    if (ev != CALIDAD_VALIDA) {
        /* Degradar de inmediato (también cambia de una clase mala a otra) */
        st->clase = ev;
        st->segundos_limpios = 0;
    } else if (calidad_es_mala(st->clase)) {
        /* Segundo limpio dentro de una clase mala: se conserva hasta completar la racha */
        if (++st->segundos_limpios >= CALIDAD_S_RECUPERACION) {
            st->clase = CALIDAD_APRENDIENDO;
            st->segundos_limpios = 0;
            s.reaprender = true;
        }
    } else if (st->clase == CALIDAD_APRENDIENDO) {
        /* Termina cuando el QRS terminó de aprender. En el segundo en que se pide
         * reaprender no se llega aquí (se entra por la rama anterior), así que el
         * aprendizaje ya empezó cuando se evalúa esta condición. */
        if (!e->qrs_aprendiendo) st->clase = CALIDAD_VALIDA;
    }
    /* VALIDA con segundo limpio: sigue VALIDA, aunque el QRS esté reaprendiendo solo */

    s.clase = st->clase;
    s.bloquear_reaprendizaje = (st->clase == CALIDAD_SATURACION || st->clase == CALIDAD_DESCONECTADO);
    return s;
}

const char *calidad_nombre(uint8_t clase)
{
    switch (clase) {
    case CALIDAD_VALIDA:       return "valida";
    case CALIDAD_DESCONECTADO: return "desconectado";
    case CALIDAD_SATURACION:   return "saturacion";
    case CALIDAD_RUIDO:        return "ruido";
    case CALIDAD_APRENDIENDO:  return "aprendiendo";
    case CALIDAD_PAUSA_PRESION: return "pausa (presion)";   /* V9 */
    default:                   return "?";
    }
}
