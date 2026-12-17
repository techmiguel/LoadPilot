"""Comprueba que una etiqueta se puede publicar y escribe las notas (lo usa .github/workflows/release.yml).

  python scripts/release.py v0.4.3 notas.md   ->  imprime las placas que llevan esa versión: "d1mini"

Cada placa tiene su LOADPILOT_VERSION en platformio.ini: solo se publican las que coinciden con la etiqueta.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
AVISO = """
---
**Antes de instalar:** estos `.bin` no llevan claves. La web queda en solo lectura, sin OTA por red ni Wi-Fi propia, y
la placa solo se conecta si la Wi-Fi ya se guardó desde su web. Si compilaste el tuyo con `include/secrets.h`, no lo
sustituyas por este: vuelve a compilarlo desde esta etiqueta.
"""


def placas(ini, version):
    pares = re.findall(r'LOADPILOT_VERSION=\\"([^\\"]+)\\"\s+-D LOADPILOT_BOARD=\\"([^\\"]+)\\"', ini)
    return [placa for v, placa in pares if v == version]


def notas(changelog, version):
    """Sección "## <versión> · <fecha>" sin el título; None si no está o sigue como [Sin publicar]."""
    m = re.search(rf"^## {re.escape(version)} · \d\d/\d\d/\d{{4}}[^\n]*\n(.*?)(?=^## |\Z)", changelog, re.M | re.S)
    return m and m.group(1).strip() + "\n"


def main(tag, salida):
    version = tag.removeprefix("v")
    p = placas((ROOT / "platformio.ini").read_text(encoding="utf-8"), version)
    if not p:
        sys.exit(f"Ninguna placa de platformio.ini tiene LOADPILOT_VERSION {version}")
    n = notas((ROOT / "CHANGELOG.md").read_text(encoding="utf-8"), version)
    if not n:
        sys.exit(f'CHANGELOG.md: falta la sección "## {version} · dd/mm/aaaa" (¿sigue como [Sin publicar]?)')
    Path(salida).write_text(n + AVISO, encoding="utf-8")
    print(*p)


if __name__ == "__main__":
    main(*sys.argv[1:])
