#!/usr/bin/env python3
"""Lee el log del maestro ESP32-S3 por su USB (el micro-USB de la placa, su CH340) y lo guarda en logs/.

Pensado para la visita al inversor (docs/inverters/visita-2.md):
- Abre el puerto sin reiniciar la placa (DTR y RTS apagados) y nunca le envía nada.
- Pone la hora a cada línea y la guarda en logs/visita-AAMMDD-HHMMSS.log (logs/ no va a Git).
- Si el cable se suelta o la placa se reinicia por falta de corriente, espera y sigue en el mismo archivo.
- Escribe una nota y pulsa Enter (p. ej. "corté la red"): queda en el log con su hora, entre las líneas de la placa.
  Así se sabe qué se hizo en cada momento al revisar el log. Escribe  q  y Enter para terminar.
- Marca con !! los reinicios y los fallos (Backtrace, assert, FALLO…). Al final dice dónde quedó el archivo.

Uso:
    python tools/esp32_log.py                # busca la placa sola (CH340)
    python tools/esp32_log.py --port COM4
    python tools/esp32_log.py --listar       # puertos serie

Necesita pyserial (pip install pyserial).
"""

import argparse
import codecs
import os
import queue
import re
import sys
import threading
import time

try:
    import serial
    import serial.tools.list_ports
except ImportError:
    serial = None

RAIZ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CARPETA_LOGS = os.path.join(RAIZ, "logs")
BAUD = 115200

# Líneas que hay que ver sí o sí: reinicios, fallos y lo que pasa con el inversor
FALLO = re.compile(r"Backtrace|assert failed|Guru Meditation|panic|abort\(\)|Brownout|rst:0x(?!1 \()|reinicio: (?!encendido|reinicio pedido)"
                   r"|FALLO|MODO SEGURO|RECHAZAD|watchdog|WDT", re.I)
AVISO = re.compile(r"^# (USB|inversor sin datos|internet|telegram: conexion cerrada)|sin inversor|no responde", re.I)


def clasificar(linea: str) -> str:
    """'!!' fallo o reinicio, '! ' aviso, '  ' normal."""
    if FALLO.search(linea):
        return "!!"
    if AVISO.search(linea):
        return "! "
    return "  "


class Lineas:
    """Junta los bytes del puerto en líneas de texto (UTF-8 aunque un carácter llegue partido)."""

    def __init__(self):
        self.dec = codecs.getincrementaldecoder("utf-8")(errors="replace")
        self.resto = ""

    def alimentar(self, datos: bytes) -> list:
        self.resto += self.dec.decode(datos).replace("\r", "").replace("\x00", "")
        *lineas, self.resto = self.resto.split("\n")
        return lineas

    def vaciar(self) -> list:
        r, self.resto = self.resto, ""
        return [r] if r else []


def hora() -> str:
    t = time.time()
    return time.strftime("%H:%M:%S", time.localtime(t)) + f".{int(t * 1000) % 1000:03d}"


def buscar_puerto():
    """El CH340 de la placa (1A86:7523). None si no hay ninguno; lista si hay varios."""
    ch340 = [p for p in serial.tools.list_ports.comports() if p.vid == 0x1A86]
    if len(ch340) == 1:
        return ch340[0].device
    return [p.device for p in ch340] or None


def abrir(nombre: str):
    p = serial.Serial()
    p.port = nombre
    p.baudrate = BAUD
    p.timeout = 0.2
    p.dtr = False  # antes de abrir: así no se reinicia la placa
    p.rts = False
    p.open()
    return p


def leer_teclado(cola: queue.Queue):
    while True:
        try:
            cola.put(input())
        except (EOFError, KeyboardInterrupt):
            cola.put("q")
            return


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Log del maestro ESP32-S3 por USB, con hora y notas, a logs/.")
    ap.add_argument("--port", help="puerto de la placa (COM4…); sin él, busca el CH340")
    ap.add_argument("--nombre", default="visita", help="principio del nombre del archivo (visita)")
    ap.add_argument("--listar", action="store_true", help="lista los puertos serie y sale")
    a = ap.parse_args(argv)
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except AttributeError:
        pass
    if serial is None:
        print("Falta pyserial. Instálalo con:  pip install pyserial")
        return 2
    if a.listar:
        for p in serial.tools.list_ports.comports():
            vid = f"{p.vid:04X}:{p.pid:04X}" if p.vid else "?"
            print(f"{p.device:8} {vid:10} {p.description}")
        return 0

    puerto = a.port or buscar_puerto()
    if isinstance(puerto, list):
        print(f"Hay varios CH340 ({', '.join(puerto)}). Elige la placa con --port. Si el cable del inversor está "
              "enchufado a la PC, quítalo: va a la placa, no a la PC.")
        return 2
    if not puerto:
        print("No encuentro la placa (CH340). Enchufa su micro-USB a la PC y vuelve a probar, o usa --port COMx "
              "(python tools/esp32_log.py --listar).")
        return 2

    os.makedirs(CARPETA_LOGS, exist_ok=True)
    ruta = os.path.join(CARPETA_LOGS, time.strftime(f"{a.nombre}-%y%m%d-%H%M%S.log"))
    f = open(ruta, "a", encoding="utf-8", buffering=1)
    cont = dict(lineas=0, fallos=0, avisos=0, notas=0, cortes=0)

    def escribir(marca: str, texto: str, pantalla: bool = True):
        linea = f"{hora()} {marca} {texto}"
        f.write(linea + "\n")
        if pantalla:
            print(linea, flush=True)

    teclado = queue.Queue()
    threading.Thread(target=leer_teclado, args=(teclado,), daemon=True).start()
    escribir("##", f"esp32_log en {puerto} a {BAUD} bd -> {ruta}")
    print("Escribe una nota y pulsa Enter para dejarla en el log (p. ej. «corté la red»). q + Enter para terminar.\n")

    p, lineas, perdido = None, Lineas(), False
    try:
        while True:
            while not teclado.empty():
                nota = teclado.get().strip()
                if nota.lower() in ("q", "salir", "quit"):
                    raise KeyboardInterrupt
                if nota:
                    cont["notas"] += 1
                    escribir("##", "NOTA: " + nota)
            if p is None:
                try:
                    p = abrir(puerto)
                    if perdido:
                        escribir("##", f"puerto {puerto} de vuelta")
                    perdido = False
                except Exception as e:
                    if not perdido:
                        cont["cortes"] += 1
                        escribir("!!", f"no se puede abrir {puerto}: {e}. Reintento cada segundo (¿cable suelto?)")
                        perdido = True
                    time.sleep(1)
                    continue
            try:
                datos = p.read(p.in_waiting or 1)
            except Exception as e:  # cable quitado, puerto perdido…
                for resto in lineas.vaciar():
                    escribir(clasificar(resto), resto)
                cont["cortes"] += 1
                escribir("!!", f"se perdió el puerto: {e}. Esperando a que vuelva…")
                perdido = True
                try:
                    p.close()
                except Exception:
                    pass
                p = None
                continue
            for linea in lineas.alimentar(datos):
                marca = clasificar(linea)
                cont["lineas"] += 1
                cont["fallos"] += marca == "!!"
                cont["avisos"] += marca == "! "
                escribir(marca, linea)
    except KeyboardInterrupt:
        pass
    finally:
        for resto in lineas.vaciar():
            escribir(clasificar(resto), resto)
        if p is not None:
            p.close()
        escribir("##", f"fin: {cont['lineas']} líneas, {cont['fallos']} con !!, {cont['avisos']} avisos, "
                       f"{cont['notas']} notas, {cont['cortes']} cortes del puerto")
        f.close()
        print(f"\nLog guardado en:\n  {ruta}\nEnvíaselo a Claude (o déjalo ahí: lo lee de la carpeta logs/).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
