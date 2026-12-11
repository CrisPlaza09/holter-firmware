// tools/probar_pagina/probar_bateria.js — Prueba la batería en la página (V5), sin placas.
//
// El simulador corre la cadena real y hace bajar la batería de 7,40 a 6,70 V en 80 s. Cada segundo
// la tensión del pin del divisor pasa por lib/bateria, el mismo estimador de la portátil (promedio
// de 20 s y la tabla Li-ion 2S de Estimador_SoC.ino), y llega a la página por vivo_t, EV_BATERIA y
// la alarma de batería baja. Se revisa el indicador de la barra, el panel Equipo y la alarma.
//
// Uso (desde esta carpeta, después de probar_pagina.js):   node probar_bateria.js
'use strict';
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const { JSDOM, VirtualConsole } = require('jsdom');

const consola = new VirtualConsole();
consola.on('jsdomError', (e) => console.error('  [página]', e.message));
consola.on('error', (...a) => console.error('  [página]', ...a));

const RAIZ = path.resolve(__dirname, '..', '..');
const EXE = path.join(__dirname, process.platform === 'win32' ? 'simular_cuidador.exe' : 'simular_cuidador');
const SEGUNDOS = 80;
let fallas = 0, pruebas = 0;
function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`); else { fallas++; console.log(`  FALLA ${texto}`); }
}

function main() {
  if (!fs.existsSync(EXE)) { console.log('Primero hay que correr probar_pagina.js (compila el simulador).'); process.exit(1); }
  const bin = path.join(__dirname, 'sim_bat.bin');
  const rep = path.join(__dirname, 'reporte_bat.bin');
  const r = spawnSync(EXE, [bin, String(SEGUNDOS), '--sin-pausa', '--bateria', '7.40', '6.70', '--reporte', rep], { encoding: 'utf8' });
  if (r.status !== 0) throw new Error(r.stderr);
  const lecturas = r.stderr.trim().split('\n').filter((l) => l.startsWith('bateria ')).map((l) => l.split(' ').map(Number));
  const alarma = r.stderr.trim().split('\n').find((l) => l.startsWith('alarma ') && l.split(' ')[2] === '4');
  console.log('Estimador (s, mV, %, estado): ' + lecturas.map(([, s, mv, soc, e]) => `${s}: ${mv} ${soc} ${e}`).join(' | '));
  const sAlarma = alarma ? Number(alarma.split(' ')[4]) : -1;
  afirmar(sAlarma > 0, `el estimador activó la alarma de batería baja (s ${sAlarma})`);

  const b = fs.readFileSync(bin);
  const mensajes = [];
  for (let o = 0; o < b.length;) {
    const tipo = b[o], n = b.readUInt16LE(o + 1);
    const d = b.subarray(o + 3, o + 3 + n);
    mensajes.push(tipo === 1 ? d.toString('utf8') : d.buffer.slice(d.byteOffset, d.byteOffset + n));
    o += 3 + n;
  }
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
  let i = 0, segundo = 0;
  const entregar = (hasta) => {
    for (; i < mensajes.length && segundo < hasta; i++) {
      ws.onmessage({ data: mensajes[i] });
      if (typeof mensajes[i] === 'string') segundo++;
    }
  };

  console.log('\nAntes de la primera lectura');
  afirmar($('bat-texto').textContent === 'Batería: --' && $('bat-barra').dataset.estado === 'sin', 'indicador vacío');

  console.log('\nA los 10 s (7,31 V en la batería, 7,36 V promedio)');
  entregar(10);
  afirmar($('bat-texto').textContent === '25 %', `barra: "${$('bat-texto').textContent}"`);
  afirmar($('bat-barra').dataset.estado === 'media', `estado de la barra: ${$('bat-barra').dataset.estado} (≤ 25 %: aviso suave)`);
  afirmar($('bat-nivel').style.width === '25%', `nivel dibujado: ${$('bat-nivel').style.width}`);
  afirmar($('bateria').textContent === '25 %', `Equipo: "${$('bateria').textContent}"`);
  afirmar(/^7,3\d V \(3,6\d V por celda\)$/.test($('bateria-v').textContent), `tensión: "${$('bateria-v').textContent}"`);
  afirmar($('aviso-alarma').hidden, 'sin alarma');

  console.log(`\nA los ${sAlarma + 2} s (batería baja)`);
  entregar(sAlarma + 2);
  afirmar($('bat-barra').dataset.estado === 'baja' && /batería baja/.test($('bat-texto').textContent),
          `barra: "${$('bat-texto').textContent}" (${$('bat-barra').dataset.estado})`);
  afirmar(/BAJA/.test($('bateria').textContent) && $('bateria').dataset.estado === 'baja', `Equipo: "${$('bateria').textContent}"`);
  afirmar(!$('aviso-alarma').hidden && /Batería baja/.test($('aviso-alarma').textContent), `aviso: "${$('aviso-alarma').textContent}"`);
  afirmar(/Batería baja/.test($('alarmas').textContent), 'la alarma aparece en la lista, con botón Confirmar');
  afirmar($('estado').textContent === 'monitoreo', `V9: la alarma no cambia el estado ("${$('estado').textContent}")`);
  afirmar(/ALARMA técnica: Batería baja/.test($('aviso-alarma').textContent), 'el aviso la nombra como técnica');

  w.close();

  console.log('\nReporte de la sesión');
  const rb = fs.readFileSync(rep);
  const hr = fs.readFileSync(path.join(RAIZ, 'data', 'reporte.html'), 'utf8').replace('<script src="reporte.js"></script>', '');
  let wr = null;
  const dr = new JSDOM(hr, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola,
    beforeParse(x) {
      x.WebSocket = class { constructor() { this.readyState = 1; wr = this; } send() {} };
      x.HTMLCanvasElement.prototype.getContext = () => new Proxy({ measureText: () => ({ width: 50 }) },
        { get: (o, k) => (k in o ? o[k] : () => {}) });
    },
  });
  dr.window.eval(fs.readFileSync(path.join(RAIZ, 'data', 'reporte.js'), 'utf8'));
  wr.onopen();
  wr.onmessage({ data: rb.buffer.slice(rb.byteOffset, rb.byteOffset + rb.length) });
  const $r = (id) => dr.window.document.getElementById(id);
  afirmar(/^45 % \(7,40 V\)/.test($r('r-bat-inicio').textContent), `al inicio: "${$r('r-bat-inicio').textContent}"`);
  afirmar(/^5 % \(6,[78]\d V\)/.test($r('r-bat-final').textContent), `al final (último EV_BATERIA, a ≤ 100 mV del promedio): "${$r('r-bat-final').textContent}"`);
  afirmar(/^5 % \(6,\d\d V\)/.test($r('r-bat-min').textContent), `mínima: "${$r('r-bat-min').textContent}"`);
  afirmar(/Batería baja/.test($r('r-alarmas').textContent), 'la alarma de batería baja aparece en la tabla de alarmas');
  dr.window.close();

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  process.exit(fallas ? 1 : 0);
}

main();
