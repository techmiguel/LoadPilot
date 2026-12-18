# -*- coding: utf-8 -*-
"""Caja imprimible en 3D para la placa LoadPilot LP-H1 (90 x 70 mm, 1,6 mm).

Sin interfaz:
    freecadcmd enclosure/generate_enclosure.py
o desde la consola Python de FreeCAD, con hardware/loadpilot-board como directorio de trabajo:
    exec(open(r"enclosure/generate_enclosure.py", encoding="utf-8").read())

Coordenadas: las del STEP exportado con
    kicad-cli pcb export step --subst-models --user-origin 100x170mm
es decir, esquina inferior izquierda del PCB en (0, 0), X = x_kicad - 100, Y = 170 - y_kicad.

Piezas:
  Base  caja con suelo, 4 columnas bajo los taladros M3 del PCB y huecos para J1, J2 y J3.
  Tapa  con 4 postes que aprietan el PCB contra las columnas (los mismos 4 tornillos M3
        atraviesan tapa, poste y PCB, y roscan en la columna) y ventanas para los LED.
RESET, BOOT y el conector J4 de programación quedan dentro: se usan con la tapa quitada.

KiCad 10 no trae modelo 3D de J1, J2 ni J3: sus alturas salen de los planos de la hoja de datos
(Connfly DS1128-09, Connfly DS1095, HRO TYPE-C-31-M-12). El ajuste no se ha comprobado con piezas reales.
"""
import os
import FreeCAD as App
import Mesh
import Part
from FreeCAD import Vector as V

try:
    OUT = os.path.dirname(os.path.abspath(__file__))
except NameError:   # exec() desde la consola de FreeCAD
    OUT = os.path.join(os.getcwd(), "enclosure")

# ---------------------------------------------------------------- parámetros
PCB_W, PCB_H, PCB_T = 90.0, 70.0, 1.6
CL = 0.4            # holgura PCB-pared
W = 2.0             # pared
FLOOR = 2.0         # suelo
STAND = 4.0         # altura del PCB sobre el suelo (patillas THT por debajo)
LT = 2.0            # grosor de la tapa
Z_PCB = FLOOR + STAND           # cara inferior del PCB
Z_TOP = Z_PCB + PCB_T           # cara superior del PCB

# Alturas sobre la cara superior del PCB, de los planos de cada hoja de datos (sin medir).
H_RJ45 = 13.1       # J3 Connfly DS1128-09 (pieza más alta)
H_USBA = 7.1        # J2 Connfly DS1095
H_USBC = 3.26       # J1 HRO TYPE-C-31-M-12
AIR = 1.5           # aire sobre la pieza más alta
Z_LID = Z_TOP + H_RJ45 + AIR    # cara inferior de la tapa

HOLES = [(4, 4), (86, 4), (4, 66), (86, 66)]   # H1-H4 del PCB
LEDS = [(4, 36), (8, 36), (12, 36), (16, 36)]  # D1-D4: PWR, WIFI, INV, RLY
LED_D = 2.2

# Huecos en paredes: (desde, hasta) en el eje de la pared, (z0, z1)
J1_CUT = ((47.5, 60.5), (Z_TOP - 1.5, Z_TOP + H_USBC + 2.5))   # pared izquierda, eje Y
J2_CUT = ((9.0, 26.0), (Z_TOP - 0.5, Z_TOP + H_USBA + 1.0))    # pared frontal, eje X
J3_CUT = ((37.5, 59.5), (Z_TOP - 0.5, Z_TOP + H_RJ45 + 0.5))   # pared frontal, eje X

x0, y0 = -CL - W, -CL - W
x1, y1 = PCB_W + CL + W, PCB_H + CL + W


def box(ax, bx, ay, by, az, bz):
    return Part.makeBox(bx - ax, by - ay, bz - az, V(ax, ay, az))


def cyl(x, y, r, z0, z1):
    return Part.makeCylinder(r, z1 - z0, V(x, y, z0))


def base():
    shell = box(x0, x1, y0, y1, 0, Z_LID).cut(box(x0 + W, x1 - W, y0 + W, y1 - W, FLOOR, Z_LID + 1))
    for x, y in HOLES:   # columnas con agujero piloto para M3 autorroscante
        shell = shell.fuse(cyl(x, y, 3.0, FLOOR - 0.1, Z_PCB)).cut(cyl(x, y, 1.25, FLOOR, Z_PCB + 1))
    (a, b), (za, zb) = J1_CUT
    shell = shell.cut(box(x0 - 1, x0 + W + 1, a, b, za, zb))
    for (a, b), (za, zb) in (J2_CUT, J3_CUT):
        shell = shell.cut(box(a, b, y0 - 1, y0 + W + 1, za, zb))
    return shell.removeSplitter()


def lid():
    top = box(x0, x1, y0, y1, Z_LID, Z_LID + LT)
    skirt = box(x0 + W + 0.25, x1 - W - 0.25, y0 + W + 0.25, y1 - W - 0.25, Z_LID - 2, Z_LID)
    skirt = skirt.cut(box(x0 + W + 1.45, x1 - W - 1.45, y0 + W + 1.45, y1 - W - 1.45, Z_LID - 3, Z_LID))
    part = top.fuse(skirt)
    for x, y in HOLES:   # postes que aprietan el PCB; paso libre M3 y avellanado para la cabeza
        part = part.fuse(cyl(x, y, 3.0, Z_TOP, Z_LID))
        part = part.cut(cyl(x, y, 1.7, Z_TOP - 1, Z_LID + LT + 1)).cut(cyl(x, y, 3.0, Z_LID + LT - 1.2, Z_LID + LT + 1))
    for x, y in LEDS:
        part = part.cut(cyl(x, y, LED_D / 2, Z_LID - 1, Z_LID + LT + 1))
    # Huecos de los conectores que suben más que la falda de la tapa
    for (a, b), (za, zb) in (J3_CUT,):
        part = part.cut(box(a, b, y0 - 1, y0 + W + 1.5, za, zb + 0.01))
    return part.removeSplitter()


doc = App.newDocument("loadpilot_enclosure")
b, l = base(), lid()
for name, shape in (("Base", b), ("Lid", l)):
    doc.addObject("Part::Feature", name).Shape = shape
assert b.isValid() and l.isValid(), "sólido no válido"
doc.recompute()
os.makedirs(os.path.join(OUT, "stl"), exist_ok=True)
fcstd = os.path.join(OUT, "enclosure_loadpilot.FCStd")
if os.path.exists(fcstd):
    os.remove(fcstd)   # evita la copia .FCBak que deja FreeCAD al sobrescribir
doc.saveAs(fcstd)
Part.export([doc.Base, doc.Lid], os.path.join(OUT, "enclosure_loadpilot_assembly.step"))
# STL ya orientados para imprimir: base con el suelo en la cama, tapa boca abajo
Mesh.Mesh(b.tessellate(0.05)).write(os.path.join(OUT, "stl", "enclosure_base.stl"))
lid_print = l.copy()
lid_print.rotate(V(0, 0, Z_LID + LT / 2), V(1, 0, 0), 180)
lid_print.translate(V(0, 0, -lid_print.BoundBox.ZMin))
Mesh.Mesh(lid_print.tessellate(0.05)).write(os.path.join(OUT, "stl", "enclosure_lid.stl"))
bb = b.fuse(l).BoundBox
print(f"OK caja {bb.XLength:.1f} x {bb.YLength:.1f} x {bb.ZLength:.1f} mm -> {OUT}")
