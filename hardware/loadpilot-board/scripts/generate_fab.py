"""Genera las salidas de fabricación para JLCPCB: Gerbers, taladros, BOM y CPL.

Uso (con el Python que trae KiCad, para tener el módulo pcbnew):
    "C:/Program Files/KiCad/10.0/bin/python.exe" scripts/generate_fab.py
"""
import csv
import shutil
import subprocess
import zipfile
from collections import defaultdict
from pathlib import Path

import pcbnew

ROOT = Path(__file__).resolve().parent.parent
PCB = ROOT / "loadpilot-board.kicad_pcb"
OUT = ROOT / "fabrication"
GERBERS = OUT / "gerbers"
CLI = shutil.which("kicad-cli") or "C:/Program Files/KiCad/10.0/bin/kicad-cli.exe"
LAYERS = "F.Cu,B.Cu,F.Paste,F.SilkS,B.SilkS,F.Mask,B.Mask,Edge.Cuts"


def run(*args):
    subprocess.run([CLI, *args], check=True)


def gerbers():
    if GERBERS.exists():
        shutil.rmtree(GERBERS)
    GERBERS.mkdir(parents=True)
    run("pcb", "export", "gerbers", "--layers", LAYERS, "--use-drill-file-origin",
        "--subtract-soldermask", "-o", str(GERBERS), str(PCB))
    run("pcb", "export", "drill", "--format", "excellon", "--excellon-separate-th",
        "--generate-map", "--map-format", "gerberx2", "-o", str(GERBERS), str(PCB))
    with zipfile.ZipFile(OUT / "gerbers_JLCPCB.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(GERBERS.iterdir()):
            z.write(f, f.name)


def bom_and_cpl():
    board = pcbnew.LoadBoard(str(PCB))
    groups = defaultdict(list)
    cpl = []
    for fp in board.GetFootprints():
        # Puentes de soldadura y taladros: sin montaje (atributo de la librería).
        if fp.IsExcludedFromBOM() or fp.IsExcludedFromPosFiles():
            continue
        ref = fp.GetReference()
        lcsc = fp.GetFieldText("LCSC") if fp.HasField("LCSC") else ""
        name = fp.GetFPID().GetLibItemName().wx_str()
        groups[(fp.GetValue(), name, lcsc)].append(ref)
        # THT: el origen de la huella es el pin 1; JLCPCB espera el centro de la pieza.
        # SMD: el origen de la librería ya es el centro del cuerpo.
        pos = fp.GetPosition()
        if fp.GetAttributes() & pcbnew.FP_THROUGH_HOLE:
            box = pcbnew.BOX2I()
            for pad in fp.Pads():
                if pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and pad.GetNumber():
                    box.Merge(pad.GetPosition())
            pos = box.GetCenter()
        cpl.append([ref, f"{pcbnew.ToMM(pos.x):.3f}mm", f"{-pcbnew.ToMM(pos.y):.3f}mm",
                    "Bottom" if fp.IsFlipped() else "Top", f"{fp.GetOrientationDegrees() % 360:g}"])
    key = lambda r: (r.rstrip("0123456789"), int(r[len(r.rstrip("0123456789")):] or 0))
    with open(OUT / "BOM_JLCPCB.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Comment", "Designator", "Footprint", "LCSC Part #"])
        for (value, name, lcsc), refs in sorted(groups.items(), key=lambda g: key(sorted(g[1], key=key)[0])):
            w.writerow([value, ",".join(sorted(refs, key=key)), name, lcsc])
    with open(OUT / "CPL_JLCPCB.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["Designator", "Mid X", "Mid Y", "Layer", "Rotation"])
        w.writerows(sorted(cpl, key=lambda r: key(r[0])))
    missing = [r for (_, _, lcsc), refs in groups.items() if not lcsc for r in refs]
    assert not missing, f"sin código LCSC: {missing}"
    return sum(len(r) for r in groups.values()), len(groups)


if __name__ == "__main__":
    gerbers()
    parts, lines = bom_and_cpl()
    print(f"OK: {parts} piezas en {lines} líneas de BOM -> {OUT}")
