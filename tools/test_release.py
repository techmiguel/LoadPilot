"""Pruebas de scripts/release.py: python -m pytest tools/test_release.py"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import release as r  # noqa: E402

LOG = "# Cambios\n\n## [Sin publicar] · 0.5.0\n- c\n\n## 0.4.3 · 18/12/2026\n### Corregido\n- b\n\n## 0.4.0 · 05/12/2026\n- a\n"


def test_placas_por_version():
    ini = (ROOT / "platformio.ini").read_text(encoding="utf-8")
    versiones = {p: v for v in r.re.findall(r'LOADPILOT_VERSION=\\"([^\\"]+)', ini) for p in r.placas(ini, v)}
    assert set(versiones) == {"d1mini", "esp32s3"}
    assert r.placas(ini, "9.9.9") == []


def test_notas():
    assert r.notas(LOG, "0.4.3") == "### Corregido\n- b\n"
    assert r.notas(LOG, "0.4.0") == "- a\n"
    assert r.notas(LOG, "0.5.0") is None  # sin publicar
    assert r.notas(LOG, "0.4") is None
    assert r.notas(LOG, "0x4.3") is None
