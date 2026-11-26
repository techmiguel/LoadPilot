# PlatformIO (extra_scripts = pre:...): incrusta src/app/web_ui.html en src/app/web_ui.h como cadena PROGMEM.
# Solo reescribe el .h si cambia, para no forzar recompilaciones.
import pathlib

try:
    Import("env")  # noqa: F821  (definido por PlatformIO)
    root = pathlib.Path(env["PROJECT_DIR"])  # noqa: F821
except NameError:  # ejecutado a mano
    root = pathlib.Path(__file__).resolve().parent.parent

html = (root / "src/app/web_ui.html").read_text(encoding="utf-8")
assert ")WEBUI\"" not in html, "la página no puede contener el delimitador )WEBUI\""
out = ('// GENERADO por scripts/embed_web.py a partir de web_ui.html: no editar a mano.\n'
       '#pragma once\n#include <Arduino.h>\n\nconst char WEB_UI[] PROGMEM = R"WEBUI(' + html + ')WEBUI";\n')
dst = root / "src/app/web_ui.h"
if not dst.exists() or dst.read_text(encoding="utf-8") != out:
    dst.write_text(out, encoding="utf-8")
