/* acumulado.js — Lo guardado en la microSD del nodo cuidador (V11.8).
 *
 *   GET /api/cobertura (cada 5 s) → estado del histórico y, por flujo, recibidos, ausentes y faltantes.
 *   Es liviano: el cuidador lo arma con lo que tiene en RAM, sin leer la tarjeta.
 *
 * Demuestra el almacenamiento y el envío por partes: mientras alguien está conectado al cuidador el
 * histórico queda EN PAUSA (la barra muestra el hueco y "faltan N s"); al desconectarse, el cuidador lo
 * trae desde donde quedó, y al volver a abrir la página el hueco está relleno. La comparación bloque a
 * bloque de las dos microSD (y el ECG de ambas) se hace en el PC con tools/comparar_tarjetas.py.
 *
 * V10–V11.7 también dibujaba el ECG leído de la microSD (/api/ecg) y los tramos con su hora; se quitó en
 * V11.8 porque leer la tarjeta desde la tarea de red reiniciaba al cuidador. El ECG en vivo sigue en la
 * página principal.
 *
 * V12 (04-12-2026): además de cuánto ECG falta, cuánto TARDARÁ en completarse. La velocidad se mide
 * entre dos consultas mientras el histórico corre (segundos de ECG que llegan por segundo de reloj);
 * si todavía no se pudo medir (por ejemplo, en pausa porque alguien mira la página), se usa la medida
 * en la placa el 16-11: ~19 kB/s de histórico contra ~0,66 kB/s de datos en vivo ≈ 29 veces el tiempo
 * real (ESTIMACIÓN; el resto de los flujos viaja junto con el ECG). */
'use strict';
(function () {
  const A = (id) => document.getElementById(id);
  const REFRESCO_MS = 5000;
  let cob = null;
  const VELOCIDAD_ESTIMADA = 19 / 0.66;                  // s de ECG por s de reloj (16-11, estimación)
  let anterior = null, velocidad = null;                 // velocidad medida (suavizada)

  /* Actualiza la velocidad con la consulta anterior si el histórico corría en ambas */
  function medirVelocidad(r, faltan) {
    const ahora = Date.now();
    const corre = !r.pausa && r.ble && r.pidiendo;
    if (anterior && corre && anterior.corre) {
      const dt = (ahora - anterior.t) / 1000, df = anterior.faltan - faltan;
      if (dt >= 2 && df > 0) {
        const v = df / dt;
        velocidad = velocidad === null ? v : 0.5 * velocidad + 0.5 * v;
      }
    }
    anterior = { t: ahora, faltan, corre };
  }

  function eta(faltan) {
    const v = velocidad !== null ? velocidad : VELOCIDAD_ESTIMADA;
    return { s: Math.max(1, faltan / v), medida: velocidad !== null };
  }

  function duracion(s) {
    s = Math.round(s);
    if (s < 60) return `${s} s`;
    const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), r = s % 60;
    return h ? `${h} h ${m} min` : `${m} min ${r} s`;
  }

  function mostrar(r) {
    const est = A('a-estado'), pend = A('a-pendiente');
    pend.textContent = '';
    if (!r.sd) { est.textContent = 'El cuidador no tiene microSD: solo se ve lo que llega en vivo.'; return; }
    const d = r.d;
    if (!d || d.sesion === null || d.sesion === undefined) { est.textContent = 'Aún no hay datos guardados en el cuidador.'; return; }
    const ses = `S${String(d.sesion).padStart(4, '0')}`;
    const f = d.flujos;
    const faltan = f.ecg.faltan;
    let enlace;
    if (r.pausa) enlace = 'histórico EN PAUSA mientras haya alguien conectado al cuidador';
    else if (r.pidiendo) enlace = `recuperando el histórico de la portátil${r.freno ? ' (frenado)' : ''}…`;
    else enlace = r.ble ? 'al día con la portátil' : 'portátil desconectada (guarda en su microSD y enviará al reconectarse)';
    est.textContent = `Sesión ${ses} · ${enlace} · ${r.guardados} bloques guardados y ${r.hist} recuperados por ` +
      `histórico desde que se encendió el cuidador${r.errores ? ` · ${r.errores} errores o descartes` : ''}`;
    medirVelocidad(r, faltan);
    if (faltan > 0) {
      const e = eta(faltan);
      const t = `~${duracion(e.s)}${e.medida ? '' : ' (estimado)'}`;
      if (r.pausa)
        pend.textContent = `Faltan ${duracion(faltan)} de ECG que están en la portátil: se traen al desconectarse de la red del cuidador ` +
          `y tardarán ${t} en completarse.`;
      else if (r.ble)
        pend.textContent = `Faltan ${duracion(faltan)} de ECG que están en la portátil: llegando; se completan en ${t}.`;
      else
        pend.textContent = `Faltan ${duracion(faltan)} de ECG que están en la portátil: se completarán ${t} después de que se conecte.`;
    }
    else if (f.ecg.max >= 0) pend.textContent = 'ECG completo: no falta nada de lo que la portátil tiene.';

    const filas = [];
    const fila = (nombre, x, tiempo) => filas.push(
      `<tr><td>${nombre}</td><td>${x.n}</td><td>${x.aus}</td><td${x.faltan ? ' class="falta"' : ''}>${x.faltan}</td><td>${tiempo}</td></tr>`);
    fila('ECG (1 bloque = 1 s)', f.ecg, duracion(f.ecg.n));
    fila('Presión', f.pre, `${f.pre.n} bloques`);
    fila('Eventos', f.evt, `${f.evt.n} bloques`);
    fila('Detector QRS', f.det, duracion(f.det.n));
    A('a-flujos').innerHTML = filas.join('');

    if (d.listas === false || !f.ecg.recibidos) {
      A('a-tramos').textContent = 'Demasiados tramos para dibujar la barra (sesión con muchos cortes): ver los números de la tabla.';
      return;
    }
    A('a-tramos').textContent = f.ecg.recibidos.length
      ? `Tramos de ECG en la microSD: ${f.ecg.recibidos.map(([a, b]) => `${a}–${b}`).join(', ')}` : '';
    dibujar(f.ecg);
  }

  const color = (v) => getComputedStyle(document.documentElement).getPropertyValue(v).trim() || '#888';

  function dibujar(x) {
    const c = A('a-cobertura');
    const ancho = c.clientWidth || 800, alto = 28, dpr = window.devicePixelRatio || 1;
    c.width = ancho * dpr; c.height = alto * dpr;
    const g = c.getContext('2d');
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, ancho, alto);
    if (x.max < 0) return;
    const px = (s) => (s / (x.max + 1)) * ancho;
    g.fillStyle = color('--grilla-fina'); g.fillRect(0, 0, ancho, alto);           // falta
    g.fillStyle = color('--tinta-suave');
    for (const [a, b] of x.ausentes) g.fillRect(px(a), 0, Math.max(1, px(b + 1) - px(a)), alto);
    g.fillStyle = color('--calma');
    for (const [a, b] of x.recibidos) g.fillRect(px(a), 0, Math.max(1, px(b + 1) - px(a)), alto);
  }

  async function actualizar() {
    try {
      const r = await fetch('/api/cobertura');
      if (r.ok) { cob = await r.json(); mostrar(cob); }
    } catch (e) { A('a-estado').textContent = 'El cuidador no responde.'; }
  }
  window.actualizarAcumulado = actualizar;               // para las pruebas
  window.alBloqueVivo = () => {};                         // reporte.js reenvía el vivo: aquí no se usa

  actualizar();
  setInterval(actualizar, REFRESCO_MS);
})();
