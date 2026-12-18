# LoadPilot board · LP-H1

**One master board for the LoadPilot controller: reads the inverter over RS232, RS485 or USB, from a single RJ45 that you adapt to each inverter with solder jumpers.**

![KiCad](https://img.shields.io/badge/KiCad-10-314CB0?logo=kicad&logoColor=white)
![MCU](https://img.shields.io/badge/MCU-ESP32--S3--WROOM--1-E7352C)
![Status](https://img.shields.io/badge/status-rev%20B%20prototype%2C%20untested-lightgrey)
![Assembly](https://img.shields.io/badge/assembly-JLCPCB%20full%20PCBA-blue)
![DRC](https://img.shields.io/badge/DRC%20%2F%20ERC-0%20errors-brightgreen)
![License](https://img.shields.io/badge/license-CERN--OHL--W--2.0-blue)

<p align="center">
  <img src="docs/board_top.png" alt="PCB render, top side" width="49%">
  <img src="docs/board_bottom.png" alt="PCB render, bottom side" width="49%">
</p>

> [!IMPORTANT]
> **Rev B, prototype.** This revision is ready to order, but it has **not** been manufactured, assembled or tested yet. It passes the KiCad electrical and design rule checks and the kicad-verify gate, but nothing in this folder has been measured on real hardware. The hardware LoadPilot runs on today is described in [docs/hardware.md](../../docs/hardware.md).

---

## Table of contents
- [What it does](#what-it-does)
- [Specifications](#specifications)
- [Connectors](#connectors)
- [Adapting the RJ45 to your inverter](#adapting-the-rj45-to-your-inverter)
- [Status LEDs](#status-leds)
- [First firmware flashing](#first-firmware-flashing)
- [Manufacturing and assembly](#manufacturing-and-assembly)
- [Enclosure](#enclosure)
- [Design verification](#design-verification)
- [Known limits](#known-limits)
- [Repository layout](#repository-layout)
- [License](#license)

## What it does
- **One board for several inverters.** The inverter's communication port reaches the board through one RJ45 (RS232 or RS485) or one USB-A socket (inverters with a USB-serial bridge such as the CH340).
- **No hardware variants.** A matrix of 35 solder jumpers routes each RJ45 contact to the signal your inverter uses. All jumpers ship open.
- **Simple power.** A USB-C socket, power only, 5 V from a phone charger of at least 1.5 A.
- **Status at a glance.** Four LEDs: power, Wi-Fi, inverter link and relays.
- **Easy first flash.** A 6-pin header plus RESET and BOOT buttons, for a 3.3 V USB-serial adapter.

## Specifications
| | |
|---|---|
| MCU | ESP32-S3-WROOM-1-N4 (4 MB flash, on-board PCB antenna) |
| Power input | 5 V from USB-C (power only, CC pins pulled down 5.1 kΩ), SMF5.0A TVS on VBUS |
| Regulator | AMS1117-3.3 LDO |
| RS232 | MAX3232E (±15 kV IEC ESD on the RS232 pins per TI, which asks for the 1 µF VCC capacitor C13), on its own UART (GPIO17 TX, GPIO18 RX) |
| RS485 | SP3485, on its own UART (GPIO15 DI, GPIO16 RO, GPIO7 DE/RE), 120 Ω terminator on a jumper, SM712 TVS on A/B |
| USB host | USB-A socket on the ESP32-S3 native USB (GPIO19/20), 500 mA PTC fuse on VBUS, USBLC6-2 ESD protection |
| LEDs | PWR (green, fixed on 3.3 V), WIFI GPIO4 (blue), INV GPIO5 (orange), RELAY GPIO6 (red) |
| Board | 90 × 70 mm, 2 layers, 1.6 mm, 4 × M3 holes, all parts on top |

## Connectors
| Ref | Connector | Use |
|---|---|---|
| J1 | USB-C | 5 V power input. Data lines not connected. |
| J2 | USB-A | Inverter with a USB port. The board is the USB host. |
| J3 | RJ45 | Inverter RS232 or RS485 port. Pins set by the jumper matrix. |
| J4 | 1×6 header, 2.54 mm | First flashing: GND, 3V3 (through JP37, open), TX, RX, EN, IO0 |

Use **either** the RJ45 **or** the USB-A, not both at once.

## Adapting the RJ45 to your inverter

The matrix on the right of the board has one row per RJ45 contact (1, 2, 3, 5, 6, 7, 8) and one column per signal. Close a jumper with a blob of solder to connect that RJ45 contact to that signal:

| Column | Signal | Direction |
|---|---|---|
| TX | RS232 transmit (MAX3232 T1OUT) | board → inverter |
| RX | RS232 receive (MAX3232 R1IN) | inverter → board |
| A | RS485 A (non-inverting) | both |
| B | RS485 B (inverting) | both |
| GND | Ground | |

Rules:
1. Look up your inverter's port pinout in its manual. Each used RJ45 contact gets **exactly one** closed jumper in its row.
2. For RS232 close three jumpers: the contact where the inverter **transmits** goes to **RX**, the one where it **receives** goes to **TX**, and its ground goes to **GND**.
3. For RS485 close A, B and, when the inverter manual says so, GND.
4. Close **TERM 120R** only if the board is at the end of an RS485 line longer than a few metres, or the inverter asks for termination.
5. **Pin 4 is not connected** on this board, on purpose: many inverters carry 12 V on RJ45 pin 4. There is no jumper for it.

Closing two jumpers in the same row joins two signals: check the matrix against the manual before powering on.

## Status LEDs
Planned behaviour:

| LED | On | Blinking | Off |
|---|---|---|---|
| PWR | 3.3 V present | | No power |
| WIFI | Connected | Connecting | Wi-Fi off |
| INV | Inverter readings valid | Read errors | No inverter configured |
| RELAY | Relays reachable | Some relay not answering | No relays configured |

PWR is wired to 3.3 V. The other three are driven by the firmware, and LoadPilot does not drive them yet (separate change).

## First firmware flashing
The ESP32-S3 can also be flashed over its native USB, but on this board that port goes to the USB-A host socket, so the first flash uses J4 and a **3.3 V** USB-serial adapter (do not use a 5 V one):

| J4 pin | Board | Adapter |
|---|---|---|
| 1 GND | GND | GND |
| 2 3V3 | not connected while JP37 is open | leave open and power the board from J1 |
| 3 TX | ESP32 U0TXD | RX |
| 4 RX | ESP32 U0RXD | TX |
| 5 EN | reset | DTR/RTS auto-reset (optional) |
| 6 IO0 | boot | DTR/RTS auto-reset (optional) |

J4 pin 2 reaches the 3.3 V rail only through solder jumper **JP37 (J4 3V3)**, open from the factory, so an adapter cannot push 3.3 V back into the regulator. Close JP37 only if you must power the board from a 3.3 V adapter (one that can supply 500 mA, the minimum the ESP32-S3 datasheet asks for) **with J1 unplugged**.

Without auto-reset: hold **BOOT**, press and release **RESET**, release **BOOT**, then flash as described in the main [README](../../README.md). After the first flash, updates go over Wi-Fi (OTA).

## Manufacturing and assembly
`fabrication/` holds what JLCPCB asks for, generated from the board:

| File | Contents |
|---|---|
| `gerbers_JLCPCB.zip` | Gerbers and Excellon drill files (PTH and NPTH) |
| `BOM_JLCPCB.csv` | 28 lines, 42 parts, every one with its LCSC code |
| `CPL_JLCPCB.csv` | Placement of the 42 parts, top side |

Regenerate them with KiCad's Python (KiCad 10):
```bash
"C:/Program Files/KiCad/10.0/bin/python.exe" scripts/generate_fab.py
```

When ordering:
- 2 layers, 1.6 mm, HASL or ENIG, any colour.
- **Check every part's position and rotation in JLCPCB's placement preview** before paying. The CPL uses KiCad's footprint orientation; JLCPCB's library models do not always share it. This has not been checked yet for this board.
- The solder jumpers and the mounting holes are left out of the BOM and CPL on purpose.
- The ESP32-S3-WROOM-1 footprint is a copy of KiCad's with the 12 thermal vias drilled at 0.3 mm instead of 0.2 mm, the smallest drill of JLCPCB's standard process (`LoadPilot.pretty/`).

## Enclosure
`enclosure/` holds a two-part 3D-printable box (base and screwed lid), generated by a FreeCAD script:

| File | Contents |
|---|---|
| `stl/enclosure_base.stl` | Base, floor on the bed |
| `stl/enclosure_lid.stl` | Lid, top face on the bed |
| `enclosure_loadpilot.FCStd` | FreeCAD document |
| `enclosure_loadpilot_assembly.step` | Base and lid in assembly position |
| `generate_enclosure.py` | Parametric script that generates all of the above |

```bash
freecadcmd enclosure/generate_enclosure.py
```

- Outside 94.8 × 74.8 × 24.2 mm. Openings for J1 (side) and J2, J3 (front), and four windows over the LEDs.
- Four M3 × 20 self-tapping screws go through the lid, its posts and the board holes, and bite into the base columns: they hold the board and close the box.
- RESET, BOOT and J4 stay inside: open the lid for the first flash.
- Connector heights come from the manufacturers' drawings (RJ45 13.1 mm, USB-A 7.1 mm, USB-C 3.26 mm above the board), not from measured parts: KiCad 10 ships no 3D model for J1, J2, J3, SW1 and SW2. Check the openings against the parts you receive before printing.

## Design verification
Checked with KiCad 10 and the kicad-verify gate (profile `jlcpcb-1-2-layer-standard`):

- ERC: 0 errors, 0 warnings.
- DRC: 0 errors, 0 unrouted connections, schematic and board in sync. 4 warnings: the library silkscreen of U1 and J1 runs past the board edge, where it is clipped.
- kicad-verify gate (deterministic checks plus the independent review): 35 of 43 requirements verified, 0 failed, including pins against the datasheets, BOM and Gerbers against the board, power and protection against the part ratings, and the RJ45 pin 4 left open. Three findings are accepted as deviations:
  - J3 pads 9–12 have no schematic pin: they are the RJ45's two built-in LEDs, not used.
  - U1 and J1 placement coordinates differ from their pad centres (3.6 and 1.5 mm): to be confirmed in JLCPCB's preview.
- 5 requirements are not verifiable from files alone: pinout and footprint for the parts whose datasheets are image-only drawings (SM712, USB-C, USB-A, buttons), the automatic polarity check of the two TVS parts, isolation (none on this board) and one design-intent field. Those parts were checked by hand against their drawings instead.
- Independent review (`kicadverify review`, run against the part datasheets): it found that rev A lacked TVS protection on the USB-C and RS485 lines, that J4 pin 2 could back-feed the regulator, and that the MAX3232E lacked the 1 µF VCC capacitor its IEC ESD rating needs. All four are fixed in rev B.
- Human checks: the 20 footprints are approved against the datasheets of the ordered parts, and polarity and pin 1 are signed off (HUM-POL-001). Still open: the 1:1 paper fit check with the real parts, JLCPCB's placement preview and the prototype test.

The tracks were routed with Freerouting. The USB lines are not impedance-controlled: fine for USB Full Speed (12 Mbit/s), which is what USB-serial bridges use.

## Known limits
- **Not tested.** See the note at the top.
- The SP3485 has no fail-safe bias resistors: an idle, unterminated RS485 line may read noise. Most inverters bias their own port.
- The board does not read the charger's current advertisement (CC pins only pulled down). Use a 5 V charger of at least 1.5 A: estimated budget, ESP32-S3 Wi-Fi peaks plus up to 500 mA on the USB-A port, not measured.
- The USB-C input has a TVS but no reverse-polarity or overvoltage cut-off.
- The AMS1117-3.3 drops up to 1.3 V at 0.8 A (datasheet), so the 3.3 V rail needs about 4.6 V at the board. A long or thin USB-C cable plus Wi-Fi peaks and a loaded USB-A port could pull it below that. Not measured.
- The AMS1117 output capacitors are ceramic (C3 22 µF, C4 10 µF); the AMS datasheet specifies 22 µF tantalum for stability. Check the 3.3 V rail for oscillation on the prototype.
- The SMF5.0A stand-off voltage is 5.0 V; a charger at the top of the USB range (5.25 V) is above it, so the TVS leaks more than its rated 400 µA there. Its breakdown is 6.4 V minimum, so it does not clamp normal VBUS.
- The USB-A port voltage can sag: F1 can measure up to 1 Ω before it trips (datasheet), about 0.5 V at 500 mA, on top of the USB-C cable drop. Not measured.
- About 490 µF (C1 + C2) sits on the USB-C VBUS with no inrush limiting, more than the 10 µF the USB spec allows a device at attach. A phone charger is expected to cope, but this has not been measured; some chargers may trip on plug-in.
- The RS232 port has one channel (TX/RX). No RTS/CTS.
- Firmware support for the LEDs and for the RS232/RS485 UARTs is not in LoadPilot yet.

## Repository layout
```
loadpilot-board.kicad_pro / .kicad_sch / .kicad_pcb   KiCad 10 project
LoadPilot.pretty/       local footprint (ESP32-S3-WROOM-1 with 0.3 mm vias)
fabrication/            Gerbers, BOM and CPL for JLCPCB
scripts/generate_fab.py regenerates fabrication/
enclosure/              3D-printable enclosure and its FreeCAD script
docs/                   board renders
```

## License
The hardware in this folder (schematic, board, fabrication files and enclosure) is licensed under the **CERN Open Hardware Licence Version 2 – Weakly Reciprocal** ([LICENSE](LICENSE)). The LoadPilot firmware in the rest of the repository keeps its own MIT license.
