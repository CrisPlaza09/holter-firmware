/* reporte.js — Reporte acumulado de la sesión (lib/resumen/resumen.h).
 * Pide el reporte al nodo cuidador por el WebSocket con {"op":"reporte"} y recibe
 * [4][cabecera 76 B][n_minutos × 14 B][n_alarmas × 36 B][n_presiones × 24 B][batería 36 B]
 * (versión 3, V5), little-endian. Las versiones 1 (sin presiones) y 2 (sin batería) también se leen.
 * Se actualiza cada 30 s. Sin librerías externas. */
'use strict';

const MSG_REPORTE = 4;
const REFRESCO_MS = 30000;
// Mismos textos que app.js (contratos.h)
const NOMBRE_CALIDAD = ['Señal válida', 'Electrodo desconectado', 'Señal saturada',
                        'Exceso de ruido', 'Calibrando detector', 'En pausa: midiendo presión'];
const NOMBRE_ALARMA = ['Frecuencia cardíaca alta', 'Frecuencia cardíaca baja', 'Presión alta',
                       'Presión baja', 'Batería baja', 'Electrodo desconectado',
                       'Mala calidad de señal', 'Sobrepresión en el brazalete', 'Falla de bomba',
                       'Falla de válvula', 'Sin comunicación', 'Pausa: más de 3 s sin latidos',
                       'Caída de presión al inflar: medición abortada', 'Falla de la microSD',
                       'Batería crítica'];   // V9: 12, 13, 14 (reservado)
const PRIORIDAD = ['baja', 'media', 'alta'];
const NOMBRE_RESULTADO_PA = ['correcta', 'movimiento', 'sobrepresión', 'tiempo máximo (¿fuga?)',
                             'sin oscilaciones', 'abortada', 'inflado insuficiente'];

const $ = (id) => document.getElementById(id);
let ultimo = null;

/* ------------------------------------------------------------ formato */
function hora(tMs, sincronizada) {
  if (!sincronizada || tMs < 1e12) return `+${Math.round(tMs / 1000)} s desde el encendido`;
  return new Date(tMs).toLocaleTimeString('es-CL');
}
function duracion(ms) {
  const s = Math.round(ms / 1000);
  if (s < 60) return `${s} s`;
  const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), r = s % 60;
  return h ? `${h} h ${m} min` : `${m} min ${r} s`;
}
const pct = (a, b) => (b ? `${(100 * a / b).toFixed(1).replace('.', ',')} %` : '--');
const lpm = (x10) => (x10 ? `${(x10 / 10).toFixed(0)} lpm` : '--');

/* ------------------------------------------------------------ decodificación */
function leerReporte(dv, o) {
  const c = {
    version: dv.getUint8(o), sincronizada: dv.getUint8(o + 1) === 1, sesion: dv.getUint16(o + 2, true),
    tInicio: Number(dv.getBigUint64(o + 4, true)), tUltimo: Number(dv.getBigUint64(o + 12, true)),
    sRecibidos: dv.getUint32(o + 20, true), sFcValidos: dv.getUint32(o + 24, true),
    fcMin: dv.getUint16(o + 28, true), fcMax: dv.getUint16(o + 30, true), fcSuma: dv.getUint32(o + 32, true),
    sCalidad: [0, 1, 2, 3, 4].map((i) => dv.getUint32(o + 36 + 4 * i, true)),
    bloques: dv.getUint32(o + 56, true), perdidos: dv.getUint32(o + 60, true), crc: dv.getUint32(o + 64, true),
    primerMinuto: dv.getUint16(o + 68, true), nMinutos: dv.getUint16(o + 70, true), nAlarmas: dv.getUint16(o + 72, true),
    nPresiones: dv.getUint8(o) >= 2 ? dv.getUint16(o + 74, true) : 0,
    minutos: [], alarmas: [], presiones: [], bateria: null,
  };
  let p = o + 76;
  for (let i = 0; i < c.nMinutos; i++, p += 14) {
    const sFc = dv.getUint8(p + 8);
    c.minutos.push({
      indice: c.primerMinuto + i, fcMin: dv.getUint16(p, true), fcMax: dv.getUint16(p + 2, true),
      fcMedia: sFc ? dv.getUint32(p + 4, true) / sFc : 0, sFc,
      sCalidad: [0, 1, 2, 3, 4].map((k) => dv.getUint8(p + 9 + k)),
    });
  }
  for (let i = 0; i < c.nAlarmas; i++, p += 36) {
    c.alarmas.push({
      id: dv.getUint32(p, true), tInicio: Number(dv.getBigUint64(p + 4, true)),
      tAck: Number(dv.getBigUint64(p + 12, true)), tFin: Number(dv.getBigUint64(p + 20, true)),
      codigo: dv.getUint8(p + 28), clase: dv.getUint8(p + 29), prioridad: dv.getUint8(p + 30),
      valor: dv.getInt32(p + 32, true),
    });
  }
  for (let i = 0; i < c.nPresiones; i++, p += 24) {
    c.presiones.push({
      id: dv.getUint32(p, true), t: Number(dv.getBigUint64(p + 4, true)),
      sis: dv.getUint16(p + 12, true) / 10, dia: dv.getUint16(p + 14, true) / 10,
      med: dv.getUint16(p + 16, true) / 10, fc: dv.getUint16(p + 18, true) / 10,
      codigo: dv.getUint8(p + 20), nOsc: dv.getUint8(p + 21),
    });
  }
  if (c.version >= 3 && p + 36 <= dv.byteLength && dv.getUint8(p) === 1) {
    c.bateria = {
      socPrimera: dv.getUint8(p + 1), socUltima: dv.getUint8(p + 2), socMin: dv.getUint8(p + 3),
      mvPrimera: dv.getUint16(p + 4, true), mvUltima: dv.getUint16(p + 6, true), mvMin: dv.getUint16(p + 8, true),
      tPrimera: Number(dv.getBigUint64(p + 12, true)), tUltima: Number(dv.getBigUint64(p + 20, true)),
      tMin: Number(dv.getBigUint64(p + 28, true)),
    };
  }
  return c;
}

/* ------------------------------------------------------------ dibujo */
function mostrar(r) {
  ultimo = r;
  const dur = r.sRecibidos ? r.tUltimo - r.tInicio + 1000 : 0;       // tInicio y tUltimo: inicio de segundo
  $('r-inicio').textContent = r.sRecibidos ? hora(r.tInicio, r.sincronizada) : '--';
  $('r-ultimo').textContent = r.sRecibidos ? hora(r.tUltimo, r.sincronizada) : '--';
  $('r-duracion').textContent = r.sRecibidos ? duracion(dur) : 'sin datos todavía';
  $('r-cobertura').textContent = r.sRecibidos
    ? `${pct(r.sRecibidos, dur / 1000)} (${r.sRecibidos} de ${Math.round(dur / 1000)} s recibidos)` : '--';
  $('r-enlace').textContent = `${r.bloques} bloques, ${r.perdidos} perdidos, ${r.crc} con error`;

  $('r-fc-media').textContent = r.sFcValidos ? (r.fcSuma / r.sFcValidos / 10).toFixed(0) : '--';
  $('r-fc-min').textContent = lpm(r.fcMin);
  $('r-fc-max').textContent = lpm(r.fcMax);
  $('r-fc-valida').textContent = pct(r.sFcValidos, r.sRecibidos);

  const ul = $('r-calidad');
  ul.replaceChildren();
  r.sCalidad.forEach((s, i) => {
    const li = document.createElement('li');
    li.dataset.clase = i;
    const nombre = document.createElement('span');
    nombre.textContent = NOMBRE_CALIDAD[i];
    const barra = document.createElement('span');
    barra.className = 'barra-fondo';
    const relleno = document.createElement('span');
    relleno.className = 'barra-relleno';
    relleno.style.width = r.sRecibidos ? `${(100 * s / r.sRecibidos).toFixed(1)}%` : '0%';
    barra.append(relleno);
    const valor = document.createElement('span');
    valor.className = 'barra-valor';
    valor.textContent = pct(s, r.sRecibidos);
    li.append(nombre, barra, valor);
    ul.append(li);
  });

  const tb = $('r-alarmas');
  tb.replaceChildren();
  $('r-sin-alarmas').hidden = r.alarmas.length > 0;
  for (const a of [...r.alarmas].sort((x, y) => y.tInicio - x.tInicio)) {
    const tr = document.createElement('tr');
    tr.dataset.prioridad = PRIORIDAD[a.prioridad] || a.prioridad;
    const celdas = [
      hora(a.tInicio, r.sincronizada),
      NOMBRE_ALARMA[a.codigo] || `Alarma ${a.codigo}`,
      PRIORIDAD[a.prioridad] || a.prioridad,
      a.tAck ? `confirmada a los ${duracion(a.tAck - a.tInicio)}` : 'sin confirmar',
      a.tFin ? `terminó; duró ${duracion(a.tFin - a.tInicio)}` : 'sigue activa',
    ];
    for (const t of celdas) { const td = document.createElement('td'); td.textContent = t; tr.append(td); }
    tb.append(tr);
  }
  mostrarPresiones(r);
  mostrarBateria(r);
  dibujarTendencia(r);
  $('b-csv').disabled = r.minutos.length === 0;
  $('b-csv-pa').disabled = r.presiones.length === 0;
  const e = $('estado-reporte');
  e.dataset.estado = 'conectado';
  e.textContent = `Actualizado a las ${new Date().toLocaleTimeString('es-CL')}`;
}

/* Batería: de los EV_BATERIA (la portátil los publica al cambiar el % en 5 puntos o la tensión en 100 mV) */
function mostrarBateria(r) {
  const b = r.bateria;
  const v = (mv) => (mv / 1000).toFixed(2).replace('.', ',');
  $('r-bat-inicio').textContent = b ? `${b.socPrimera} % (${v(b.mvPrimera)} V), ${hora(b.tPrimera, r.sincronizada)}` : 'sin medición';
  $('r-bat-final').textContent = b ? `${b.socUltima} % (${v(b.mvUltima)} V), ${hora(b.tUltima, r.sincronizada)}` : '--';
  $('r-bat-min').textContent = b ? `${b.socMin} % (${v(b.mvMin)} V), ${hora(b.tMin, r.sincronizada)}` : '--';
}

function mostrarPresiones(r) {
  const validas = r.presiones.filter((x) => x.codigo === 0);
  $('r-pa-n').textContent = r.presiones.length
    ? `${r.presiones.length} (${validas.length} válidas)` : '--';
  const media = (k) => validas.reduce((s, x) => s + x[k], 0) / validas.length;
  $('r-pa-media').textContent = validas.length
    ? `${Math.round(media('sis'))}/${Math.round(media('dia'))} mmHg (PAM ${Math.round(media('med'))})` : '--';
  const tb = $('r-presiones');
  tb.replaceChildren();
  $('r-sin-presiones').hidden = r.presiones.length > 0;
  for (const x of [...r.presiones].sort((a, b) => b.t - a.t)) {
    const tr = document.createElement('tr');
    const ok = x.codigo === 0;
    const celdas = [hora(x.t, r.sincronizada), ok ? `${Math.round(x.sis)}/${Math.round(x.dia)}` : '--',
                    ok ? Math.round(x.med) : '--', x.fc ? `${Math.round(x.fc)} lpm` : '--',
                    NOMBRE_RESULTADO_PA[x.codigo] || `código ${x.codigo}`];
    for (const t of celdas) { const td = document.createElement('td'); td.textContent = String(t); tr.append(td); }
    tb.append(tr);
  }
}

function dibujarTendencia(r) {
  const cv = $('r-grafico');
  const ctx = cv.getContext('2d');
  const k = window.devicePixelRatio || 1;
  cv.width = (cv.clientWidth || 600) * k;
  cv.height = (cv.clientHeight || 220) * k;
  const W = cv.width, H = cv.height, m = 36 * k;
  ctx.clearRect(0, 0, W, H);
  const conDatos = r.minutos.filter((x) => x.sFc);
  const lo = Math.min(40, ...conDatos.map((x) => x.fcMin / 10)) - 5;
  const hi = Math.max(130, ...conDatos.map((x) => x.fcMax / 10)) + 5;
  const n = Math.max(r.minutos.length, 2);
  const X = (i) => m + (W - 2 * m) * i / (n - 1);
  const Y = (v) => H - m - (H - 2 * m) * (v - lo) / (hi - lo);
  ctx.font = `${11 * k}px system-ui, sans-serif`;
  ctx.fillStyle = '#5d6470';
  ctx.strokeStyle = '#f3d9d3';
  for (let v = Math.ceil(lo / 20) * 20; v <= hi; v += 20) {
    ctx.beginPath(); ctx.moveTo(m, Y(v)); ctx.lineTo(W - m, Y(v)); ctx.stroke();
    ctx.fillText(String(v), 4 * k, Y(v) + 4 * k);
  }
  // banda mínimo–máximo y línea de la media (se corta en los minutos sin datos)
  ctx.fillStyle = 'rgba(47, 111, 98, .18)';
  r.minutos.forEach((x, i) => {
    if (!x.sFc) return;
    const w = Math.max((W - 2 * m) / n, 2 * k);
    ctx.fillRect(X(i) - w / 2, Y(x.fcMax / 10), w, Math.max(Y(x.fcMin / 10) - Y(x.fcMax / 10), k));
  });
  ctx.strokeStyle = '#1d2b3a'; ctx.lineWidth = 2 * k; ctx.beginPath();
  let levantar = true;
  r.minutos.forEach((x, i) => {
    if (!x.sFc) { levantar = true; return; }
    const y = Y(x.fcMedia / 10);
    if (levantar) { ctx.moveTo(X(i), y); levantar = false; } else ctx.lineTo(X(i), y);
  });
  ctx.stroke();
  // inicio de cada alarma
  ctx.strokeStyle = '#b3261e'; ctx.lineWidth = 1.5 * k;
  for (const a of r.alarmas) {
    const i = (a.tInicio - r.tInicio) / 60000 - r.primerMinuto;
    if (i < 0) continue;
    ctx.beginPath(); ctx.moveTo(X(i), m); ctx.lineTo(X(i), H - m); ctx.stroke();
  }
  ctx.fillStyle = '#5d6470';
  if (r.minutos.length) {
    ctx.fillText(hora(r.tInicio + r.primerMinuto * 60000, r.sincronizada), m, H - 8 * k);
    const fin = hora(r.tUltimo, r.sincronizada);
    ctx.fillText(fin, W - m - ctx.measureText(fin).width, H - 8 * k);
  }
}

/* ------------------------------------------------------------ CSV */
function csv(r) {
  const filas = ['minuto,inicio,fc_media_lpm,fc_min_lpm,fc_max_lpm,s_fc_valida,' +
                 's_senal_valida,s_desconectado,s_saturacion,s_ruido,s_calibrando'];
  for (const x of r.minutos) {
    const t = r.tInicio + x.indice * 60000;
    const inicio = r.sincronizada && t > 1e12 ? new Date(t).toISOString() : `+${Math.round(t / 1000)}s`;
    filas.push([x.indice, inicio, x.sFc ? (x.fcMedia / 10).toFixed(1) : '', x.sFc ? x.fcMin / 10 : '',
                x.sFc ? x.fcMax / 10 : '', x.sFc, ...x.sCalidad].join(','));
  }
  return filas.join('\n') + '\n';
}

function csvPresion(r) {
  const filas = ['id,hora,pas_mmHg,pad_mmHg,pam_mmHg,fc_lpm,oscilaciones,resultado'];
  for (const x of r.presiones) {
    const t = r.sincronizada && x.t > 1e12 ? new Date(x.t).toISOString() : `+${Math.round(x.t / 1000)}s`;
    const ok = x.codigo === 0;
    filas.push([x.id, t, ok ? x.sis : '', ok ? x.dia : '', ok ? x.med : '', x.fc || '', x.nOsc,
                NOMBRE_RESULTADO_PA[x.codigo] || x.codigo].join(','));
  }
  return filas.join('\n') + '\n';
}

function bajar(texto, nombre) {
  const url = URL.createObjectURL(new Blob([texto], { type: 'text/csv' }));
  const a = document.createElement('a');
  a.href = url;
  a.download = nombre;
  document.body.append(a); a.click(); a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

function descargarCsv() {
  if (!ultimo) return;
  bajar(csv(ultimo), `holter_sesion${ultimo.sesion}_por_minuto.csv`);
}

function descargarCsvPresion() {
  if (!ultimo) return;
  bajar(csvPresion(ultimo), `holter_sesion${ultimo.sesion}_presion.csv`);
}

/* ------------------------------------------------------------ WebSocket */
let ws = null;
function pedir() { if (ws && ws.readyState === 1) ws.send(JSON.stringify({ op: 'reporte' })); }

function conectar() {
  ws = new WebSocket(`ws://${location.host}/ws`);
  ws.binaryType = 'arraybuffer';
  ws.onopen = pedir;
  ws.onmessage = (ev) => {
    if (typeof ev.data === 'string') return;               // estado del enlace: no se usa aquí
    const dv = new DataView(ev.data);
    if (dv.getUint8(0) === MSG_REPORTE) mostrar(leerReporte(dv, 1));
    else if (dv.getUint8(0) === 1 && typeof window.alBloqueVivo === 'function') window.alBloqueVivo(dv, 1);   // V10: acumulado.js
  };
  ws.onclose = () => {
    const e = $('estado-reporte');
    e.dataset.estado = 'buscando';
    e.textContent = 'Sin conexión con el nodo cuidador; reintentando…';
    setTimeout(conectar, 2000);
  };
}

$('b-actualizar').addEventListener('click', pedir);
$('b-csv').addEventListener('click', descargarCsv);
$('b-csv-pa').addEventListener('click', descargarCsvPresion);
$('b-imprimir').addEventListener('click', () => window.print());
setInterval(pedir, REFRESCO_MS);
conectar();
