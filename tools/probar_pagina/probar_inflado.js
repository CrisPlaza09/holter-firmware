// tools/probar_pagina/probar_inflado.js — Prueba la medición automática en la página (V6), sin placas.
//
// El simulador corre la cadena real y, en el segundo INICIO_S, el pedido del cuidador: lib/medicion_pa
// en modo automático + lib/neumatica (PI de inflado y válvula) sobre el brazalete simulado de
// lib/brazalete_sim (pitutito bloqueado al inflar), como portatil_v6. Se revisa el botón "Medir presión" (envía {"op":"medir"},
// se deshabilita mientras se mide), la fase y el duty de la bomba en el texto, la fase de purga,
// el resultado, y el aviso cuando la portátil no empieza a medir.
//
// Uso (desde esta carpeta, después de probar_pagina.js, que compila el simulador):
//   node probar_inflado.js        (npm test corre todas)
'use strict';
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const { JSDOM, VirtualConsole } = require('jsdom');

const consola = new VirtualConsole();
consola.on('jsdomError', (e) => { if (!/navigation/.test(e.message)) console.error('  [página]', e.message); });
consola.on('error', (...a) => console.error('  [página]', ...a));

const RAIZ = path.resolve(__dirname, '..', '..');
const EXE = path.join(__dirname, process.platform === 'win32' ? 'simular_cuidador.exe' : 'simular_cuidador');
const INICIO_S = 10, SEGUNDOS = 150;
let fallas = 0, pruebas = 0;
function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`); else { fallas++; console.log(`  FALLA ${texto}`); }
}

function simular(extra) {
  const bin = path.join(__dirname, 'sim_auto.bin');
  const r = spawnSync(EXE, [bin, String(SEGUNDOS), '--sin-pausa', ...extra.map(String)], { encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`simular_cuidador: ${r.stderr}`);
  const lineas = r.stderr.trim().split('\n');
  const presiones = lineas.filter((l) => l.startsWith('presion ')).map((l) => {
    const [, id, codigo, sis, dia, s] = l.split(' ').map(Number);
    return { id, codigo, sis, dia, s };
  });
  const fases = lineas.filter((l) => l.startsWith('neumatica ')).map((l) => { const [, s, f] = l.split(' '); return { s: +s, f }; });
  const b = fs.readFileSync(bin);
  const mensajes = [];
  for (let o = 0; o < b.length;) {
    const tipo = b[o], n = b.readUInt16LE(o + 1);
    const d = b.subarray(o + 3, o + 3 + n);
    mensajes.push(tipo === 1 ? d.toString('utf8') : d.buffer.slice(d.byteOffset, d.byteOffset + n));
    o += 3 + n;
  }
  return { mensajes, presiones, fases };
}

function pagina() {
  const html = fs.readFileSync(path.join(RAIZ, 'data', 'index.html'), 'utf8').replace('<script src="app.js"></script>', '');
  let ws = null;
  const enviados = [];
  const dom = new JSDOM(html, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola, url: 'http://192.168.4.1/index.html',
    beforeParse(w) {
      w.WebSocket = class { constructor(u) { this.url = u; this.readyState = 1; ws = this; } send(d) { enviados.push(JSON.parse(d)); } };
      w.HTMLCanvasElement.prototype.getContext = () => new Proxy({ measureText: () => ({ width: 50 }) }, { get: (o, k) => (k in o ? o[k] : () => {}) });
    },
  });
  const w = dom.window;
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', 'app.js'), 'utf8'));
  return { w, $: (id) => w.document.getElementById(id), ws: () => ws, enviados };
}

function repartidor(P, mensajes) {
  let i = 0, segundo = 0;
  return (hasta) => {
    for (; i < mensajes.length && segundo < hasta; i++) {
      P.ws().onmessage({ data: mensajes[i] });
      if (typeof mensajes[i] === 'string') segundo++;
    }
  };
}

function main() {
  if (!fs.existsSync(EXE)) { console.log('Primero hay que correr probar_pagina.js (compila el simulador).'); process.exit(1); }
  const sim = simular(['--auto', INICIO_S]);
  const r = sim.presiones[0];
  console.log(`Simulador: fases ${sim.fases.map((f) => `${f.f}@${f.s}s`).join(' → ')}; ` +
              `presión ${r ? `${r.sis / 10}/${r.dia / 10} (código ${r.codigo}, s ${r.s})` : 'ninguna'}`);
  afirmar(sim.fases.map((f) => f.f).join(',') === 'inflando,desinflando,purgando,reposo',
          'la portátil pasa por inflando → desinflando → purgando → reposo');
  afirmar(sim.presiones.length === 1 && r.codigo === 0, 'una medición, correcta (brazalete simulado)');
  const infla = sim.fases.find((f) => f.f === 'desinflando').s - INICIO_S;
  afirmar(infla >= 28 && infla <= 55, `inflado hasta 160 mmHg en ${infla} s (bomba a fondo, K ≈ 4,3 mmHg/s + llenado)`);
  const desinfla = sim.fases.find((f) => f.f === 'purgando').s - sim.fases.find((f) => f.f === 'desinflando').s;
  afirmar(desinfla >= 42 && desinfla <= 52, `desinflado por el pitutito de 160 a 30 mmHg en ${desinfla} s (τ·ln(160/30) ≈ 47 s)`);

  const P = pagina();
  const { $ } = P;
  P.ws().onopen();
  const entregar = repartidor(P, sim.mensajes);

  console.log('\nAntes de medir');
  afirmar($('b-medir').disabled, 'sin enlace BLE el botón "Medir presión" está deshabilitado');
  entregar(INICIO_S - 3);
  afirmar(!$('b-medir').disabled && $('b-medir').textContent === 'Medir presión', 'con enlace se habilita');

  console.log('\nObjetivo de inflado fijo (V8.2)');
  afirmar(!P.w.document.querySelector('input[name="objetivo"]') && !$('pa-objetivo'), 'sin selector de objetivo');
  afirmar(/infla hasta 160 mmHg/.test(P.w.document.querySelector('.panel-presion .aviso').textContent),
          'el aviso dice "infla hasta 160 mmHg"');
  P.ws().onmessage({ data: '{"tipo":"objetivo","mmHg":180}' });   // un cuidador V7.1 todavía lo envía
  afirmar(/infla hasta 160 mmHg/.test(P.w.document.querySelector('.panel-presion .aviso').textContent),
          'un {"tipo":"objetivo"} de un cuidador viejo se ignora');
  afirmar($('b-abortar').hidden, 'sin botón de abortar');
  $('b-medir').click();
  afirmar(P.enviados.some((e) => e.op === 'medir'), 'el botón envía {"op":"medir"}');
  afirmar($('b-medir').disabled && /Pedido enviado/.test($('b-medir').textContent), `"${$('b-medir').textContent}" y deshabilitado`);
  $('b-medir').click();
  afirmar(P.enviados.filter((e) => e.op === 'medir').length === 1, 'un segundo clic no repite el pedido');

  console.log('\nInflando con la bomba');
  entregar(INICIO_S + 30);
  const txt = $('pa-medicion').textContent;
  afirmar($('pa-medicion').dataset.fase === '1' && /^Inflando · \d+ mmHg$/.test(txt), `"${txt}" (V9: sin % de bomba)`);
  afirmar($('estado').textContent === 'medición de presión', `estado: "${$('estado').textContent}"`);
  afirmar($('calidad').textContent === 'En pausa: midiendo presión' && $('fc').textContent === '--',
          `V9: ECG en pausa durante la medición ("${$('calidad').textContent}", FC ${$('fc').textContent})`);
  afirmar($('b-medir').disabled && $('b-medir').textContent === 'Midiendo…', `botón: "${$('b-medir').textContent}"`);
  afirmar(!$('b-abortar').hidden, 'aparece el botón de abortar');
  afirmar($('pa-aviso-medir').hidden, 'sin aviso de "no empezó"');

  console.log('\nDesinflando por el pitutito (bomba apagada)');
  const sDes = sim.fases.find((f) => f.f === 'desinflando').s, sPur = sim.fases.find((f) => f.f === 'purgando').s;
  entregar(Math.round((sDes + sPur) / 2));            // mitad del desinflado
  afirmar($('pa-medicion').dataset.fase === '2' && /^Desinflando: no mover el brazo · \d+ mmHg$/.test($('pa-medicion').textContent),
          `"${$('pa-medicion').textContent}" (sin "bomba")`);

  console.log('\nPurga rápida');
  const sPurga = sim.fases.find((f) => f.f === 'purgando').s;
  entregar(sPurga + 1);
  afirmar($('pa-medicion').dataset.fase === '4' && /^Descargando el brazalete · \d+ mmHg$/.test($('pa-medicion').textContent),
          `"${$('pa-medicion').textContent}"`);
  afirmar($('b-abortar').hidden, 'en la purga ya no se puede abortar (no hay nada que abortar)');
  afirmar($('b-medir').disabled, 'no se puede pedir otra medición hasta descargar');

  console.log('\nDespués de medir');
  entregar(SEGUNDOS);
  afirmar($('pa').textContent === `${Math.round(r.sis / 10)}/${Math.round(r.dia / 10)}`, `resultado: "${$('pa').textContent}"`);
  afirmar($('pa-medicion').dataset.fase === '0', 'la fase vuelve a 0');
  afirmar(!$('b-medir').disabled && $('b-medir').textContent === 'Medir presión', 'el botón vuelve a habilitarse');
  P.w.close();

  console.log('\nLa portátil no empieza (V5, brazalete con aire o sin tara): aviso a los 4 s');
  const Q = pagina();
  Q.ws().onopen();
  const otra = repartidor(Q, sim.mensajes);
  otra(4);
  Q.$('b-medir').click();
  otra(6);
  afirmar(Q.$('pa-aviso-medir').hidden, 'a los 2 s todavía espera');
  otra(9);
  afirmar(!Q.$('pa-aviso-medir').hidden && /no empezó a medir/.test(Q.$('pa-aviso-medir').textContent),
          `aviso: "${Q.$('pa-aviso-medir').textContent.slice(0, 50)}…"`);
  afirmar(!Q.$('b-medir').disabled, 'el botón se puede volver a usar');
  Q.w.close();

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  process.exit(fallas ? 1 : 0);
}

main();
