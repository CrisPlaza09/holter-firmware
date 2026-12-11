/* app.js — Dashboard del nodo cuidador (ARQUITECTURA §10).
 * Recibe por WebSocket los mensajes binarios definidos en mensajes_cuidador.h
 * y los decodifica según contratos.h (little-endian). Sin librerías externas. */
'use strict';

const FS = 250;                          // Hz
const VENTANA_S = 5;                     // segundos visibles en la tira
const N_VENTANA = FS * VENTANA_S;
const MSG = { BLOQUE: 1, VIVO: 2, EVENTO: 3 };
const FLUJO = { ECG: 0, PRESION: 1, EVENTOS: 2 };
const EV = { FC: 0, PRESION: 1, ALARMA: 2, ACK: 3, BATERIA: 4, TRANSICION: 5, SYNC: 6 };

// V9: lib/estado. La alarma ya no es un estado (EST_ALARMA, 6, no se emite desde V9)
const NOMBRE_ESTADO = ['arranque', 'monitoreo', 'medición de presión',
                       'descarga del brazalete', 'falla', 'apagado seguro', 'alarma (v3–V8)'];
const FASE_PA = ['', 'Inflando', 'Desinflando: no mover el brazo', 'Calculando la presión…',
                 'Descargando el brazalete'];                 // 4: purga rápida (V6)
// V9: vivo_t.fallas = fisiológicas (VIVO_FIS_*), vivo_t.fallas_tecnicas = técnicas (VIVO_TEC_*).
// Código y prioridad de cada una; `i` = índice ALM_* de lib/alarmas, para elegir la principal con la
// misma regla que el firmware (mayor prioridad; empate: menor índice)
const ALM_FIS = [{ bit: 0x01, codigo: 11, prioridad: 2, i: 0 },   // pausa
                 { bit: 0x02, codigo: 0, prioridad: 1, i: 1 },    // FC alta
                 { bit: 0x04, codigo: 1, prioridad: 1, i: 2 }];   // FC baja
const ALM_TEC = [{ bit: 0x01, codigo: 5, prioridad: 1, i: 3 },    // electrodo
                 { bit: 0x02, codigo: 6, prioridad: 0, i: 4 },    // calidad
                 { bit: 0x04, codigo: 4, prioridad: 1, i: 5 },    // batería baja
                 { bit: 0x08, codigo: 12, prioridad: 1, i: 6 },   // caída de presión (V9)
                 { bit: 0x10, codigo: 13, prioridad: 1, i: 7 },   // microSD (V9)
                 { bit: 0x40, codigo: 8, prioridad: 1, i: 8, neumatica: true },   // V12: sobrepresión, bomba o válvula
                 { bit: 0x20, codigo: 14, prioridad: 2, i: 9 }];  // V12: batería crítica (apagado seguro)
const COD_NEUMATICA = [7, 8, 9];   // V12: AL_SOBREPRESION, AL_FALLA_BOMBA, AL_FALLA_VALVULA
// V12 (ALM-3): pérdida prolongada de comunicación. La portátil trabaja desconectada a propósito (guarda en
// su microSD y envía al reconectarse): el aviso sale solo pasado este tiempo sin enlace (decisión de diseño)
const SIN_COM_S = 30 * 60;
// V12: medición automática de la presión (lib/agenda_pa de la portátil)
const PA_INTERVALO_MIN = 60;
const VIVO_TEC_BATERIA = 0x04;
const NOMBRE_CALIDAD = ['Señal válida', 'Electrodo desconectado', 'Señal saturada',
                        'Exceso de ruido', 'Calibrando detector',
                        'En pausa: midiendo presión'];             // V9 (CALIDAD_PAUSA_PRESION)
// V9: presión alta y baja no son alarmas: la página las informa con cada resultado
// (umbrales habituales en consulta: VERIFICAR con la guía que se cite en el informe)
const PA_ALTA_SIS = 140, PA_ALTA_DIA = 90, PA_BAJA_SIS = 90;
const NOMBRE_ALARMA = ['Frecuencia cardíaca alta', 'Frecuencia cardíaca baja', 'Presión alta',
                       'Presión baja', 'Batería baja', 'Electrodo desconectado',
                       'Mala calidad de señal', 'Sobrepresión en el brazalete', 'Falla de bomba: no llegó a 160 mmHg a tiempo',
                       'Falla de válvula: el brazalete no se desinfla', 'Sin comunicación con el equipo portátil',
                       'Pausa: más de 3 s sin latidos',           // AL_PAUSA (11)
                       'Caída de presión al inflar: medición abortada',   // AL_CAIDA_PRESION (12, V9)
                       'Falla de la microSD',                     // AL_ALMACENAMIENTO (13, V9)
                       'Batería crítica: el equipo se apaga'];    // AL_BATERIA_CRITICA (14, V12)
const NOMBRE_RESULTADO_PA = ['correcta', 'movimiento', 'sobrepresión', 'tiempo máximo (¿fuga?)',
                             'sin oscilaciones', 'abortada', 'inflado insuficiente: inflar más'];

// V7: resultado_presion_t.motivo (fp_motivo_t de lib/fsm_presion), la causa de un aborto
const MOTIVO_ABORTO_PA = ['', 'sobrepresión', 'tiempo máximo de la medición', 'la presión cayó al inflar',
                          'abortada por el programa', 'no llegó a 160 mmHg a tiempo', 'pedido de abortar',
                          'el sensor dejó de responder', 'buffer lleno',
                          'batería baja: no se infla', 'apagado seguro por batería crítica'];   // V12
function textoResultadoPa(x) {
  const base = NOMBRE_RESULTADO_PA[x.codigo] || `código ${x.codigo}`;
  return x.motivo ? `${base}: ${MOTIVO_ABORTO_PA[x.motivo] || `motivo ${x.motivo}`}` : base;
}

const $ = (id) => document.getElementById(id);

/* ------------------------------------------------------------ utilidades */
function hora(tMs) {
  if (tMs < 1e12) return `+${Math.round(tMs / 1000)} s desde el encendido`;   // sin hora sincronizada
  return new Date(tMs).toLocaleTimeString('es-CL');
}

/* ------------------------------------------------ decodificación binaria */
function leerCabecera(dv, o) {
  return {
    magic: dv.getUint32(o, true), flujo: dv.getUint8(o + 5), fs: dv.getUint16(o + 6, true),
    seq: dv.getUint32(o + 8, true), t0: Number(dv.getBigUint64(o + 12, true)),
    nItems: dv.getUint16(o + 20, true), bytesItem: dv.getUint8(o + 22),
    calidad: dv.getUint8(o + 23), frontend: dv.getUint8(o + 24), sesion: dv.getUint16(o + 26, true),
  };
}

function leerEvento(dv, o) {
  const e = { id: dv.getUint32(o, true), t: Number(dv.getBigUint64(o + 4, true)),
              tipo: dv.getUint8(o + 12), estado: dv.getUint8(o + 13) };
  const p = o + 16;
  switch (e.tipo) {
    case EV.FC:      e.fc = dv.getUint16(p, true) / 10; e.calidad = dv.getUint8(p + 2); break;
    case EV.PRESION: e.sis = dv.getUint16(p, true) / 10; e.dia = dv.getUint16(p + 2, true) / 10;
                     e.med = dv.getUint16(p + 4, true) / 10; e.fc = dv.getUint16(p + 6, true) / 10;
                     e.seqIni = dv.getUint32(p + 8, true); e.codigo = dv.getUint8(p + 12);
                     e.nOsc = dv.getUint8(p + 13); e.motivo = dv.getUint8(p + 15); break;   // V7: causa del aborto
    case EV.ALARMA:  e.clase = dv.getUint8(p); e.codigo = dv.getUint8(p + 1);
                     e.activa = dv.getUint8(p + 2) === 1; e.valor = dv.getInt32(p + 4, true); break;
    case EV.ACK:     e.idAlarma = dv.getUint32(p, true); break;
    case EV.BATERIA: e.vbat = dv.getUint16(p, true); e.soc = dv.getUint8(p + 2); e.baja = dv.getUint8(p + 3) === 1; break;
  }
  return e;
}

function leerVivo(dv, o) {
  return {
    t: Number(dv.getBigUint64(o, true)), fc: dv.getUint16(o + 8, true) / 10,
    presion: dv.getUint16(o + 10, true) / 10, vbat: dv.getUint16(o + 12, true),
    soc: dv.getUint8(o + 14), calidad: dv.getUint8(o + 15), estado: dv.getUint8(o + 16),
    fase: dv.getUint8(o + 17), fallasTec: dv.getUint8(o + 18), fallas: dv.getUint8(o + 19),   // V9 (V6–V8: bomba_duty)
    seq: dv.getUint32(o + 20, true),
  };
}

/* ---------------------------------------- filtro de visualización del ECG
 * Mismo filtro que el visualizador del avance: promedio móvil N=5 (cero en
 * 50 Hz) + pasa-altos de primer orden a 0,5 Hz. Solo para mostrar; el crudo
 * es el que se guarda y transmite. */
const filtro = {
  ma: [0, 0, 0, 0, 0], i: 0, x1: 0, y1: 0, iniciado: false,
  a: 1 / (1 + 2 * Math.PI * 0.5 / FS),
  paso(x) {
    if (!this.iniciado) { this.ma.fill(x); this.x1 = x; this.iniciado = true; }
    this.ma[this.i] = x; this.i = (this.i + 1) % 5;
    const m = this.ma.reduce((s, v) => s + v, 0) / 5;
    const y = this.a * (this.y1 + m - this.x1);
    this.x1 = m; this.y1 = y;
    return y;
  },
};

/* ---------------------------------------------- tira de ECG en barrido
 * Las muestras llegan en ráfagas de 1 s; se reproducen a 250 muestras/s
 * con ~1 s de retardo, como un monitor de cabecera. */
const tira = {
  cola: [], buf: new Float32Array(N_VENTANA), pos: 0, acumulado: 0, tPrevio: 0, escala: 400,
  canvas: $('ecg'), ctx: null,
  iniciar() {
    this.ctx = this.canvas.getContext('2d');
    const ajustar = () => {
      const r = window.devicePixelRatio || 1;
      this.canvas.width = this.canvas.clientWidth * r;
      this.canvas.height = this.canvas.clientHeight * r;
    };
    window.addEventListener('resize', ajustar); ajustar();
    requestAnimationFrame((t) => this.cuadro(t));
  },
  agregar(muestras) {
    for (const x of muestras) this.cola.push(filtro.paso(x));
    if (this.cola.length > 2 * FS) this.cola.splice(0, this.cola.length - FS);   // alcanzar si hay atraso
  },
  cuadro(t) {
    const dt = this.tPrevio ? Math.min(t - this.tPrevio, 200) : 0;
    this.tPrevio = t;
    this.acumulado += dt * FS / 1000;
    while (this.acumulado >= 1 && this.cola.length) {
      this.buf[this.pos] = this.cola.shift();
      this.pos = (this.pos + 1) % N_VENTANA;
      this.acumulado -= 1;
    }
    if (!this.cola.length) this.acumulado = 0;
    this.dibujar();
    requestAnimationFrame((t2) => this.cuadro(t2));
  },
  dibujar() {
    const { ctx, canvas } = this, W = canvas.width, H = canvas.height;
    ctx.clearRect(0, 0, W, H);
    // cuadrícula de papel: 0,04 s fina y 0,2 s gruesa
    const pxS = W / VENTANA_S;
    for (let k = 0, x = 0; x <= W; k++, x = k * pxS * 0.04) {
      ctx.strokeStyle = k % 5 ? '#f3d9d3' : '#e6aca1';
      ctx.lineWidth = k % 5 ? 1 : 1.5;
      ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, H); ctx.stroke();
    }
    const paso = pxS * 0.04;
    for (let k = 0, y = H / 2; y <= H; k++, y = H / 2 + k * paso) {
      for (const yy of [y, H - y]) {
        ctx.strokeStyle = k % 5 ? '#f3d9d3' : '#e6aca1';
        ctx.lineWidth = k % 5 ? 1 : 1.5;
        ctx.beginPath(); ctx.moveTo(0, yy); ctx.lineTo(W, yy); ctx.stroke();
      }
    }
    // escala vertical adaptativa (lenta)
    let max = 50;
    for (const v of this.buf) max = Math.max(max, Math.abs(v));
    this.escala += (max * 1.25 - this.escala) * 0.02;
    // trazo con un hueco delante del cursor
    ctx.strokeStyle = '#1d2b3a'; ctx.lineWidth = 2 * (window.devicePixelRatio || 1);
    ctx.lineJoin = 'round';
    ctx.beginPath();
    const hueco = Math.round(FS * 0.08);
    let levantar = true;
    for (let i = 0; i < N_VENTANA; i++) {
      const d = (i - this.pos + N_VENTANA) % N_VENTANA;
      if (d < hueco) { levantar = true; continue; }
      const x = i * W / N_VENTANA, y = H / 2 - this.buf[i] / this.escala * (H / 2);
      if (levantar) { ctx.moveTo(x, y); levantar = false; } else ctx.lineTo(x, y);
    }
    ctx.stroke();
  },
};

/* ------------------------------------------------------------- alarmas */
const alarmas = new Map();   // id de activación → {codigo, clase, t, estado}

function registrarEvento(e) {
  if (e.tipo === EV.ALARMA) {
    if (e.activa) {
      if (!alarmas.has(e.id)) alarmas.set(e.id, { codigo: e.codigo, t: e.t, estado: 'activa', valor: e.valor });
    } else {
      // fin de alarma: cerrar la activación más reciente del mismo código
      const abiertas = [...alarmas.entries()].filter(([, a]) => a.codigo === e.codigo && a.estado !== 'finalizada');
      if (abiertas.length) { const [, a] = abiertas[abiertas.length - 1]; a.estado = 'finalizada'; a.tFin = e.t; }
    }
    dibujarAlarmas();
  } else if (e.tipo === EV.ACK) {
    const a = alarmas.get(e.idAlarma);
    if (a && a.estado === 'activa') { a.estado = 'confirmada'; a.tAck = e.t; dibujarAlarmas(); }
  } else if (e.tipo === EV.PRESION) {
    registrarPresion(e);
  } else if (e.tipo === EV.BATERIA) {
    mostrarBateria(e.soc, e.vbat, e.baja);
  }
}

function dibujarAlarmas() {
  const lista = $('alarmas');
  lista.replaceChildren();
  const orden = [...alarmas.entries()].sort((a, b) => b[1].t - a[1].t);
  $('sin-alarmas').hidden = orden.length > 0;
  for (const [id, a] of orden) {
    const li = document.createElement('li');
    li.className = 'alarma'; li.dataset.estado = a.estado;
    const nombre = document.createElement('span');
    nombre.className = 'alarma-nombre';
    nombre.textContent = NOMBRE_ALARMA[a.codigo] || `Alarma ${a.codigo}`;
    const meta = document.createElement('span');
    meta.className = 'alarma-meta';
    const estados = { activa: 'activa', confirmada: 'confirmada', finalizada: 'finalizada' };
    meta.textContent = `${hora(a.t)}, ${estados[a.estado]}`;
    li.append(nombre);
    if (a.estado === 'activa') {
      const b = document.createElement('button');
      b.textContent = 'Confirmar';
      b.addEventListener('click', () => { enviar({ op: 'ack', id }); b.disabled = true; b.textContent = 'Enviando…'; });
      li.append(b);
    } else {
      li.append(document.createElement('span'));
    }
    li.append(meta);
    lista.append(li);
  }
}

/* ------------------------------------------------------ presión arterial (V5) */
const presiones = new Map();   // id del EV_PRESION → evento (llegan dos veces: bloque e indicación)

function textoPresion(e) {
  return e.codigo === 0 ? `${Math.round(e.sis)}/${Math.round(e.dia)}` : '--/--';
}

/* V9: aviso de presión alta o baja para un resultado (no es una alarma del equipo) */
function avisoPresion(e) {
  if (e.codigo === 0) {
    if (e.sis >= PA_ALTA_SIS || e.dia >= PA_ALTA_DIA) return { tipo: 'alta', texto: `Presión alta (≥ ${PA_ALTA_SIS}/${PA_ALTA_DIA} mmHg)` };
    if (e.sis <= PA_BAJA_SIS) return { tipo: 'baja', texto: `Presión baja (PAS ≤ ${PA_BAJA_SIS} mmHg)` };
    return null;
  }
  if (e.codigo === 6 && !e.motivo)   // inflado insuficiente del análisis: la PAS quedó sobre ~140
    return { tipo: 'alta', texto: 'Probable presión alta: la PAS superó lo que se puede medir inflando a 160 mmHg' };
  return null;
}

function registrarPresion(e) {
  if (presiones.has(e.id)) return;
  presiones.set(e.id, e);
  const orden = [...presiones.values()].sort((a, b) => b.t - a.t);
  const ultima = orden[0];
  const ultimaOk = orden.find((x) => x.codigo === 0);
  const av = avisoPresion(ultima);
  const elAviso = $('pa-aviso');
  elAviso.hidden = !av;
  if (av) { elAviso.textContent = `${av.texto}, medición de las ${hora(ultima.t)}`; elAviso.dataset.tipo = av.tipo; }
  if (ultimaOk) {
    $('pa').textContent = textoPresion(ultimaOk);
    let d = `Media ${Math.round(ultimaOk.med)} mmHg`;
    if (ultimaOk.fc) d += `, FC ${Math.round(ultimaOk.fc)} lpm`;
    d += `, medida a las ${hora(ultimaOk.t)}`;
    if (ultima !== ultimaOk) d += `. Última medición interrumpida (${textoResultadoPa(ultima)})`;
    $('pa-detalle').textContent = d;
  } else {
    $('pa-detalle').textContent = `Medición interrumpida (${textoResultadoPa(ultima)}) a las ${hora(ultima.t)}`;
  }
  const lista = $('pa-historial');
  lista.replaceChildren();
  for (const x of orden.slice(0, 8)) {
    const li = document.createElement('li');
    li.dataset.ok = x.codigo === 0 ? 'si' : 'no';
    const a = document.createElement('span');
    a.textContent = hora(x.t);
    const b = document.createElement('span');
    b.textContent = x.codigo === 0 ? `${textoPresion(x)} mmHg (PAM ${Math.round(x.med)})`
                                   : textoResultadoPa(x);
    const avx = avisoPresion(x);
    if (avx) { b.textContent += avx.tipo === 'baja' ? ' · baja' : ' · alta'; li.dataset.aviso = avx.tipo; }
    li.append(a, b);
    lista.append(li);
  }
  if (ultima.id === e.id) { curva.resultado = e; curva.midiendo = false; curva.dibujar(); }   // terminó
  mostrarProxima(orden);
}

/* V12: próxima medición automática, APROXIMADA: la portátil mide sola cada PA_INTERVALO_MIN desde que
 * EMPIEZA la última medición; la página conoce la hora del resultado (~1,5 min después del inicio).
 * No cuenta reintentos ni reinicios del equipo (tras un reinicio hace falta otra medición manual). */
function mostrarProxima(orden) {
  const el = $('pa-proxima');
  if (!el) return;
  const ult = orden.find((x) => x.motivo !== 9);        // la saltada por batería baja no cuenta
  if (!ult || ult.t < 1e12) { el.textContent = 'Medición automática: después de la primera medición pedida con el botón, cada 1 h.'; return; }
  const prox = new Date(ult.t + PA_INTERVALO_MIN * 60000 - 90000);
  el.textContent = `Próxima medición automática ≈ ${prox.toLocaleTimeString('es-CL', { hour: '2-digit', minute: '2-digit' })} ` +
    '(cada 1 h desde la última; "Medir presión" reinicia la cuenta)';
}

/* Curva de la medición: bloques FLUJO_PRESION (mmHg × 1000, fs × 10 en la cabecera).
 * Mientras se mide, la presión de vivo_t (1 por segundo); al terminar, la curva completa. */
const curva = {
  bloques: new Map(), vivo: [], resultado: null, midiendo: false, canvas: $('pa-curva'),
  agregarBloque(c, dv, o) {
    const m = new Float32Array(c.nItems);
    for (let i = 0; i < c.nItems; i++) m[i] = dv.getInt32(o + 4 * i, true) / 1000;
    this.bloques.set(c.seq, { t0: c.t0, fs: c.fs / 10 || 11.5, m });
    if (this.bloques.size > 64) this.bloques.delete(Math.min(...this.bloques.keys()));
    if (this.resultado && c.seq >= this.resultado.seqIni) this.dibujar();
  },
  vivoMuestra(v) {
    const empieza = v.fase > 0 && !this.midiendo, termina = v.fase === 0 && this.midiendo;
    if (empieza) { this.vivo = []; this.resultado = null; }
    this.midiendo = v.fase > 0;
    if (this.midiendo) this.vivo.push(v.presion);
    if (this.midiendo || termina) this.dibujar();
  },
  puntos() {
    if (this.midiendo || !this.resultado) return { y: this.vivo, fs: 1 };
    const y = [];
    let fs = 11.5;
    for (let s = this.resultado.seqIni; this.bloques.has(s); s++) {
      const b = this.bloques.get(s);
      fs = b.fs;
      for (const v of b.m) y.push(v);
    }
    return { y, fs };
  },
  dibujar() {
    const { y, fs } = this.puntos();
    const cv = this.canvas;
    cv.hidden = y.length < 2;
    if (cv.hidden) return;
    const k = window.devicePixelRatio || 1;
    cv.width = (cv.clientWidth || 300) * k;
    cv.height = (cv.clientHeight || 150) * k;
    const ctx = cv.getContext('2d');
    if (!ctx) return;
    const W = cv.width, H = cv.height, m = 34 * k;           // V12: curva más grande, letra más grande
    ctx.clearRect(0, 0, W, H);
    const hi = Math.max(180, ...y) + 5;
    const X = (i) => m + (W - 1.5 * m) * i / (y.length - 1);
    const Y = (p) => H - m - (H - 1.5 * m) * Math.max(p, 0) / hi;
    ctx.font = `${12 * k}px system-ui, sans-serif`;
    ctx.fillStyle = '#5d6470';
    ctx.strokeStyle = '#f3d9d3';
    ctx.lineWidth = k;
    for (let p = 0; p <= hi; p += 20) {
      ctx.beginPath(); ctx.moveTo(m, Y(p)); ctx.lineTo(W, Y(p)); ctx.stroke();
      ctx.fillText(String(p), 2 * k, Y(p) + 3 * k);
    }
    const r = this.resultado;
    if (r && r.codigo === 0 && !this.midiendo) {
      ctx.setLineDash([4 * k, 3 * k]);
      ctx.strokeStyle = '#b3261e';
      ctx.fillStyle = '#b3261e';
      ctx.lineWidth = 1.5 * k;
      for (const [p, nombre] of [[r.sis, 'PAS'], [r.dia, 'PAD']]) {
        ctx.beginPath(); ctx.moveTo(m, Y(p)); ctx.lineTo(W, Y(p)); ctx.stroke();
        ctx.fillText(`${nombre} ${Math.round(p)}`, W - 70 * k, Y(p) - 4 * k);
      }
      ctx.setLineDash([]);
    }
    ctx.strokeStyle = '#1d2b3a'; ctx.lineWidth = 1.5 * k; ctx.beginPath();
    y.forEach((p, i) => (i ? ctx.lineTo(X(i), Y(p)) : ctx.moveTo(X(i), Y(p))));
    ctx.stroke();
    ctx.fillStyle = '#5d6470';
    ctx.fillText(`${Math.round((y.length - 1) / fs)} s`, W - 36 * k, H - 10 * k);
  },
};

function mostrarMedicion(v) {
  const el = $('pa-medicion');
  el.dataset.fase = v.fase;
  let texto = v.fase > 0 ? `${FASE_PA[v.fase] || 'Midiendo'} · ${Math.round(v.presion)} mmHg`
                         : `Brazalete: ${Math.round(v.presion)} mmHg`;
  el.textContent = texto;
  $('b-abortar').hidden = !(v.fase === 1 || v.fase === 2);
  medir.vivo(v);
  curva.vivoMuestra(v);
}

/* V6: botón "Medir presión". La portátil no responde el pedido directamente: si en 4 vivo_t
 * (≈ 4 s) la fase sigue en 0, no empezó (brazalete con aire, sin tara o sin sensor) y se avisa. */
const medir = {
  pendiente: false, esperas: 0, conectado: false, fase: 0,
  boton: () => $('b-medir'),
  pedir() {
    if (this.fase > 0 || this.pendiente) return;
    enviar({ op: 'medir' });
    this.pendiente = true; this.esperas = 0;
    $('pa-aviso-medir').hidden = true;
    this.actualizar();
  },
  vivo(v) {
    this.fase = v.fase;
    if (this.pendiente) {
      if (v.fase > 0) this.pendiente = false;
      else if (++this.esperas >= 4) {
        this.pendiente = false;
        const a = $('pa-aviso-medir');
        a.textContent = 'La portátil no empezó a medir. Revisar que el brazalete esté desinflado, ' +
                        'que el sensor esté tarado y que el equipo tenga la versión V6.';
        a.hidden = false;
      }
    }
    if (v.fase > 0) $('pa-aviso-medir').hidden = true;
    this.actualizar();
  },
  enlace(ble) { this.conectado = ble; this.actualizar(); },
  actualizar() {
    const b = this.boton();
    b.disabled = !this.conectado || this.fase > 0 || this.pendiente;
    b.textContent = this.pendiente ? 'Pedido enviado…' : (this.fase > 0 ? 'Midiendo…' : 'Medir presión');
  },
};

/* Tara en dos pasos: el primer clic pide desconectar la manguera */
function iniciarBotonesPresion() {
  const tara = $('b-tara');
  let espera = null;
  tara.addEventListener('click', () => {
    if (tara.dataset.confirmar !== 'si') {
      tara.dataset.confirmar = 'si';
      tara.textContent = 'Manguera desconectada: tarar';
      espera = setTimeout(() => { tara.dataset.confirmar = 'no'; tara.textContent = 'Tarar sensor'; }, 8000);
      return;
    }
    clearTimeout(espera);
    enviar({ op: 'tara' });
    tara.dataset.confirmar = 'no';
    tara.textContent = 'Tara pedida';
    setTimeout(() => { tara.textContent = 'Tarar sensor'; }, 3000);
  });
  $('b-abortar').addEventListener('click', () => enviar({ op: 'abortar' }));
  $('b-medir').addEventListener('click', () => medir.pedir());
  medir.actualizar();
}

/* ------------------------------------------------------------- batería (V5)
 * El % lo calcula la portátil (lib/bateria: promedio de 20 s de la tensión del divisor en
 * GPIO32 y la tabla Li-ion 2S de Estimador_SoC.ino); aquí solo se muestra. soc = 255: sin
 * medición (sin divisor o el pin bajo 3 V). "Baja" es la alarma de batería (V9: bit VIVO_TEC_BATERIA
 * de fallas_tecnicas). */
const fmtV = (mv) => (mv / 1000).toFixed(2).replace('.', ',');

function mostrarBateria(soc, vbat, baja) {
  const barra = $('bat-barra'), dd = $('bateria'), ddv = $('bateria-v');
  if (soc === 255) {
    barra.dataset.estado = 'sin';
    $('bat-nivel').style.width = '0';
    $('bat-texto').textContent = 'Batería: sin medición';
    dd.textContent = 'sin medición'; dd.dataset.estado = 'sin';
    ddv.textContent = '--';
    return;
  }
  const estado = baja ? 'baja' : (soc <= 25 ? 'media' : 'ok');
  barra.dataset.estado = estado;
  barra.title = `Batería del equipo portátil: ${soc} %, ${fmtV(vbat)} V`;
  $('bat-nivel').style.width = `${Math.min(100, Math.max(0, soc))}%`;
  $('bat-texto').textContent = baja ? `${soc} % · batería baja` : `${soc} %`;
  dd.textContent = baja ? `${soc} % · BAJA: cargar pronto` : `${soc} %`;
  dd.dataset.estado = estado;
  ddv.textContent = `${fmtV(vbat)} V (${fmtV(vbat / 2)} V por celda)`;
}

/* ----------------------------------------------------------- telemetría */
function mostrarVivo(v) {
  $('fc').textContent = v.fc > 0 ? Math.round(v.fc) : '--';
  const c = $('calidad');
  c.dataset.clase = v.calidad;
  c.textContent = NOMBRE_CALIDAD[v.calidad] || '';
  $('estado').textContent = NOMBRE_ESTADO[v.estado] || v.estado;
  mostrarAvisoAlarma(v);
  $('hora').textContent = hora(v.t);
  mostrarMedicion(v);
  mostrarBateria(v.soc, v.vbat, (v.fallasTec & VIVO_TEC_BATERIA) !== 0);
}

/* Aviso de alarma (V9: depende de los bits de alarma, no del estado): la principal y si está
 * confirmada; las fisiológicas y las técnicas se nombran por separado */
function mostrarAvisoAlarma(v) {
  const aviso = $('aviso-alarma');
  const activas = [...ALM_FIS.filter((a) => v.fallas & a.bit).map((a) => ({ ...a, clase: 'fisiológica' })),
                   ...ALM_TEC.filter((a) => v.fallasTec & a.bit).map((a) => ({ ...a, clase: 'técnica' }))];
  if (!activas.length) { aviso.hidden = true; return; }
  activas.sort((a, b) => b.prioridad - a.prioridad || a.i - b.i);
  for (const a of activas) {             // V12: la falla neumática toma el código del último EV_ALARMA (7, 8 o 9)
    if (!a.neumatica) continue;
    const r = [...alarmas.values()].filter((x) => COD_NEUMATICA.includes(x.codigo) && x.estado !== 'finalizada').pop();
    if (r) a.codigo = r.codigo;
  }
  const p = activas[0];
  const registro = [...alarmas.values()].filter((a) => a.codigo === p.codigo && a.estado !== 'finalizada').pop();
  const confirmada = registro && registro.estado === 'confirmada';
  let texto = `ALARMA ${p.clase}: ${NOMBRE_ALARMA[p.codigo]} (${confirmada ? 'confirmada' : 'sin confirmar'})`;
  if (activas.length > 1) texto += ` · además: ${activas.slice(1).map((a) => NOMBRE_ALARMA[a.codigo]).join(', ')}`;
  if (activas.some((a) => a.codigo === 14)) texto += ' · el equipo guardó los datos y se va a dormir: cargar la batería';
  aviso.textContent = texto;
  aviso.dataset.confirmada = confirmada ? 'si' : 'no';
  aviso.hidden = false;
}

function mostrarEnlace(j) {
  const e = $('enlace');
  e.dataset.estado = j.ble ? 'conectado' : 'buscando';
  e.textContent = j.ble ? 'Dispositivo portátil conectado' : 'Buscando el dispositivo portátil…';
  let txt = `${j.bloques} bloques, ${j.perdidos} perdidos, ${j.crc} con error, ${j.kBps.toFixed(2)} kB/s`;
  if (j.sd !== undefined)                                      // V10: microSD y hora del cuidador
    txt += j.sd ? ` · microSD del cuidador: ${j.guardados} guardados${j.errores_sd ? `, ${j.errores_sd} errores` : ''}`
                : ' · cuidador sin microSD';
  if (j.hora === false) txt += ' · sin hora todavía';
  if (j.pausa) txt += ' · histórico en pausa mientras haya alguien conectado (se reanuda al desconectarse)';   // V11.8
  else if (j.pidiendo) txt += ` · recuperando histórico (${j.hist} bloques)${j.freno ? ', más lento con la página abierta' : ''}`;
  else if (j.hist) txt += ` · histórico al día (${j.hist} bloques recuperados)`;
  if (j.restante) txt += ` · la página se apaga en ${Math.ceil(j.restante / 60)} min (botón del cuidador para seguir)`;   // modo con botón
  $('estadisticas').textContent = txt;
  mostrarSinComunicacion(j);
  medir.enlace(j.ble);
}

/* V12 (ALM-3): pérdida prolongada de comunicación con la portátil (la cuenta la lleva el cuidador) */
function minutos(s) {
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60);
  return h ? `${h} h ${m} min` : `${m} min`;
}
function mostrarSinComunicacion(j) {
  const el = $('aviso-com');
  if (!el) return;
  const s = j.sin_ble_s || 0;
  const prolongada = !j.ble && s >= SIN_COM_S;
  el.hidden = !prolongada;
  if (prolongada)
    el.textContent = `ALARMA técnica: ${NOMBRE_ALARMA[10]} ${j.visto === false ? 'desde que se encendió el cuidador,' : 'hace'} ` +
      `${minutos(s)}. El equipo sigue registrando en su microSD y enviará todo al reconectarse; acercarlo al cuidador.`;
}

/* ------------------------------------------------------------ WebSocket */
let ws = null;

function enviar(obj) { if (ws && ws.readyState === 1) ws.send(JSON.stringify(obj)); }

function alMensaje(ev) {
  if (typeof ev.data === 'string') {
    const j = JSON.parse(ev.data);
    if (j.tipo === 'enlace') mostrarEnlace(j);
    return;
  }
  const dv = new DataView(ev.data);
  const tipo = dv.getUint8(0);
  if (tipo === MSG.VIVO) { mostrarVivo(leerVivo(dv, 1)); return; }
  if (tipo === MSG.EVENTO) { registrarEvento(leerEvento(dv, 1)); return; }
  if (tipo !== MSG.BLOQUE) return;

  const c = leerCabecera(dv, 1);
  const o = 1 + 32;
  if (c.flujo === FLUJO.ECG) {
    const m = new Array(c.nItems);
    for (let i = 0; i < c.nItems; i++) m[i] = dv.getInt16(o + 2 * i, true);
    tira.agregar(m);
  } else if (c.flujo === FLUJO.EVENTOS) {
    for (let i = 0; i < c.nItems; i++) registrarEvento(leerEvento(dv, o + 32 * i));
  } else if (c.flujo === FLUJO.PRESION && c.bytesItem === 4) {
    curva.agregarBloque(c, dv, o);
  }
}

function conectar() {
  ws = new WebSocket(`ws://${location.host}/ws`);
  ws.binaryType = 'arraybuffer';
  ws.onopen = () => enviar({ op: 'hora', t: Date.now() });   // el navegador da la hora al sistema
  ws.onmessage = alMensaje;
  ws.onclose = () => {
    medir.enlace(false);
    $('enlace').dataset.estado = 'buscando';
    $('enlace').textContent = 'Sin conexión con el nodo cuidador; reintentando…';
    setTimeout(conectar, 2000);
  };
}

tira.iniciar();
iniciarBotonesPresion();
conectar();
