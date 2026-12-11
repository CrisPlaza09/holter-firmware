// tools/probar_pagina/probar_reporte.js — Prueba data/reporte.html sin placas.
//
// Escenario del simulador (lib/cadena + lib/resumen, el mismo código del cuidador):
//   150 s; pausa de 25 a 33 s, confirmada a los 31 s; el cuidador pierde la conexión
//   de 60 a 79 s (hueco de 20 s). Se revisa lo que muestra la página contra lo que se sabe
//   del escenario, y el CSV que descarga.
//
// Uso (desde esta carpeta):  npm install  (una vez)   npm test
'use strict';
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const { JSDOM, VirtualConsole } = require('jsdom');

// Consola de la página: se muestra todo, salvo el aviso de jsdom de que no simula la
// navegación del clic en un enlace de descarga (el CSV sí se genera y se revisa)
const consola = new VirtualConsole();
consola.on('jsdomError', (e) => { if (!/navigation/.test(e.message)) console.error('  [página]', e.message); });
consola.on('error', (...a) => console.error('  [página]', ...a));
consola.on('warn', (...a) => console.error('  [página]', ...a));

const RAIZ = path.resolve(__dirname, '..', '..');
const EXE = path.join(__dirname, process.platform === 'win32' ? 'simular_cuidador.exe' : 'simular_cuidador');
let fallas = 0, pruebas = 0;
function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`); else { fallas++; console.log(`  FALLA ${texto}`); }
}

function simular(args) {
  const r = spawnSync(EXE, args.map(String), { encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`simular_cuidador: ${r.stderr}`);
  return r.stderr.trim().split('\n').filter(Boolean).map((l) => {
    const [, id, codigo, activa, s] = l.split(' ').map(Number);
    return { id, codigo, activa, s };
  });
}

async function main() {
  if (!fs.existsSync(EXE)) {
    console.log('Primero hay que correr probar_pagina.js (compila el simulador).');
    process.exit(1);
  }
  // La pausa produce la alarma a los 28 s con un id conocido: se confirma a los 31 s
  const pre = simular([path.join(__dirname, 'sim.bin'), 30]);
  const pausa = pre.find((a) => a.codigo === 11 && a.activa);
  const rep = path.join(__dirname, 'reporte.bin');
  simular([path.join(__dirname, 'sim.bin'), 150, '--confirmar', pausa.id, 31, '--hueco', 60, 20, '--reporte', rep]);
  const b = fs.readFileSync(rep);
  const mensaje = b.buffer.slice(b.byteOffset, b.byteOffset + b.length);
  console.log(`Reporte: ${b.length} B (76 de cabecera + minutos × 14 + alarmas × 36, más el byte de tipo)`);

  const html = fs.readFileSync(path.join(RAIZ, 'data', 'reporte.html'), 'utf8')
    .replace('<script src="reporte.js"></script>', '');
  let ws = null, csv = null;
  const enviados = [];
  const dom = new JSDOM(html, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola, url: 'http://192.168.4.1/reporte.html',
    beforeParse(w) {
      w.WebSocket = class { constructor(u) { this.url = u; this.readyState = 1; ws = this; } send(d) { enviados.push(JSON.parse(d)); } };
      w.HTMLCanvasElement.prototype.getContext = () => new Proxy({ measureText: () => ({ width: 50 }) },
        { get: (o, k) => (k in o ? o[k] : () => {}) });
      w.URL.createObjectURL = (blob) => { csv = blob; return 'blob:x'; };
      w.URL.revokeObjectURL = () => {};
    },
  });
  const w = dom.window;
  const $ = (id) => w.document.getElementById(id);
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', 'reporte.js'), 'utf8'));

  console.log('\nPedido');
  ws.onopen();
  afirmar(enviados.length === 1 && enviados[0].op === 'reporte', 'al conectar pide {"op":"reporte"}');
  $('b-actualizar').click();
  afirmar(enviados.length === 2 && enviados[1].op === 'reporte', 'el botón Actualizar vuelve a pedirlo');
  afirmar($('b-csv').disabled, 'CSV deshabilitado mientras no hay datos');

  ws.onmessage({ data: '{"tipo":"enlace","ble":true}' });           // texto: se ignora
  ws.onmessage({ data: mensaje });

  console.log('\nSesión');
  afirmar($('r-duracion').textContent === '2 min 30 s', `duración: "${$('r-duracion').textContent}"`);
  afirmar($('r-cobertura').textContent.startsWith('86,7 %') && $('r-cobertura').textContent.includes('130 de 150'),
          `cobertura (20 s de hueco): "${$('r-cobertura').textContent}"`);
  afirmar(!$('r-inicio').textContent.includes('encendido'), `inicio en hora real: "${$('r-inicio').textContent}"`);
  // 130 s recibidos × (ECG + DETECTOR) = 260, más los bloques de eventos (hora, alarma, confirmación, fin)
  const mEnl = /^(\d+) bloques, 20 perdidos, 0 con error$/.exec($('r-enlace').textContent);
  afirmar(mEnl && Number(mEnl[1]) >= 260 && Number(mEnl[1]) <= 270, `enlace: "${$('r-enlace').textContent}"`);
  afirmar($('estado-reporte').dataset.estado === 'conectado', `estado: "${$('estado-reporte').textContent}"`);

  console.log('\nFrecuencia cardíaca');
  const media = Number($('r-fc-media').textContent);
  afirmar(Math.abs(media - 72) <= 2, `media: ${media} lpm`);
  const mn = parseInt($('r-fc-min').textContent, 10), mx = parseInt($('r-fc-max').textContent, 10);
  afirmar(mn >= 60 && mn <= 72 && mx >= 72 && mx <= 85, `mínima ${mn}, máxima ${mx} lpm`);
  const valida = parseFloat($('r-fc-valida').textContent.replace(',', '.'));
  afirmar(valida > 75 && valida < 95, `con FC válida: ${$('r-fc-valida').textContent} (sin la pausa ni el aprendizaje)`);

  console.log('\nCalidad');
  const barras = [...$('r-calidad').children];
  afirmar(barras.length === 5, 'cinco clases');
  const suma = barras.reduce((s, li) => s + parseFloat(li.querySelector('.barra-valor').textContent.replace(',', '.')), 0);
  afirmar(Math.abs(suma - 100) < 0.3, `los porcentajes suman ${suma.toFixed(1)} %`);
  const valida0 = parseFloat(barras[0].querySelector('.barra-valor').textContent.replace(',', '.'));
  afirmar(valida0 > 90, `"Señal válida" ${barras[0].querySelector('.barra-valor').textContent}`);

  console.log('\nAlarmas');
  const filas = [...$('r-alarmas').children];
  afirmar(filas.length === 1 && $('r-sin-alarmas').hidden, 'una alarma en la tabla');
  const c = filas[0] ? [...filas[0].children].map((td) => td.textContent) : [];
  afirmar(c[1] === 'Pausa: más de 3 s sin latidos', `nombre: "${c[1]}"`);
  afirmar(c[2] === 'alta' && filas[0].dataset.prioridad === 'alta', `prioridad: "${c[2]}"`);
  afirmar(c[3] === 'confirmada a los 3 s', `confirmación: "${c[3]}" (alarma a los 28 s, confirmada a los 31 s)`);
  afirmar(/^terminó; duró \d+ s$/.test(c[4] || ''), `término: "${c[4]}"`);

  console.log('\nCSV');
  $('b-csv').click();
  // el Blob de jsdom no tiene .text(): se lee con su FileReader
  const texto = csv ? await new Promise((ok) => { const fr = new w.FileReader(); fr.onload = () => ok(fr.result); fr.readAsText(csv); }) : '';
  const lineas = texto.trim().split('\n');
  afirmar(lineas[0].startsWith('minuto,inicio,fc_media_lpm'), 'cabecera del CSV');
  afirmar(lineas.length === 1 + 3, `3 minutos (${lineas.length - 1} filas)`);
  const min1 = (lineas[2] || '').split(',');
  const s1 = min1.slice(6).reduce((s, v) => s + Number(v), 0);
  afirmar(s1 === 40, `el minuto 1 (60–119 s) tiene 40 s recibidos por el hueco de 20 s (${s1})`);
  afirmar(/^\d{4}-\d\d-\d\dT/.test(min1[1] || ''), `hora del minuto en formato ISO: ${min1[1]}`);

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  w.close();
  process.exit(fallas ? 1 : 0);
}
main().catch((e) => { console.error(e); process.exit(1); });
