"""Servidor que imita la API del maestro para probar la web en el PC, sin placa.

    python scripts/mock_api.py [puerto]      -> http://localhost:8765

Sirve src/app/web_ui.html y respuestas de ejemplo (24 h de historial simulado). Contraseña de la sesión: "prueba". Las escrituras solo validan lo
básico y responden como el firmware; la validación completa la hace ConfigCodec en el maestro.
"""
import json
import re
import math
import pathlib
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qs, urlparse

ROOT = pathlib.Path(__file__).resolve().parent.parent
CONFIG = json.loads((ROOT / "data/config.json").read_text(encoding="utf-8"))
FORCED = {}
SAVES = []  # escrituras de config/net con su ?restart, para comprobar «Guardar todo» (GET /api/_saves)
# Relés que "se oyen" cerca (GET /api/nearby): uno de fábrica sin contraseña y otro con otra contraseña.
NEARBY = [{"host": "smartrele-cc0005", "name": "smartrele-cc0005", "fw": "1.4.1", "lock": "open"},
          {"host": "smartrele-dd0006", "name": "Patio", "fw": "1.4.1", "lock": "other"}]
NET = {"ssid": "@casa", "wifiPass": "x" * 8, "tgToken": "1:x", "tgChats": "123456789", "relayPass": ""}
# La misma contraseña que el maestro (LP_ADMIN_PASS de include/secrets.h); "prueba" si no hay secrets.h.
_sec = ROOT / "include/secrets.h"
_m = re.search(r'#define\s+LP_ADMIN_PASS\s+"([^"]*)"', _sec.read_text(encoding="utf-8")) if _sec.exists() else None
PASSWORD, TOKEN = (_m and _m.group(1)) or "prueba", "0123456789abcdef0123456789abcdef"


def GRID():  # alterna cada 15 s: con red cargando / en batería descargando
    return int(time.time()) // 15 % 2 == 0


def status():
    rel = []
    for i, r in enumerate(CONFIG["relays"]):
        if i in FORCED:
            a, reason, rule = {"action": FORCED[i]}, "forzado por el usuario", None
        elif GRID():
            a, reason, rule = {"action": "on"}, "regla", 1
        elif int(time.time()) // 30 % 2:  # sin red: alterna entre la espera inicial y la rutina en curso
            a, reason, rule = {"action": "off", "next": {"rule": 4, "action": "cycle", "onS": 3600, "offS": 10800,
                                                       "in": 7800 - int(time.time()) % 60}}, "regla", 5
        else:
            a, reason, rule = {"action": "cycle", "onS": 3600, "offS": 10800,
                               "phase": {"on": True, "left": 1500 - int(time.time()) % 60}}, "regla", 4
        energized = a["action"] != "off" and a.get("phase", {}).get("on", True)
        link = {"link": "ESP-NOW", "fw": "1.4.0"} if i == 0 else {"link": "Wi-Fi"}  # uno ya actualizado, otro no
        rel.append(dict(name=r["name"], reason=reason, rule=rule, manual=False, reachable=True,
                        energized=energized, **a, **link))
    grid = GRID()
    return {"version": "0.2.0-sim", "uptime": 120, "time": int(time.time()), "dryRun": CONFIG.get("dryRun", True), "solar": CONFIG.get("solar", False),
            "inverterOk": True, "batteryCritical": False, "reads": 720, "fails": 0, "heap": 24000,
            "inverter": {"mode": "BYPASS" if grid else "BATERIA", "grid": grid, "gridV": 124 if grid else 0, "pvW": None,
                         "loadW": 87, "loadVA": 143, "batV": 27.6 if grid else 26.4, "batA": 18 if grid else -5, "outV": 120.0, "tempC": 35, "alarms": 0, "fault": 0},
            "soc": {"combined": 43.6, "voltage": 40, "inverter": 100}, "relays": rel}


def history(last):
    now = int(time.time()) // 60 * 60
    lines = ["t,sin_hora,fv_w,carga_w,bat_v,bat_a,red_v,soc,red,bateria,alarma,sin_inversor,reles,red_hz"]
    # Las primeras muestras, sin hora (segundos desde el arranque), como tras un reinicio sin Internet.
    for k in range(5):
        lines.append(f"{60 * k},1,0,80,26.30,-4.0,0.0,60.0,0,1,0,0,1,0.0")
    soc = 60.0
    for k in range(min(last, 1440), 0, -1):
        t = now - k * 60
        h = (t % 86400) / 3600
        grid = not (8 <= h < 12 or 20 <= h < 23)  # dos apagones al día
        load = 90 + 60 * math.sin(h / 3) + (300 if 18 <= h < 22 else 0)
        pv = max(0, 900 * math.sin((h - 6) / 12 * math.pi)) if 6 <= h < 18 else 0
        soc = min(100, soc + 0.08) if grid else max(10, soc - 0.06)
        v, hz = (122 + 3 * math.sin(k / 37), 60 + 0.2 * math.sin(k / 23)) if grid else (0, 0)
        cut = 8 if 8 <= h < 12 else 20
        relay = 1 if grid else int((h - cut) % 4 >= 3)
        lines.append(f"{t},0,{pv:.0f},{load:.0f},26.30,-4.0,{v:.1f},{soc:.1f},{int(grid)},{int(not grid)},0,0,{relay},{hz:.1f}")
    return "\n".join(lines) + "\n"


def events(last):
    # Como en la placa: el arranque se apunta "sin hora" (segundos desde el arranque) y el resto con hora real.
    now = int(time.time())
    day = now - now % 86400
    rows = ["t,sin_hora,evento,rele,motivo,regla,accion,on_min,off_min,valor"]
    for h0, h1 in ((8, 12), (20, 23)):
        for base in (day - 86400, day):
            a, b = base + h0 * 3600, base + h1 * 3600
            if a > now:
                continue
            rows += [f"{a},0,se fue la red,0,,0,off,0,0,0", f"{a + 30},0,cambio de rele,0,regla,5,off,0,0,0"]
            if a + 3 * 3600 < min(b, now):
                rows.append(f"{a + 3 * 3600},0,cambio de rele,0,regla,4,cycle,60,180,0")
            if b <= now:
                rows += [f"{b},0,volvio la red,0,,0,off,0,0,0", f"{b + 30},0,cambio de rele,0,regla,1,on,0,0,0"]
    rows.sort(key=lambda l: int(l.split(",")[0]) if not l.startswith("t") else 0)
    rows += ["3,1,arranque,0,,0,off,0,0,1", "33,1,cambio de rele,0,regla,1,on,0,0,0"]
    return "\n".join(rows[:1] + rows[1:][-last:]) + "\n"


class Handler(BaseHTTPRequestHandler):
    def send(self, code, body, ctype="application/json"):
        data = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def reply(self, code, msg):
        self.send(code, json.dumps({"ok": code == 200, "msg": msg}))

    def logged_in(self):
        return f"lp={TOKEN}" in (self.headers.get("Cookie") or "")

    def deny(self):
        self.send(401, json.dumps({"ok": False, "login": True, "msg": "inicia sesion"}))

    def do_GET(self):
        u = urlparse(self.path)
        if u.path != "/" and not self.logged_in():
            return self.deny()
        last = int(parse_qs(u.query).get("last", ["1440"])[0])
        if u.path == "/":
            self.send(200, (ROOT / "src/app/web_ui.html").read_text(encoding="utf-8"), "text/html")
        elif u.path == "/api/status":
            self.send(200, json.dumps(status()))
        elif u.path == "/api/_saves":
            self.send(200, json.dumps(SAVES))
        elif u.path == "/api/config":
            self.send(200, json.dumps(CONFIG))
        elif u.path == "/api/net":
            self.send(200, json.dumps({"ssid": NET["ssid"], "wifiPass": bool(NET["wifiPass"]), "tgToken": bool(NET["tgToken"]),
                                       "tgChats": NET["tgChats"], "relayPass": bool(NET["relayPass"]), "ap": "LoadPilot-da6de3"}))
        elif u.path == "/api/nearby":
            self.send(200, json.dumps(NEARBY))
        elif u.path == "/api/history":
            self.send(200, history(last), "text/csv")
        elif u.path == "/api/events":
            self.send(200, events(last), "text/csv")
        elif u.path == "/log":
            self.send(200, "# registro simulado\n", "text/plain")
        else:
            self.send(404, "no encontrado", "text/plain")

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        path = urlparse(self.path).path
        if path == "/update":  # multipart con el .bin: como el firmware, exige la marca de LoadPilot para la placa
            if not self.logged_in():
                return self.deny()
            if b"LOADPILOT-FW:d1mini:" not in raw:
                return self.reply(400, "No se instaló: no es un firmware de LoadPilot para esta placa. Sigue el firmware actual.")
            return self.reply(200, "Instalado. El maestro se reinicia")
        body = json.loads(raw or b"{}")
        if path == "/api/login":
            if body.get("pass") != PASSWORD:
                return self.send(401, json.dumps({"ok": False, "login": True, "msg": "contraseña incorrecta"}))
            data = json.dumps({"ok": True, "msg": "sesion iniciada"}).encode("utf-8")
            self.send_response(200)
            self.send_header("Set-Cookie", f"lp={TOKEN}; Path=/; HttpOnly; SameSite=Strict")
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if not self.logged_in():
            return self.deny()
        if path in ("/api/config", "/api/net"):
            SAVES.append(self.path)
        if path == "/api/config":
            if body.get("schema") != 1:
                return self.reply(400, "configuracion: version de esquema no soportada")
            for r in body.get("relays", []):
                if not r.get("name") or not r.get("host"):
                    return self.reply(400, "rele: falta el nombre o la direccion")
            CONFIG.clear()
            CONFIG.update(body)
            return self.reply(200, "guardada; el maestro se reinicia para aplicarla")
        if path == "/api/net":  # el firmware valida todo (NetSettings); aquí solo lo básico
            if "wifiPass" in body and 0 < len(body["wifiPass"]) < 8:
                return self.reply(400, "la contraseña de la Wi-Fi necesita 8 caracteres o más")
            NET.update({k: v for k, v in body.items() if k in NET})
            return self.reply(200, "guardado; el maestro se reinicia para conectarse")
        if path == "/api/force":
            if body.get("action") == "release":
                FORCED.pop(body.get("relay"), None)
                return self.reply(200, "vuelve a sus reglas")
            FORCED[body.get("relay")] = body.get("action")
            return self.reply(200, "forzado (modo observacion: no se ordena al rele)")
        if path == "/api/time":
            return self.reply(200, "ya hay hora por internet")
        self.reply(404, "no encontrado")

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    print(f"API simulada en http://localhost:{port}")
    HTTPServer(("127.0.0.1", port), Handler).serve_forever()
