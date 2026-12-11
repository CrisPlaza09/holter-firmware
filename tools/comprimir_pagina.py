"""comprimir_pagina.py — Genera data/*.html.gz, *.js.gz y *.css.gz para el nodo cuidador (V11.6).

El servidor web del cuidador (ESPAsyncWebServer, serveStatic) envía el .gz si existe: la página
principal pasa de ~39 kB a ~13 kB, menos RAM y menos tiempo de radio por cada carga. Los originales
quedan (los usan las pruebas de tools/probar_pagina y sirven de respaldo).

Lo corre PlatformIO solo, antes de compilar o de `-t uploadfs` del entorno cuidador_v7
(extra_scripts = pre:tools/comprimir_pagina.py), así que un .gz nunca queda desactualizado.
A mano:  python tools/comprimir_pagina.py [carpeta_data]
"""
import gzip
import os
import sys

EXT = (".html", ".js", ".css")


def comprimir(carpeta):
    hechos = 0
    for n in sorted(os.listdir(carpeta)):
        ruta = os.path.join(carpeta, n)
        if n.endswith(".gz"):                          # .gz huérfano (se borró el original)
            if not os.path.exists(ruta[:-3]):
                os.remove(ruta)
            continue
        if not n.endswith(EXT):
            continue
        with open(ruta, "rb") as f:
            gz = gzip.compress(f.read(), compresslevel=9, mtime=0)   # mtime=0: mismo contenido, mismo .gz
        destino = ruta + ".gz"
        if os.path.exists(destino):
            with open(destino, "rb") as f:
                if f.read() == gz:
                    continue
        with open(destino, "wb") as f:
            f.write(gz)
        hechos += 1
    if hechos:
        print(f"comprimir_pagina: {hechos} archivo(s) .gz actualizados en {carpeta}")


try:                                                   # dentro de PlatformIO (SCons)
    Import("env")                                      # noqa: F821
    comprimir(os.path.join(env.subst("$PROJECT_DIR"), "data"))   # noqa: F821
except NameError:                                      # a mano
    comprimir(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "data"))
