// tools/probar_pagina/probar_v12.js — Prueba lo nuevo de la página en V12 (04-12-2026), sin placas:
//   - aviso de pérdida prolongada de comunicación (sin_ble_s del cuidador, ALM-3);
//   - alarma de falla neumática (bit 0x40) con el nombre según el código del EV_ALARMA (7, 8 o 9);
//   - batería crítica (bit 0x20) como alarma principal;
//   - próxima medición automática (cada 1 h desde la última) y la saltada por batería baja;
//   - la curva de presión más grande (CSS).
// Los mensajes se arman aquí con el mismo formato binario que reenvía el cuidador (MSG + vivo_t / evento_t).
//
// Uso (desde esta carpeta):   node probar_v12.js
'use strict';
const fs = require('fs');
const path = require('path');
const { JSDOM, VirtualConsole } = require('jsdom');

const consola = new VirtualConsole();
consola.on('jsdomError', (e) => console.error('  [página]', e.message));
const RAIZ = path.resolve(__dirname, '..', '..');
let fallas = 0, pruebas = 0;
function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`); else { fallas++; console.log(`  FALLA ${texto}`); }
}

const T0 = Date.UTC(2026, 11, 4, 15, 0, 0);         // 12:00 en Chile (UTC−3)

function vivo({ t = T0, fallasTec = 0, fallas: fis = 0, estado = 1 } = {}) {
  const b = new ArrayBuffer(1 + 24), dv = new DataView(b);
  dv.setUint8(0, 2);                                 // MSG.VIVO
  dv.setBigUint64(1, BigInt(t), true);
  dv.setUint16(9, 720, true);                        // FC 72
  dv.setUint16(13, 7600, true); dv.setUint8(15, 70);  // batería
  dv.setUint8(16, 0);                                // calidad válida
  dv.setUint8(17, estado);
  dv.setUint8(19, fallasTec); dv.setUint8(20, fis);
  return b;
}

function evento({ id, t = T0, tipo, llenar }) {
  const b = new ArrayBuffer(1 + 48), dv = new DataView(b);
  dv.setUint8(0, 3);                                 // MSG.EVENTO
  dv.setUint32(1, id, true);
  dv.setBigUint64(5, BigInt(t), true);
  dv.setUint8(13, tipo);
  llenar(dv, 1 + 16);
  return b;
}
const alarma = (id, codigo, activa, t = T0) => evento({ id, t, tipo: 2, llenar: (dv, p) => {
  dv.setUint8(p, 1); dv.setUint8(p + 1, codigo); dv.setUint8(p + 2, activa ? 1 : 0); dv.setUint8(p + 3, 1);
} });
const presion = (id, t, { sis = 120, dia = 80, codigo = 0, motivo = 0 } = {}) => evento({ id, t, tipo: 1, llenar: (dv, p) => {
  dv.setUint16(p, sis * 10, true); dv.setUint16(p + 2, dia * 10, true); dv.setUint16(p + 4, 930, true);
  dv.setUint16(p + 6, 720, true); dv.setUint8(p + 12, codigo); dv.setUint8(p + 15, motivo);
} });
const enlace = (o) => JSON.stringify({ tipo: 'enlace', ble: false, bloques: 0, perdidos: 0, crc: 0, kBps: 0, ...o });

function main() {
  const html = fs.readFileSync(path.join(RAIZ, 'data', 'index.html'), 'utf8').replace('<script src="app.js"></script>', '');
  let ws = null;
  const dom = new JSDOM(html, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola,
    beforeParse(w) {
      w.WebSocket = class { constructor() { this.readyState = 1; ws = this; } send() {} };
      w.HTMLCanvasElement.prototype.getContext = () => new Proxy({}, { get: () => () => {} });
    },
  });
  const w = dom.window;
  const $ = (id) => w.document.getElementById(id);
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', 'app.js'), 'utf8'));
  ws.onopen();
  const enviar = (m) => ws.onmessage({ data: m });

  console.log('Pérdida prolongada de comunicación (ALM-3, en el cuidador)');
  enviar(enlace({ ble: false, sin_ble_s: 600, visto: true }));
  afirmar($('aviso-com').hidden, '10 min sin enlace: todavía no es prolongada');
  enviar(enlace({ ble: false, sin_ble_s: 45 * 60, visto: true }));
  afirmar(!$('aviso-com').hidden && /Sin comunicación con el equipo portátil hace 45 min/.test($('aviso-com').textContent),
          `45 min: "${$('aviso-com').textContent}"`);
  enviar(enlace({ ble: false, sin_ble_s: 2 * 3600 + 300, visto: false }));
  afirmar(/desde que se encendió el cuidador, 2 h 5 min/.test($('aviso-com').textContent), `nunca conectada: "${$('aviso-com').textContent}"`);
  enviar(enlace({ ble: true, sin_ble_s: 0, visto: true }));
  afirmar($('aviso-com').hidden, 'al reconectarse el aviso desaparece');

  console.log('\nFalla neumática (bit 0x40) con el código del evento');
  enviar(alarma(101, 9, true));
  enviar(vivo({ fallasTec: 0x40 }));
  afirmar(!$('aviso-alarma').hidden && /ALARMA técnica: Falla de válvula/.test($('aviso-alarma').textContent),
          `válvula: "${$('aviso-alarma').textContent}"`);
  enviar(alarma(101, 9, false));
  enviar(alarma(102, 7, true));
  enviar(vivo({ fallasTec: 0x40 }));
  afirmar(/Sobrepresión en el brazalete/.test($('aviso-alarma').textContent), `sobrepresión: "${$('aviso-alarma').textContent}"`);
  enviar(alarma(102, 7, false));
  enviar(vivo({ fallasTec: 0 }));
  afirmar($('aviso-alarma').hidden, 'sin alarmas: aviso oculto');

  console.log('\nBatería crítica (bit 0x20): principal sobre la microSD');
  enviar(alarma(103, 13, true));
  enviar(alarma(104, 14, true));
  enviar(vivo({ fallasTec: 0x30, estado: 5 }));
  afirmar(/^ALARMA técnica: Batería crítica/.test($('aviso-alarma').textContent) && /se va a dormir/.test($('aviso-alarma').textContent),
          `crítica: "${$('aviso-alarma').textContent}"`);
  afirmar($('estado').textContent === 'apagado seguro', `estado: "${$('estado').textContent}"`);

  console.log('\nPróxima medición automática');
  afirmar(/después de la primera medición pedida con el botón/.test($('pa-proxima').textContent), `sin mediciones: "${$('pa-proxima').textContent}"`);
  enviar(presion(201, T0));
  afirmar(/Próxima medición automática ≈ 12:58/.test($('pa-proxima').textContent), `tras una a las 12:00: "${$('pa-proxima').textContent}"`);
  enviar(presion(202, T0 + 3600000, { codigo: 5, motivo: 9 }));   // saltada por batería baja
  afirmar(/batería baja: no se infla/.test($('pa-historial').textContent), 'la saltada aparece en el historial');
  afirmar(/≈ 12:58/.test($('pa-proxima').textContent), `la saltada no cuenta como medición: "${$('pa-proxima').textContent}"`);

  console.log('\nCurva de presión más grande');
  const css = fs.readFileSync(path.join(RAIZ, 'data', 'estilo.css'), 'utf8');
  afirmar(/\.pa-curva \{[^}]*height: clamp\(240px, 35vh, 360px\)/.test(css), 'alto de la curva: 240–360 px (antes 150 px)');
  afirmar(/\.panel-presion \{ grid-column: span 2; \}/.test(css), 'el panel de presión ocupa dos columnas en pantallas anchas');

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  process.exit(fallas ? 1 : 0);
}

main();
