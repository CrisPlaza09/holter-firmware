// tools/probar_pagina/probar_presion.js — Prueba la presión arterial en la página (V5), sin placas.
//
// El simulador corre la cadena real y reproduce la captura real brazo1 (banco v4, 22-10-2026)
// por lib/medicion_pa, como el firmware portatil_v5: tara, inflado, desinflado, bloques
// FLUJO_PRESION, presión y fase en vivo_t, análisis con lib/osc y EV_PRESION. Se revisa lo que
// muestra data/index.html durante y después de la medición, los botones de tara y de abortar,
// una página abierta después de medir (recibe solo lo que reenvía el cuidador), y la tabla de
// presión de data/reporte.html.
//
// Uso (desde esta carpeta, después de probar_pagina.js, que compila el simulador):
//   node probar_presion.js        (npm test corre las tres pruebas)
'use strict';
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const { JSDOM, VirtualConsole } = require('jsdom');

const consola = new VirtualConsole();
consola.on('jsdomError', (e) => { if (!/navigation/.test(e.message)) console.error('  [página]', e.message); });
consola.on('error', (...a) => console.error('  [página]', ...a));
consola.on('warn', (...a) => console.error('  [página]', ...a));

const RAIZ = path.resolve(__dirname, '..', '..');
const EXE = path.join(__dirname, process.platform === 'win32' ? 'simular_cuidador.exe' : 'simular_cuidador');
const CAPTURA = path.join(RAIZ, 'mediciones', 'ejemplos', 'brazo1.csv');
const INICIO_S = 5, SEGUNDOS = 165;
let fallas = 0, pruebas = 0;
function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`); else { fallas++; console.log(`  FALLA ${texto}`); }
}

function simular(extra) {
  const bin = path.join(__dirname, 'sim_pa.bin');
  const r = spawnSync(EXE, [bin, String(SEGUNDOS), '--sin-pausa', '--presion', CAPTURA, String(INICIO_S), ...extra.map(String)],
                      { encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`simular_cuidador: ${r.stderr}`);
  const presiones = r.stderr.trim().split('\n').filter((l) => l.startsWith('presion ')).map((l) => {
    const [, id, codigo, sis, dia, s] = l.split(' ').map(Number);
    return { id, codigo, sis, dia, s };
  });
  const b = fs.readFileSync(bin);
  const mensajes = [];
  for (let o = 0; o < b.length;) {
    const tipo = b[o], n = b.readUInt16LE(o + 1);
    const d = b.subarray(o + 3, o + 3 + n);
    mensajes.push(tipo === 1 ? d.toString('utf8') : d.buffer.slice(d.byteOffset, d.byteOffset + n));
    o += 3 + n;
  }
  return { mensajes, presiones };
}

function pagina(archivo, script, extra = {}) {
  const html = fs.readFileSync(path.join(RAIZ, 'data', archivo), 'utf8').replace(`<script src="${script}"></script>`, '');
  let ws = null;
  const enviados = [];
  const dibujos = { lineas: 0 };
  const dom = new JSDOM(html, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola, url: `http://192.168.4.1/${archivo}`,
    beforeParse(w) {
      w.WebSocket = class { constructor(u) { this.url = u; this.readyState = 1; ws = this; } send(d) { enviados.push(JSON.parse(d)); } };
      w.HTMLCanvasElement.prototype.getContext = () => new Proxy({ measureText: () => ({ width: 50 }) },
        { get: (o, k) => (k in o ? o[k] : (k === 'lineTo' ? () => { dibujos.lineas++; }
                                         : (k === 'clearRect' ? () => { dibujos.lineas = 0; } : () => {}))) });
      if (extra.csv) { w.URL.createObjectURL = (blob) => { extra.csv.blob = blob; return 'blob:x'; }; w.URL.revokeObjectURL = () => {}; }
    },
  });
  const w = dom.window;
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', script), 'utf8'));
  return { w, $: (id) => w.document.getElementById(id), ws: () => ws, enviados, dibujos };
}

async function main() {
  if (!fs.existsSync(EXE)) { console.log('Primero hay que correr probar_pagina.js (compila el simulador).'); process.exit(1); }
  const rep = path.join(__dirname, 'reporte_pa.bin');
  const sim = simular(['--reporte', rep]);
  const r = sim.presiones[0];
  console.log(`Simulador: ${sim.mensajes.length} mensajes en ${SEGUNDOS} s; presión: ` +
              sim.presiones.map((p) => `id ${p.id} código ${p.codigo} ${p.sis / 10}/${p.dia / 10} (s ${p.s})`).join(', '));
  afirmar(sim.presiones.length === 1 && r.codigo === 0, 'una medición, correcta');
  afirmar(r && Math.abs(r.sis - 1232) <= 3 && Math.abs(r.dia - 708) <= 3,
          `el firmware obtiene lo mismo que v4 y Python sobre brazo1 (123,2/70,8): ${r && r.sis / 10}/${r && r.dia / 10}`);

  const P = pagina('index.html', 'app.js');
  const { $ } = P;
  P.ws().onopen();
  let i = 0, segundo = 0;
  const entregar = (hasta) => {
    for (; i < sim.mensajes.length && segundo < hasta; i++) {
      P.ws().onmessage({ data: sim.mensajes[i] });
      if (typeof sim.mensajes[i] === 'string') segundo++;
    }
  };

  console.log('\nAntes de medir');
  entregar(INICIO_S + 2);
  afirmar($('pa').textContent === '--/--', `sin medición: "${$('pa').textContent}"`);
  afirmar($('pa-medicion').dataset.fase === '0' && /^Brazalete: \d+ mmHg$/.test($('pa-medicion').textContent),
          `brazalete en reposo: "${$('pa-medicion').textContent}"`);
  afirmar($('b-abortar').hidden, 'sin botón de abortar');
  afirmar($('pa-curva').hidden, 'sin curva');
  afirmar(!/simulada/i.test($('t-presion').parentElement.textContent), 'ya no dice "Presión simulada"');

  console.log('\nInflando (la captura sube de 20 a 180 mmHg entre los ~20 y 95 s)');
  entregar(INICIO_S + 60);
  afirmar($('pa-medicion').dataset.fase === '1' && /^Inflando · \d+ mmHg$/.test($('pa-medicion').textContent),
          `"${$('pa-medicion').textContent}"`);
  afirmar($('estado').textContent === 'medición de presión', `estado: "${$('estado').textContent}"`);
  afirmar(!$('b-abortar').hidden, 'aparece el botón de abortar');
  afirmar(!$('pa-curva').hidden, 'se dibuja la presión en vivo');

  console.log('\nDesinflando');
  entregar(INICIO_S + 120);
  afirmar($('pa-medicion').dataset.fase === '2' && /^Desinflando: no mover el brazo · \d+ mmHg$/.test($('pa-medicion').textContent),
          `"${$('pa-medicion').textContent}"`);
  $('b-abortar').click();
  afirmar(P.enviados.some((e) => e.op === 'abortar'), 'el botón envía {"op":"abortar"}');

  console.log('\nDespués de medir');
  entregar(SEGUNDOS);
  afirmar($('pa').textContent === '123/71', `PAS/PAD: "${$('pa').textContent}"`);
  afirmar(/^Media 88 mmHg, FC \d+ lpm, medida a las /.test($('pa-detalle').textContent), `detalle: "${$('pa-detalle').textContent}"`);
  afirmar($('pa-historial').children.length === 1, 'la medición aparece una vez en el historial (llega por ALARMA y en el bloque)');
  afirmar(/123\/71 mmHg \(PAM 88\)/.test($('pa-historial').textContent), `historial: "${$('pa-historial').textContent.trim()}"`);
  afirmar($('pa-medicion').dataset.fase === '0', 'la fase vuelve a 0');
  afirmar($('b-abortar').hidden, 'el botón de abortar se oculta');
  afirmar($('estado').textContent === 'monitoreo', `estado: "${$('estado').textContent}"`);
  // El último dibujo (clearRect lo reinicia) es el de la curva completa, que se dibuja al llegar EV_PRESION
  const puntos = P.dibujos.lineas;
  afirmar(!$('pa-curva').hidden && puntos > 1500, `curva completa desde los bloques FLUJO_PRESION (${puntos} segmentos)`);
  afirmar($('aviso-alarma').hidden, '123/71: sin alarma de presión');
  afirmar($('pa-aviso').hidden, '123/71: sin aviso de presión alta o baja');

  console.log('\nV9: presión alta y baja se informan en la página (no son alarmas del equipo)');
  let idSint = 900000, tSint = 1790000600000;
  const evPresion = (sis, dia, codigo = 0, motivo = 0) => {
    const b = new ArrayBuffer(33), dv = new DataView(b);
    dv.setUint8(0, 3);                                   // MSG_EVENTO
    dv.setUint32(1, ++idSint, true); dv.setBigUint64(5, BigInt(tSint += 60000), true);
    dv.setUint8(13, 1);                                  // EV_PRESION
    dv.setUint16(17, sis * 10, true); dv.setUint16(19, dia * 10, true); dv.setUint16(21, (sis + 2 * dia) / 3 * 10, true);
    dv.setUint8(29, codigo); dv.setUint8(32, motivo);
    P.ws().onmessage({ data: b });
  };
  evPresion(150, 95);
  afirmar(!$('pa-aviso').hidden && /^Presión alta/.test($('pa-aviso').textContent), `150/95: "${$('pa-aviso').textContent}"`);
  afirmar($('aviso-alarma').hidden, '150/95: sin alarma del equipo');
  afirmar(/· alta$/.test($('pa-historial').children[0].textContent), 'el historial la marca como alta');
  evPresion(85, 55);
  afirmar(/^Presión baja/.test($('pa-aviso').textContent), `85/55: "${$('pa-aviso').textContent}"`);
  evPresion(0, 0, 6, 0);                                 // inflado insuficiente del análisis
  afirmar(/^Probable presión alta/.test($('pa-aviso').textContent), `sin PAS (análisis): "${$('pa-aviso').textContent}"`);
  evPresion(0, 0, 6, 3);                                 // aborto por caída al inflar: es la alarma técnica
  afirmar($('pa-aviso').hidden, 'caída al inflar: sin aviso de presión (la avisa la alarma técnica)');
  evPresion(120, 75);
  afirmar($('pa-aviso').hidden, '120/75: el aviso desaparece');

  console.log('\nTara');
  const tara = $('b-tara');
  tara.click();
  afirmar(!P.enviados.some((e) => e.op === 'tara') && /desconectada/.test(tara.textContent),
          `primer clic: pide desconectar la manguera ("${tara.textContent}")`);
  tara.click();
  afirmar(P.enviados.some((e) => e.op === 'tara'), 'segundo clic: envía {"op":"tara"}');
  P.w.close();

  console.log('\nPágina abierta después de medir (solo recibe el reenvío del cuidador)');
  const ev = sim.mensajes.find((m) => typeof m !== 'string' && new DataView(m).getUint8(0) === 3 &&
                                     new DataView(m).getUint8(1 + 12) === 1);
  const Q = pagina('index.html', 'app.js');
  Q.ws().onopen();
  Q.ws().onmessage({ data: ev });
  afirmar(Q.$('pa').textContent === '123/71', `muestra la última medición: "${Q.$('pa').textContent}"`);
  Q.w.close();

  console.log('\nReporte de la sesión');
  const b = fs.readFileSync(rep);
  const csv = {};
  const R = pagina('reporte.html', 'reporte.js', { csv });
  R.ws().onopen();
  R.ws().onmessage({ data: b.buffer.slice(b.byteOffset, b.byteOffset + b.length) });
  afirmar(R.$('r-presiones').children.length === 1, 'una fila en la tabla de presión');
  afirmar(/123\/71/.test(R.$('r-presiones').textContent) && /correcta/.test(R.$('r-presiones').textContent),
          `fila: "${R.$('r-presiones').textContent}"`);
  afirmar(R.$('r-pa-media').textContent === '123/71 mmHg (PAM 88)', `media: "${R.$('r-pa-media').textContent}"`);
  afirmar(!R.$('b-csv-pa').disabled, 'botón de CSV de presión habilitado');
  afirmar(R.$('r-bat-inicio').textContent === 'sin medición', `sin divisor de batería: "${R.$('r-bat-inicio').textContent}"`);
  R.$('b-csv-pa').click();
  const texto = csv.blob ? await new Promise((ok) => { const fr = new R.w.FileReader(); fr.onload = () => ok(fr.result); fr.readAsText(csv.blob); }) : '';
  afirmar(/^id,hora,pas_mmHg,pad_mmHg,pam_mmHg,fc_lpm,oscilaciones,resultado\n\d+,[^,]+,123\.2,70\.8,87\.8,/.test(texto),
          `CSV: "${texto.split('\n').slice(0, 2).join(' | ')}"`);
  R.w.close();

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  process.exit(fallas ? 1 : 0);
}

main().catch((e) => { console.error(e); process.exit(1); });
