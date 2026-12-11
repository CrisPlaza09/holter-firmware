// tools/probar_pagina/probar_acumulado.js — Prueba lo guardado en el cuidador (V11.8), sin placas.
//
// Escenario de la demostración "enviar una parte, detenerse y continuar":
//   1. La portátil grabó 0–599; el cuidador tiene 0–29 y desde 300 en adelante (lo demás está en la portátil).
//   2. Alguien abre la página: el histórico está EN PAUSA y la página dice cuánto falta.
//   3. Se desconecta, el cuidador trae una parte, se reconecta: falta menos y sigue en pausa.
//   4. Al final no falta nada.
// También: la página ya no pide ECG a la microSD (/api/ecg) y aguanta una cobertura sin listas.
'use strict';
const fs = require('fs');
const path = require('path');
const { JSDOM, VirtualConsole } = require('jsdom');

const RAIZ = path.resolve(__dirname, '..', '..');
const consola = new VirtualConsole();
consola.on('jsdomError', (e) => console.error('  [página]', e.message));
let fallas = 0, pruebas = 0;
function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`); else { fallas++; console.log(`  FALLA ${texto}`); }
}
const esperar = (ms) => new Promise((r) => setTimeout(r, ms));

function flujo(recibidos, ausentes = [], listas = true) {
  const n = recibidos.reduce((t, [a, b]) => t + b - a + 1, 0);
  const max = recibidos.length ? recibidos[recibidos.length - 1][1] : -1;
  const aus = ausentes.reduce((t, [a, b]) => t + Math.max(0, Math.min(b, max) - a + 1), 0);
  const x = { n, max, aus, faltan: max >= 0 ? max + 1 - n - aus : 0 };
  if (listas) { x.recibidos = recibidos; x.ausentes = ausentes; }
  return x;
}
function cobertura(rec, { pausa = false, pidiendo = false, ausentes = [], listas = true } = {}) {
  return {
    sd: true, ble: true, pidiendo, pausa, freno: false, hist: 40, guardados: 400, errores: 0,
    d: {
      sesion: 7, listas,
      flujos: { ecg: flujo(rec, ausentes, listas), pre: flujo([[0, 8]], [], false),
                evt: flujo([[0, 2]], [], false), det: flujo(rec, [], false) },
    },
  };
}

async function main() {
  const html = fs.readFileSync(path.join(RAIZ, 'data', 'reporte.html'), 'utf8')
    .replace('<script src="reporte.js"></script>', '').replace('<script src="acumulado.js"></script>', '');
  let cob = cobertura([[0, 29], [300, 599]], { pausa: true });
  const pedidos = [];
  const dom = new JSDOM(html, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola, url: 'http://192.168.4.1/reporte.html',
    beforeParse(w) {
      w.WebSocket = class { constructor() { this.readyState = 0; } send() {} };
      w.HTMLCanvasElement.prototype.getContext = () => new Proxy({}, { get: () => () => {} });
      w.setInterval = () => 0;
      w.fetch = async (url) => {
        pedidos.push(url);
        if (url === '/api/cobertura') return { ok: true, json: async () => JSON.parse(JSON.stringify(cob)) };
        return { ok: false };
      };
    },
  });
  const w = dom.window, $ = (id) => w.document.getElementById(id);
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', 'reporte.js'), 'utf8'));
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', 'acumulado.js'), 'utf8'));
  await esperar(50);
  const fila = (i) => [...$('a-flujos').querySelectorAll('tr')[i].children].map((td) => td.textContent);

  console.log('Se abre la página: histórico en pausa, faltan 30–299');
  afirmar(/Sesión S0007 · histórico EN PAUSA mientras haya alguien conectado/.test($('a-estado').textContent), `estado: "${$('a-estado').textContent}"`);
  afirmar(/Faltan 4 min 30 s de ECG .* al desconectarse/.test($('a-pendiente').textContent), `pendiente: "${$('a-pendiente').textContent}"`);
  // V12: 270 s de ECG a ~28,8 veces el tiempo real (19 / 0,66 kB/s, estimación del 16-11) ≈ 9 s
  afirmar(/tardarán ~9 s \(estimado\) en completarse/.test($('a-pendiente').textContent), `tiempo restante (estimado, en pausa): "${$('a-pendiente').textContent}"`);
  afirmar(fila(0)[1] === '330' && fila(0)[3] === '270', `ECG: ${fila(0).join(' | ')}`);
  afirmar(/0–29, 300–599/.test($('a-tramos').textContent), `tramos: "${$('a-tramos').textContent}"`);
  afirmar(pedidos.every((u) => u === '/api/cobertura'), `solo pide /api/cobertura (nunca /api/ecg): ${JSON.stringify([...new Set(pedidos)])}`);
  afirmar(!$('a-ecg') && !$('a-cargar'), 'la sección del ECG desde la microSD ya no está');

  console.log('\nSe desconecta, el cuidador trae una parte (30–149) y se vuelve a conectar');
  cob = cobertura([[0, 149], [300, 610]], { pausa: true });
  await w.actualizarAcumulado();
  afirmar(fila(0)[3] === '150' && /Faltan 2 min 30 s/.test($('a-pendiente').textContent), `ECG: faltan ${fila(0)[3]} · "${$('a-pendiente').textContent}"`);

  console.log('\nSin nadie conectado lo trae todo; con un reinicio de la portátil (200–259 no existen)');
  cob = cobertura([[0, 199], [260, 640]], { ausentes: [[200, 259]] });
  await w.actualizarAcumulado();
  afirmar(/al día con la portátil/.test($('a-estado').textContent), `estado: "${$('a-estado').textContent}"`);
  afirmar(fila(0)[2] === '60' && fila(0)[3] === '0', `ECG: ${fila(0).join(' | ')}`);
  afirmar(/ECG completo/.test($('a-pendiente').textContent), `pendiente: "${$('a-pendiente').textContent}"`);

  console.log('\nRecuperando (sin nadie mirando todavía) y cobertura sin listas');
  cob = cobertura([[0, 29], [300, 650]], { pidiendo: true, listas: false });
  await w.actualizarAcumulado();
  afirmar(/recuperando el histórico/.test($('a-estado').textContent), `estado: "${$('a-estado').textContent}"`);
  afirmar(/: llegando/.test($('a-pendiente').textContent), `pendiente: "${$('a-pendiente').textContent}"`);
  afirmar(/Demasiados tramos/.test($('a-tramos').textContent) && fila(0)[3] === '270', `sin listas: "${$('a-tramos').textContent}"`);

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  process.exit(fallas ? 1 : 0);
}
main();
