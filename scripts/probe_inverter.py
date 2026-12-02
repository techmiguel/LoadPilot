#!/usr/bin/env python3
"""Sonda Modbus RTU de SOLO LECTURA para identificar el protocolo de un inversor nuevo (docs/inverters/SONDEO.md).

Transportes:
  --port COM5            puerto serie directo: adaptador USB-RS485 o el USB-B del inversor
  --port COM5 --bridge   D1 Mini con el firmware tools_bridge + módulo RS485

Uso normal en la visita (una sola orden, guiada; o doble clic en scripts/visita.cmd):
  python scripts/probe_inverter.py visita

Órdenes:
  visita     todo seguido: autoprueba, puerto, barrido, identidad, volcado y pruebas contra la pantalla -> .zip
  ports      lista los puertos serie
  selftest   comprueba CRC y análisis de tramas sin hardware
  sniff      solo escucha (p. ej. lo que pregunta el dongle Wi-Fi original)
  scan       busca velocidad, esclavo y función que responden
  info       versiones y n.º de serie (mapa SRNE): la prueba más rápida de que el mapa es el correcto
  dump       lee uno a uno los rangos de registros conocidos y guarda CSV
  watch      lee cada N s los registros clave (mapa SRNE candidato) para compararlos con la pantalla

Todo lo que se imprime se guarda también en logs/probe-<fecha>.log. Solo se construyen lecturas 0x03/0x04.
"""
import argparse
import csv
import datetime as dt
import os
import sys
import time

LOG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "logs")
_log = None


def out(msg=""):
    print(msg, flush=True)
    if _log:
        _log.write(msg + "\n")
        _log.flush()


# ---------------------------------------------------------------- Modbus (solo lectura)
def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def build_read(slave, fc, reg, qty=1):
    if fc not in (3, 4):  # regla obligatoria (ADR 0002): nunca se escribe en el inversor
        raise ValueError("solo lectura: función 0x03/0x04")
    f = bytes([slave, fc, reg >> 8, reg & 0xFF, qty >> 8, qty & 0xFF])
    c = crc16(f)
    return f + bytes([c & 0xFF, c >> 8])


def parse_read(rx, slave, fc, qty):
    """(ok, valor): ('data', [u16...]) | ('exc', código) | ('crc_ok_other', None) | ('bad', None) | ('none', None)."""
    if not rx:
        return "none", None
    if len(rx) < 5 or crc16(rx) != 0:
        return "bad", None
    if rx[0] != slave and slave != 255:
        return "crc_ok_other", None
    # Excepción estándar (fc|0x80) o la variante PowMr "fc 82" de 5 bytes
    if rx[1] == (fc | 0x80) or (len(rx) == 5 and rx[1] == fc and rx[2] & 0x80):
        return "exc", rx[2]
    if rx[1] != fc or rx[2] != 2 * qty or len(rx) != 5 + 2 * qty:
        return "crc_ok_other", None
    return "data", [(rx[3 + 2 * i] << 8) | rx[4 + 2 * i] for i in range(qty)]


EXC = {1: "función no soportada", 2: "registro inexistente", 3: "valor no válido", 4: "fallo del equipo"}


def exc_text(code):
    return EXC.get(code & 0x7F, "otro")


def swap(v):
    return ((v & 0xFF) << 8) | (v >> 8)


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def ascii2(v):
    return "".join(chr(b) if 32 <= b < 127 else "." for b in (v >> 8, v & 0xFF))


# ---------------------------------------------------------------- transportes
class Direct:
    def __init__(self, port):
        import serial
        self.s = serial.Serial(port, 9600, timeout=0.05)

    def set_baud(self, baud):
        self.s.baudrate = baud

    def _read_frame(self, first_ms, gap_ms=30):
        buf, t0, last = bytearray(), time.time(), None
        while True:
            chunk = self.s.read(256)
            now = time.time()
            if chunk:
                buf += chunk
                last = now
            elif not buf and now - t0 > first_ms / 1000:
                break
            elif buf and now - last > gap_ms / 1000:
                break
            if now - t0 > first_ms / 1000 + 2:
                break
        return bytes(buf)

    def txrx(self, req):
        self.s.reset_input_buffer()
        self.s.write(req)
        self.s.flush()
        rx = self._read_frame(500)
        return rx[len(req):] if rx.startswith(req) else rx  # algunos adaptadores devuelven el eco

    def listen(self, ms):
        return self._read_frame(ms, 50)


class Bridge:
    def __init__(self, port):
        import serial
        self.s = serial.Serial(port, 115200, timeout=3)
        t0 = time.time()  # al abrir el puerto el D1 Mini se reinicia
        while time.time() - t0 < 6:
            line = self.s.readline().decode(errors="replace").strip()
            if line.startswith("READY"):
                return
            if line.startswith("E"):
                raise RuntimeError("puente: " + line)
        raise RuntimeError("el puente no respondió READY: ¿firmware tools_bridge cargado? ¿puerto correcto?")

    def _cmd(self, cmd):
        self.s.write((cmd + "\n").encode())
        while True:
            line = self.s.readline().decode(errors="replace").strip()
            if not line:
                raise RuntimeError("el puente no contesta a " + cmd)
            if line[0] in "ROE":
                if line[0] == "E":
                    raise RuntimeError("puente: " + line[1:])
                return line

    def set_baud(self, baud):
        self._cmd("B%d" % baud)

    def txrx(self, req):
        return bytes.fromhex(self._cmd("T" + req.hex().upper())[1:])

    def listen(self, ms):
        return bytes.fromhex(self._cmd("L%d" % ms)[1:])


def open_link(a):
    if not a.port:
        sys.exit("Falta --port (ver: probe_inverter.py ports)")
    link = Bridge(a.port) if a.bridge else Direct(a.port)
    if getattr(a, "baud", None):
        link.set_baud(a.baud)
    return link


def read(link, slave, fc, reg, qty=1, tries=2):
    req = build_read(slave, fc, reg, qty)
    for t in range(tries):
        time.sleep(0.05)  # SRNE necesita ~50 ms de silencio entre peticiones (RAR/esphome-srne-inverter)
        rx = link.txrx(req)
        kind, val = parse_read(rx, slave, fc, qty)
        if kind != "none" and kind != "bad":
            return kind, val, rx
    return kind, val, rx


# ---------------------------------------------------------------- órdenes
BAUDS = [9600, 2400, 19200, 4800, 115200]
SLAVES = [1, 255, 2, 4, 5, 10, 247, 3, 6, 7, 8, 9]
# 0x0100/0x0200 = SRNE (baterías / red y carga), 0x000A = info de producto SRNE, 4501 = PowMr/Sumry, 0 = genérico
PROBE_REGS = [0x0100, 0x0200, 0x000A, 4501, 0]


def cmd_scan(a):
    scan_summary(scan(open_link(a), a.all))


def scan(link, all_):
    """Devuelve [(baud, esclavo, fc, reg, tipo)] con las respuestas de CRC válido."""
    hits = []
    for baud in BAUDS:
        link.set_baud(baud)
        noise = link.listen(1500)
        out("\n===== %d bd · escucha pasiva: %s" % (baud, noise.hex(" ") if noise else "silencio (normal)"))
        garbage = 0
        for slave in SLAVES:
            for reg in PROBE_REGS:
                for fc in (3, 4):
                    req = build_read(slave, fc, reg)
                    time.sleep(0.05)
                    rx = link.txrx(req)
                    kind, val = parse_read(rx, slave, fc, 1)
                    if kind == "none":
                        continue
                    if kind == "bad":
                        garbage += 1
                        out("  esc %3d fc %02X reg %5d (0x%04X): basura %s" % (slave, fc, reg, reg, rx.hex(" ")))
                        continue
                    if kind == "data":
                        v = val[0]
                        desc = "DATOS 0x%04X = %d (invertido %d)" % (v, v, swap(v))
                    elif kind == "exc":
                        desc = "EXCEPCIÓN 0x%02X (%s)" % (val, exc_text(val))
                    else:
                        desc = "CRC válido, formato raro (esclavo real %d)" % rx[0]
                    out("  *** %d bd esc %3d fc %02X reg %5d (0x%04X): %s | TX %s RX %s"
                        % (baud, slave, fc, reg, reg, desc, req.hex(" "), rx.hex(" ")))
                    hits.append((baud, slave, fc, reg, kind))
                    if not all_:
                        return hits
        if garbage:
            out("  -> %d respuestas sin CRC válido a %d bd: hay alguien hablando; prueba otra velocidad o A/B invertidos"
                % (garbage, baud))
    return hits


def scan_summary(hits):
    out("\n===== RESUMEN: %d respuestas con CRC válido" % len(hits))
    for h in hits:
        out("  %6d bd  esclavo %3d  fc %02X  reg %5d  %s" % h)
    if hits:
        b, s, f, _, _ = hits[0]
        out("\nSiguiente paso:\n  python scripts/probe_inverter.py dump --port <COM> %s--baud %d --slave %d --fc %d"
            % ("--bridge " if _args.bridge else "", b, s, f))
    else:
        out("Nada. Sigue la sección 'Si falla' de docs/inverters/SONDEO.md (dongle, cable, driver, --all, RS485).")


# Rangos a volcar. SRNE: 0x000A.. info/modelo/serie, 0x0100.. batería y FV, 0x0200.. red/salida/carga,
# 0xE000/0xE200 ajustes (solo se LEEN). PowMr: 4501.., 5001..
DUMP_RANGES = [(0x0000, 0x004F), (0x0100, 0x013F), (0x0200, 0x024F), (0xE000, 0xE04F), (0xE200, 0xE22F),
               (0xF000, 0xF04F), (4501, 4564), (5001, 5040)]


def cmd_dump(a):
    link = open_link(a)
    dump(link, a)
    info(link, a)


def dump(link, a):
    name = os.path.join(LOG_DIR, "dump-%s.csv" % dt.datetime.now().strftime("%y%m%d-%H%M%S"))
    found = 0
    with open(name, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["reg", "reg_hex", "hex", "u16", "s16", "swapped", "ascii"])
        for first, last in DUMP_RANGES:
            out("# rango 0x%04X..0x%04X (%d..%d)" % (first, last, first, last))
            silent = 0
            for reg in range(first, last + 1):
                kind, val, rx = read(link, a.slave, a.fc, reg)
                if kind == "data":
                    v = val[0]
                    row = [reg, "0x%04X" % reg, "0x%04X" % v, v, s16(v), swap(v), ascii2(v)]
                    w.writerow(row)
                    out("R %5d %s = %s  u16 %5d  s16 %6d  inv %5d  '%s'" % tuple(row))
                    found += 1
                    silent = 0
                elif kind == "exc":
                    silent = 0  # contesta: el registro no existe
                else:
                    silent += 1
                    if silent >= 15:
                        out("# 15 seguidos sin respuesta: salto el resto del rango")
                        break
    out("# %d registros con datos -> %s" % (found, os.path.abspath(name)))


def info(link, a):
    """Identidad según el mapa SRNE: versiones 0x0014-0x0017 (100 = v1.00) y n.º de serie 0x0035-0x0048 (byte bajo)."""
    vers = []
    for reg in range(0x0014, 0x0018):
        kind, val, _ = read(link, a.slave, a.fc, reg)
        vers.append("%.2f" % (val[0] / 100) if kind == "data" else "?")
    serial = ""
    for reg in range(0x0035, 0x0049):
        kind, val, _ = read(link, a.slave, a.fc, reg)
        if kind == "data" and 32 <= (val[0] & 0xFF) < 127:
            serial += chr(val[0] & 0xFF)
    out("# Versiones CPU1/CPU2/control/potencia: %s" % " / ".join(vers))
    out("# N.º de serie: '%s'%s" % (serial.strip(), "" if serial.strip() else "  (vacío: mapa SRNE no confirmado)"))
    return " / ".join(vers), serial.strip()


STATES = {0: "apagado", 1: "espera", 2: "inicialización", 3: "arranque suave", 4: "RED", 5: "INVERSOR (batería)",
          6: "inversor -> red", 7: "red -> inversor", 8: "activando batería", 9: "apagado por el usuario", 10: "FALLO"}

CHARGE = {0: "sin carga", 1: "carga rápida", 2: "tensión constante", 4: "flotación", 6: "activando litio"}

# Mapa SRNE coincidente en RAR/esphome-srne-inverter, ha-solarman srne_asf y GaryJS3/InverterMonitor; sin validar
# aún en este modelo: reg, nombre, escala, con signo, decodificador
WATCH = [
    (0x0100, "SOC batería %", 1, False, None),
    (0x0101, "Tensión batería V", 0.1, False, None),
    (0x0102, "Corriente batería A", 0.1, True, None),
    (0x0107, "Tensión FV V", 0.1, False, None),
    (0x0108, "Corriente FV A", 0.1, False, None),
    (0x0109, "Potencia FV W", 1, False, None),
    (0x010B, "Estado de carga", 1, False, CHARGE),
    (0x0204, "Código de fallo", 1, False, None),
    (0x0210, "Estado máquina", 1, False, STATES),
    (0x0213, "Tensión red V", 0.1, False, None),
    (0x0215, "Frecuencia red Hz", 0.01, False, None),
    (0x0216, "Tensión salida V", 0.1, False, None),
    (0x0218, "Frecuencia salida Hz", 0.01, False, None),
    (0x021B, "Carga W (¿o VA?)", 1, False, None),
    (0x021C, "Potencia carga VA", 1, False, None),
    (0x021F, "Carga % (¿o FP x0.01?)", 1, False, None),
]


def cmd_watch(a):
    link = open_link(a)
    regs = WATCH if not a.regs else [(int(r, 0), "reg", 1, False, None) for r in a.regs.split(",")]
    out("# Compara cada valor con la pantalla del inversor. Columnas: crudo | invertido | decodificado")
    while True:
        out("\n--- %s" % dt.datetime.now().strftime("%H:%M:%S"))
        for entry in regs:
            out(show(link, a, entry)[0])
        time.sleep(a.every)


def show(link, a, entry):
    """(línea para imprimir, valor decodificado o None) de un registro de WATCH."""
    reg, label, scale, signed, dec = entry
    kind, val, rx = read(link, a.slave, a.fc, reg)
    if kind != "data":
        return "  0x%04X %-22s %s" % (reg, label, "excepción 0x%02X" % val if kind == "exc" else "sin respuesta"), None
    v = val[0]
    n = s16(v) if signed else v
    shown = dec.get(n, "?") if dec else ("%g" % round(n * scale, 3))
    return "  0x%04X %-22s %5d | inv %5d | %s" % (reg, label, v, swap(v), shown), shown


# ---------------------------------------------------------------- visita guiada (todo en una orden)
def ask(prompt):
    out(prompt)
    ans = input("> ").strip()
    if _log:
        _log.write("> %s\n" % ans)
    return ans


def key_pressed():
    try:
        import msvcrt
    except ImportError:
        return True  # fuera de Windows: una sola lectura por prueba
    if msvcrt.kbhit():
        msvcrt.getwch()
        return True
    return False


def by_reg(*regs):
    return [e for e in WATCH if e[0] in regs]


# (título, qué hacer antes, registros a mirar, qué comparar con la pantalla)
TESTS = [
    ("Reposo", "Deja el inversor como está.",
     by_reg(0x0100, 0x0101, 0x0102, 0x0210, 0x0213, 0x0215, 0x0216, 0x0218, 0x021B, 0x0204),
     "tensión y SOC de batería, estado (red/batería), tensión de red y de salida"),
    ("Carga conocida", "Enciende una carga conocida (hervidor, secador) y apunta sus W nominales.",
     by_reg(0x021B, 0x021C, 0x021F, 0x0102, 0x0101, 0x0210),
     "W, VA y % de carga; corriente de batería y su signo"),
    ("Sol (si hay)", "Nada: solo si hay paneles y sol. Escribe 'saltar' si no.",
     by_reg(0x0107, 0x0108, 0x0109, 0x010B, 0x0102),
     "tensión, corriente y potencia FV; estado de carga"),
    ("Corte de red (SOLO con permiso del cliente)",
     "Baja el magnetotérmico de entrada de red, espera ~30 s y súbelo. Escribe 'saltar' si no hay permiso.",
     by_reg(0x0210, 0x0213, 0x0215, 0x0102, 0x021B),
     "el estado pasa a batería (5) y vuelve a red (4); la tensión de red baja a 0 y vuelve"),
]


def pick_port(a):
    from serial.tools import list_ports
    if a.port:
        return a.port
    before = {p.device for p in list_ports.comports()}
    ask("Conecta el cable de impresora: USB-B del inversor -> portátil (portátil SIN su cargador). Pulsa Enter.")
    time.sleep(2)
    ports = list(list_ports.comports())
    new = [p for p in ports if p.device not in before]
    for p in ports:
        out("  %-8s %-45s VID:PID=%s  %s" % (p.device, p.description,
                                            "%04X:%04X" % (p.vid, p.pid) if p.vid is not None else "?",
                                            "<- NUEVO" if p in new else ""))
    if len(new) == 1:
        out("# Puerto del inversor: %s (VID:PID anotado arriba)" % new[0].device)
        return new[0].device
    out("# No hay un único puerto nuevo. Si no aparece nada: otro cable/puerto USB o instala el driver CH340/CP210x"
        " (Administrador de dispositivos -> Id. de hardware). Anota el VID/PID que veas.")
    ans = ask("Escribe el puerto a usar (p. ej. COM9) o Enter para salir:")
    if not ans:
        raise SystemExit
    return ans.upper()


def guided_test(link, a, rows, n, title, todo, regs, compare):
    out("\n=========== PRUEBA %d/%d · %s" % (n, len(TESTS), title))
    if ask(todo + " Pulsa Enter cuando esté listo.").lower().startswith("saltar"):
        rows.append([title, "saltada", "", "", ""])
        return
    out("Leyendo cada 2 s. Compara con la pantalla: %s. Pulsa una tecla para parar (máx. 3 min)." % compare)
    t0, last = time.time(), []
    while True:
        out("--- %s" % dt.datetime.now().strftime("%H:%M:%S"))
        last = [show(link, a, e) for e in regs]
        for line, _ in last:
            out(line)
        for _ in range(20):
            if key_pressed():
                break
            time.sleep(0.1)
        else:
            if time.time() - t0 < 180:
                continue
        break
    screen = ask("¿Qué marca la PANTALLA? (texto libre: p. ej. 'bat 52.8V 85%, red 230V, carga 1450W')")
    ok = ask("¿Coinciden los valores leídos con la pantalla? [s = sí / n = no / p = en parte]").lower()[:1]
    rows.append([title, {"s": "sí", "n": "no", "p": "en parte"}.get(ok, ok),
                 screen, "; ".join("%s=%s" % (e[1], "-" if v is None else v) for e, (_, v) in zip(regs, last)), todo])


def cmd_visita(a):
    out("# Visita guiada: autoprueba -> puerto -> barrido -> identidad -> volcado -> pruebas con la pantalla.")
    out("# Todo queda en %s" % os.path.abspath(LOG_DIR))
    cmd_selftest(a)
    a.port = pick_port(a)
    link = open_link(a)

    out("\n=========== BARRIDO (1-5 min)")
    hits = scan(link, False)
    if not hits and ask("Nada respondió. ¿Barrido completo (unos 10 min)? [s/n]").lower().startswith("s"):
        hits = scan(link, True)
    scan_summary(hits)
    if not hits:
        out("# Sin protocolo. Sigue 'Si falla' en docs/inverters/SONDEO.md. Logs guardados.")
        return finish()
    good = [h for h in hits if h[4] in ("data", "exc")] or hits
    a.baud, a.slave, a.fc = good[0][0], good[0][1], good[0][2]
    link.set_baud(a.baud)
    out("# Protocolo: Modbus RTU %d bd 8N1, esclavo %d, función 0x%02X" % (a.baud, a.slave, a.fc))

    out("\n=========== IDENTIDAD")
    vers, serial = info(link, a)
    plate = ask("Escribe el n.º de serie de la PEGATINA del inversor (Enter si no lo ves):")

    out("\n=========== VOLCADO COMPLETO (5-10 min, no toques nada)")
    dump(link, a)

    rows = []
    for n, (title, todo, regs, compare) in enumerate(TESTS, 1):
        guided_test(link, a, rows, n, title, todo, regs, compare)

    with open(os.path.join(LOG_DIR, "validacion.csv"), "w", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f, delimiter=";")
        w.writerow(["protocolo", "%d bd 8N1, esclavo %d, fc 0x%02X" % (a.baud, a.slave, a.fc), "", "", ""])
        w.writerow(["identidad", "serie leído '%s'" % serial, "pegatina '%s'" % plate, "versiones %s" % vers, ""])
        w.writerow(["prueba", "coincide", "pantalla", "leído", "qué se hizo"])
        w.writerows(rows)
    out("\n=========== RESUMEN")
    out("Protocolo: Modbus RTU %d bd 8N1, esclavo %d, función 0x%02X" % (a.baud, a.slave, a.fc))
    out("N.º de serie leído '%s' / pegatina '%s'" % (serial, plate))
    for r in rows:
        out("  %-45s %s" % (r[0], r[1]))
    finish()


def finish():
    import shutil
    if _log:
        _log.flush()
    z = shutil.make_archive(LOG_DIR, "zip", LOG_DIR)
    out("\n# LISTO. Envía este archivo: %s" % z)


def cmd_sniff(a):
    link = open_link(a)
    out("# Escuchando a %d bd (Ctrl+C para parar). Las peticiones de otro maestro revelan esclavo y registros." % a.baud)
    while True:
        rx = link.listen(1000)
        if not rx:
            continue
        note = ""
        if len(rx) >= 8 and crc16(rx[:8]) == 0 and rx[1] in (3, 4):
            note = "  <- petición: esclavo %d fc %02X reg 0x%04X (%d) x%d" % (
                rx[0], rx[1], (rx[2] << 8) | rx[3], (rx[2] << 8) | rx[3], (rx[4] << 8) | rx[5])
        elif crc16(rx) == 0:
            note = "  <- trama con CRC válido"
        out("%s %s%s" % (dt.datetime.now().strftime("%H:%M:%S.%f")[:-3], rx.hex(" "), note))


def cmd_ports(_a):
    from serial.tools import list_ports
    for p in list_ports.comports():
        out("%-8s %s" % (p.device, p.description))


def cmd_selftest(_a):
    assert crc16(bytes([1, 3, 0, 0, 0, 1])) == 0x0A84
    assert build_read(1, 3, 0x0100) == bytes.fromhex("010301000001 85F6")
    for bad in (5, 6, 0x10):
        try:
            build_read(1, bad, 0)
            raise AssertionError("se construyó una escritura")
        except ValueError:
            pass
    assert parse_read(bytes.fromhex("05 03 02 03 00 49 74"), 5, 3, 1) == ("data", [0x0300])  # Sumry real
    assert parse_read(bytes.fromhex("05 03 82 E1 50"), 5, 3, 1) == ("exc", 0x82)
    assert parse_read(bytes.fromhex("05 84 81 C2 A1"), 5, 4, 1) == ("exc", 0x81)
    assert parse_read(bytes.fromhex("05 03 02 03 00 49 75"), 5, 3, 1)[0] == "bad"
    assert parse_read(b"", 1, 3, 1)[0] == "none"
    two = bytes.fromhex("01 03 04 00 64 01 0B")
    c = crc16(two)
    assert parse_read(two + bytes([c & 0xFF, c >> 8]), 1, 3, 2) == ("data", [100, 267])
    std = bytes.fromhex("01 83 02")
    c = crc16(std)
    assert parse_read(std + bytes([c & 0xFF, c >> 8]), 1, 3, 1) == ("exc", 2)
    assert swap(0x0300) == 3 and s16(0xFFFE) == -2 and ascii2(0x4153) == "AS"
    out("autoprueba OK")


def main():
    global _log, _args
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("cmd", choices=["visita", "ports", "selftest", "sniff", "scan", "info", "dump", "watch"])
    p.add_argument("--port")
    p.add_argument("--bridge", action="store_true", help="el puerto es un D1 Mini con tools_bridge")
    p.add_argument("--baud", type=int, default=9600)
    p.add_argument("--slave", type=int, default=1)
    p.add_argument("--fc", type=int, default=3, choices=[3, 4])
    p.add_argument("--all", action="store_true", help="scan: no parar en la primera respuesta")
    p.add_argument("--every", type=float, default=3, help="watch: segundos entre lecturas")
    p.add_argument("--regs", help="watch: lista propia, p. ej. 0x0100,0x0213,4502")
    _args = p.parse_args()
    global LOG_DIR
    if _args.cmd in ("scan", "visita"):
        _args.baud = None  # el barrido elige la velocidad
    if _args.cmd == "visita":  # todo en una carpeta propia, que al final se comprime para enviarla
        LOG_DIR = os.path.join(LOG_DIR, "visita-%s" % dt.datetime.now().strftime("%y%m%d-%H%M%S"))
    if _args.cmd not in ("ports", "selftest"):
        os.makedirs(LOG_DIR, exist_ok=True)
        _log = open(os.path.join(LOG_DIR, "probe-%s.log" % dt.datetime.now().strftime("%y%m%d-%H%M%S")), "w",
                    encoding="utf-8")
        out("# %s %s" % (dt.datetime.now().isoformat(timespec="seconds"), " ".join(sys.argv[1:])))
    try:
        {"visita": cmd_visita, "ports": cmd_ports, "selftest": cmd_selftest, "sniff": cmd_sniff, "scan": cmd_scan,
         "info": lambda a: info(open_link(a), a), "dump": cmd_dump, "watch": cmd_watch}[_args.cmd](_args)
    except KeyboardInterrupt:
        out("\n# parado")
        if _args.cmd == "visita":
            finish()
    except Exception as e:  # en campo: que el error quede en el log y el zip se genere igual
        out("\n# ERROR: %r" % e)
        if _args.cmd != "visita":
            raise
        finish()


_args = None
if __name__ == "__main__":
    main()
