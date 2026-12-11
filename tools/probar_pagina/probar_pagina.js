// tools/probar_pagina/probar_pagina.js — Prueba la página del nodo cuidador sin placas.
//
// 1. Compila (si hace falta) y corre simular_cuidador: la cadena real sobre ECG sintético
//    produce los mismos mensajes que prueba_cuidador enviaría por el WebSocket.
// 2. Carga data/index.html + data/app.js en jsdom con un WebSocket falso.
// 3. Entrega los mensajes y revisa lo que muestra la página: FC, calidad, hora, estado,
//    enlace y alarmas. Al aparecer la alarma de pausa, "hace clic" en Confirmar, lee el id
//    que la página envía, vuelve a correr el simulador confirmando ESE id, y comprueba que
//    la página la marca como confirmada y luego como finalizada.
//
// Uso (desde esta carpeta):   npm install     (una vez)      npm test
'use strict';
const fs = require('fs');
const path = require('path');
const { execFileSync, spawnSync } = require('child_process');
const { JSDOM, VirtualConsole } = require('jsdom');

// Consola de la página: se muestra todo, salvo el aviso de jsdom de que no simula la
// navegación del clic en un enlace de descarga (el CSV sí se genera y se revisa)
const consola = new VirtualConsole();
consola.on('jsdomError', (e) => { if (!/navigation/.test(e.message)) console.error('  [página]', e.message); });
consola.on('error', (...a) => console.error('  [página]', ...a));
consola.on('warn', (...a) => console.error('  [página]', ...a));

const RAIZ = path.resolve(__dirname, '..', '..');
const EXE = path.join(__dirname, process.platform === 'win32' ? 'simular_cuidador.exe' : 'simular_cuidador');
const SEGUNDOS = 50;
let fallas = 0, pruebas = 0;

function afirmar(cond, texto) {
  pruebas++;
  if (cond) console.log(`  ok   ${texto}`);
  else { fallas++; console.log(`  FALLA ${texto}`); }
}

function compilar() {
  const libs = ['estado', 'resumen', 'cadena', 'qrs', 'fc', 'calidad', 'alarmas', 'bloques', 'contratos', 'ecg_sintetico',
                'medicion_pa', 'fsm_presion', 'osc', 'bateria', 'neumatica', 'inflado_pi', 'brazalete_sim'];
  const inc = libs.map((l) => `-I${path.join(RAIZ, 'lib', l)}`);
  const src = ['estado/estado.cpp', 'resumen/resumen.cpp', 'cadena/cadena.cpp', 'qrs/qrs.cpp', 'fc/fc.cpp', 'calidad/calidad.cpp', 'alarmas/alarmas.cpp',
               'bloques/bloques.cpp', 'contratos/crc32.cpp', 'ecg_sintetico/ecg_sintetico.cpp',
               'medicion_pa/medicion_pa.cpp', 'fsm_presion/fsm_presion.cpp', 'osc/osc.cpp', 'bateria/bateria.cpp',
               'neumatica/neumatica.cpp', 'inflado_pi/inflado_pi.cpp', 'brazalete_sim/brazalete_sim.cpp']
    .map((s) => path.join(RAIZ, 'lib', s));
  execFileSync('g++', ['-std=c++17', '-O2', ...inc, path.join(__dirname, 'simular_cuidador.cpp'), ...src, '-o', EXE],
               { stdio: 'inherit' });
}

// Corre el simulador y devuelve {mensajes, alarmas}
function simular(extra = []) {
  const bin = path.join(__dirname, 'sim.bin');
  const r = spawnSync(EXE, [bin, String(SEGUNDOS), ...extra.map(String)], { encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`simular_cuidador falló: ${r.stderr}`);
  const err = r.stderr;
  const alarmas = err.trim().split('\n').filter((l) => l.startsWith('alarma ')).map((l) => {
    const [, id, codigo, activa, s] = l.split(' ').map(Number);
    return { id, codigo, activa, s };
  });
  const b = fs.readFileSync(bin);
  const mensajes = [];
  for (let o = 0; o < b.length;) {
    const tipo = b[o], n = b.readUInt16LE(o + 1);
    const datos = b.subarray(o + 3, o + 3 + n);
    mensajes.push(tipo === 1 ? datos.toString('utf8')
                             : datos.buffer.slice(datos.byteOffset, datos.byteOffset + n));
    o += 3 + n;
  }
  return { mensajes, alarmas };
}

async function main() {
  if (!fs.existsSync(EXE)) compilar();
  const sim = simular();
  // 5 mensajes por segundo normal (ECG, eventos, vivo, enlace) + los urgentes
  console.log(`Simulador: ${sim.mensajes.length} mensajes en ${SEGUNDOS} s; alarmas: ` +
              sim.alarmas.map((a) => `id ${a.id} código ${a.codigo} ${a.activa ? 'activa' : 'termina'} (s ${a.s})`).join(', '));

  // Página con app.js en línea, WebSocket falso y canvas sin dibujo
  const html = fs.readFileSync(path.join(RAIZ, 'data', 'index.html'), 'utf8')
    .replace('<script src="app.js"></script>', '');
  let ws = null;
  const enviados = [];
  const dom = new JSDOM(html, {
    runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: consola,
    beforeParse(w) {
      w.WebSocket = class {
        constructor(url) { this.url = url; this.readyState = 1; ws = this; }
        send(d) { enviados.push(JSON.parse(d)); }
      };
      w.HTMLCanvasElement.prototype.getContext = () => new Proxy({}, { get: () => () => {} });
    },
  });
  const w = dom.window;
  const $ = (id) => w.document.getElementById(id);
  w.eval(fs.readFileSync(path.join(RAIZ, 'data', 'app.js'), 'utf8'));

  console.log('\nConexión');
  afirmar(ws && ws.url.endsWith('/ws') && ws.binaryType === 'arraybuffer', 'abre el WebSocket /ws en modo binario');
  ws.onopen();
  afirmar(enviados[0] && enviados[0].op === 'hora' && Math.abs(enviados[0].t - Date.now()) < 5000,
          'al conectar envía la hora del navegador ({"op":"hora"})');

  // Entregar mensajes hasta el segundo s (5 por segundo más los urgentes)
  let i = 0, segundo = 0;
  const entregar = (hasta, lista) => {
    for (; i < lista.length && segundo < hasta; i++) {
      ws.onmessage({ data: lista[i] });
      if (typeof lista[i] === 'string') segundo++;       // el texto de enlace cierra cada segundo
    }
  };

  entregar(20, sim.mensajes);
  console.log('\nA los 20 s (ritmo normal, 72 lpm)');
  afirmar(Math.abs(Number($('fc').textContent) - 72) <= 2, `FC mostrada: ${$('fc').textContent} lpm`);
  afirmar($('calidad').textContent === 'Señal válida', `calidad: "${$('calidad').textContent}"`);
  afirmar($('estado').textContent === 'monitoreo', `estado: "${$('estado').textContent}"`);
  afirmar(!$('hora').textContent.includes('desde el encendido') && $('hora').textContent !== '--',
          `hora sincronizada: "${$('hora').textContent}"`);
  afirmar($('enlace').dataset.estado === 'conectado', `enlace: "${$('enlace').textContent}"`);
  // 20 s × (ECG + DETECTOR) + 1 bloque de eventos (lo cierra el cambio de hora a los 2 s)
  afirmar(/^41 bloques, 0 perdidos, 0 con error/.test($('estadisticas').textContent),
          `estadísticas: "${$('estadisticas').textContent}"`);
  afirmar($('alarmas').children.length === 0 && !$('sin-alarmas').hidden, 'sin alarmas');
  afirmar($('aviso-alarma').hidden, 'sin aviso de alarma');

  const pausa = sim.alarmas.find((a) => a.codigo === 11 && a.activa);
  afirmar(pausa !== undefined, `el simulador generó la alarma de pausa (id ${pausa && pausa.id}, s ${pausa && pausa.s})`);
  entregar(pausa.s + 2, sim.mensajes);
  console.log(`\nA los ${pausa.s + 2} s (pausa desde los 25 s)`);
  const li = $('alarmas').querySelector('li');
  afirmar(li !== null, 'aparece una alarma en la lista');
  const nombre = li && li.querySelector('.alarma-nombre').textContent;
  afirmar(nombre && /pausa/i.test(nombre), `nombre de la alarma: "${nombre}"`);
  afirmar(li && li.dataset.estado === 'activa', `estado: ${li && li.dataset.estado}`);
  afirmar($('fc').textContent === '--', `FC durante la pausa: "${$('fc').textContent}"`);
  afirmar($('alarmas').children.length === 1, 'la alarma no se duplica (llega por ALARMA y en el bloque de eventos)');
  afirmar($('estado').textContent === 'monitoreo', `V9: la alarma no cambia el estado ("${$('estado').textContent}")`);
  const aviso = $('aviso-alarma');
  afirmar(!aviso.hidden && aviso.textContent === 'ALARMA fisiológica: Pausa: más de 3 s sin latidos (sin confirmar)',
          `aviso: "${aviso.textContent}"`);
  afirmar(aviso.dataset.confirmada === 'no', 'el aviso late mientras no se confirma');

  // Clic en Confirmar
  const boton = li && li.querySelector('button');
  afirmar(boton && boton.textContent === 'Confirmar', 'tiene botón Confirmar');
  boton.click();
  const ack = enviados.find((e) => e.op === 'ack');
  afirmar(ack && ack.id === pausa.id, `envía {"op":"ack","id":${ack && ack.id}} con el id de la alarma (${pausa.id})`);
  afirmar(boton.disabled && boton.textContent === 'Enviando…', 'el botón queda en "Enviando…"');

  // El portátil procesa la confirmación: se vuelve a simular confirmando ESE id
  const conConf = simular(['--confirmar', ack.id, pausa.s + 3]);
  const nPrevio = i;
  afirmar(conConf.mensajes.slice(0, nPrevio).every((m, k) => typeof m === 'string'
          ? m === sim.mensajes[k]
          : Buffer.compare(Buffer.from(m), Buffer.from(sim.mensajes[k])) === 0),
          'la simulación es determinista (idéntica hasta la confirmación)');
  entregar(pausa.s + 5, conConf.mensajes);
  console.log(`\nA los ${pausa.s + 5} s (tras confirmar)`);
  const li2 = $('alarmas').querySelector('li');
  afirmar(li2.dataset.estado === 'confirmada', `estado: ${li2.dataset.estado}`);
  afirmar(li2.querySelector('button') === null, 'ya no tiene botón');
  afirmar(!$('aviso-alarma').hidden, 'el aviso sigue (la condición persiste)');
  afirmar($('aviso-alarma').textContent.endsWith('(confirmada)') && $('aviso-alarma').dataset.confirmada === 'si',
          `aviso: "${$('aviso-alarma').textContent}"`);

  entregar(SEGUNDOS, conConf.mensajes);
  console.log(`\nA los ${SEGUNDOS} s (ritmo recuperado)`);
  const fin = conConf.alarmas.find((a) => a.codigo === 11 && !a.activa);
  afirmar(fin !== undefined, `el portátil terminó la alarma (s ${fin && fin.s})`);
  afirmar($('alarmas').querySelector('li').dataset.estado === 'finalizada',
          `estado: ${$('alarmas').querySelector('li').dataset.estado}`);
  afirmar(Math.abs(Number($('fc').textContent) - 72) <= 2, `FC de nuevo: ${$('fc').textContent} lpm`);
  afirmar($('calidad').textContent === 'Señal válida', `calidad: "${$('calidad').textContent}"`);
  afirmar($('estado').textContent === 'monitoreo', `estado: "${$('estado').textContent}"`);
  afirmar($('aviso-alarma').hidden, 'el aviso desaparece');

  console.log(`\n${pruebas - fallas}/${pruebas} verificaciones correctas`);
  w.close();
  process.exit(fallas ? 1 : 0);
}

main().catch((e) => { console.error(e); process.exit(1); });
