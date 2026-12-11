#!/usr/bin/env python3
"""Genera test/test_medicion_pa/datos_medicion_pa.h desde las capturas reales del banco v4
(mediciones/ejemplos/brazo1.csv y brazo2.csv): t_ms y crudo del HX711, tal como llegaron.
El test los pasa por lib/medicion_pa, igual que el firmware V5 en el lazo.
Uso: python3 tools/generar_test_medicion_pa.py"""
import os
RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = ['/* datos_medicion_pa.h — GENERADO por tools/generar_test_medicion_pa.py. No editar a mano. */',
       '#pragma once', '#include <stdint.h>', '']
for k, nombre in enumerate(['brazo1', 'brazo2']):
    ruta = os.path.join(RAIZ, 'mediciones', 'ejemplos', nombre + '.csv')
    offset = None; t = []; c = []
    for l in open(ruta):
        if l.startswith('# offset_raw:'): offset = int(l.split(':')[1])
        if l[0].isdigit():
            a, b, _ = l.strip().split(','); t.append(int(a)); c.append(int(b))
    out.append(f'#define CAP{k}_OFFSET {offset}')
    out.append(f'#define CAP{k}_N {len(t)}')
    out.append(f'static const uint32_t CAP{k}_T[{len(t)}] = {{{", ".join(map(str, t))}}};')
    out.append(f'static const int32_t CAP{k}_CRUDO[{len(c)}] = {{{", ".join(map(str, c))}}};')
    out.append('')
dst = os.path.join(RAIZ, 'test', 'test_medicion_pa', 'datos_medicion_pa.h')
os.makedirs(os.path.dirname(dst), exist_ok=True)
open(dst, 'w').write('\n'.join(out))
print('escrito', dst)
