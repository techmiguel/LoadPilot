#!/usr/bin/env python3
"""Sonda Modbus RTU de SOLO LECTURA para identificar el protocolo de un inversor nuevo (docs/inverters/SONDEO.md).

Transportes:
  --port COM5            puerto serie directo: adaptador USB-RS485 o el USB-B del inversor
  --port COM5 --bridge   D1 Mini con el firmware tools_bridge + módulo RS485

Órdenes:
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
    link = open_link(a)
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
                    if not a.all:
                        return scan_summary(hits)
        if garbage:
            out("  -> %d respuestas sin CRC válido a %d bd: hay alguien hablando; prueba otra velocidad o A/B invertidos"
                % (garbage, baud))
    return scan_summary(hits)


def scan_summary(hits):
    out("\n===== RESUMEN: %d respuestas con CRC válido" % len(hits))
    for h in hits:
        out("  %6d bd  esclavo %3d  fc %02X  reg %5d  %s" % h)
    if hits:
        b, s, f, _, _ = hits[0]
        out("\nSiguiente paso:\n  python scripts/probe_inverter.py dump --port <COM> %s--baud %d --slave %d --fc %d"
            % ("--bridge " if _args.bridge else "", b, s, f))
    else:
        out("Nada. Revisa: puerto (WIFI, no BMS), A/B invertidos, GND común, DE/RE en D5, dongle Wi-Fi desconectado.")


# Rangos a volcar. SRNE: 0x000A.. info/modelo/serie, 0x0100.. batería y FV, 0x0200.. red/salida/carga,
# 0xE000/0xE200 ajustes (solo se LEEN). PowMr: 4501.., 5001..
DUMP_RANGES = [(0x0000, 0x004F), (0x0100, 0x013F), (0x0200, 0x024F), (0xE000, 0xE04F), (0xE200, 0xE22F),
               (0xF000, 0xF04F), (4501, 4564), (5001, 5040)]


def cmd_dump(a):
    link = open_link(a)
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
    info(link, a)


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
        for reg, label, scale, signed, dec in regs:
            kind, val, rx = read(link, a.slave, a.fc, reg)
            if kind != "data":
                out("  0x%04X %-22s %s" % (reg, label, "excepción 0x%02X" % val if kind == "exc" else "sin respuesta"))
                continue
            v = val[0]
            n = s16(v) if signed else v
            shown = dec.get(n, "?") if dec else ("%g" % round(n * scale, 3))
            out("  0x%04X %-22s %5d | inv %5d | %s" % (reg, label, v, swap(v), shown))
        time.sleep(a.every)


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
    p.add_argument("cmd", choices=["ports", "selftest", "sniff", "scan", "info", "dump", "watch"])
    p.add_argument("--port")
    p.add_argument("--bridge", action="store_true", help="el puerto es un D1 Mini con tools_bridge")
    p.add_argument("--baud", type=int, default=9600)
    p.add_argument("--slave", type=int, default=1)
    p.add_argument("--fc", type=int, default=3, choices=[3, 4])
    p.add_argument("--all", action="store_true", help="scan: no parar en la primera respuesta")
    p.add_argument("--every", type=float, default=3, help="watch: segundos entre lecturas")
    p.add_argument("--regs", help="watch: lista propia, p. ej. 0x0100,0x0213,4502")
    _args = p.parse_args()
    if _args.cmd == "scan":
        _args.baud = None  # el barrido elige la velocidad
    if _args.cmd not in ("ports", "selftest"):
        os.makedirs(LOG_DIR, exist_ok=True)
        _log = open(os.path.join(LOG_DIR, "probe-%s.log" % dt.datetime.now().strftime("%y%m%d-%H%M%S")), "w",
                    encoding="utf-8")
        out("# %s %s" % (dt.datetime.now().isoformat(timespec="seconds"), " ".join(sys.argv[1:])))
    try:
        {"ports": cmd_ports, "selftest": cmd_selftest, "sniff": cmd_sniff, "scan": cmd_scan,
         "info": lambda a: info(open_link(a), a), "dump": cmd_dump, "watch": cmd_watch}[_args.cmd](_args)
    except KeyboardInterrupt:
        out("\n# parado")


_args = None
if __name__ == "__main__":
    main()
