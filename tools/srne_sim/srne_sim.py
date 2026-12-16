#!/usr/bin/env python3
"""Simulador del inversor SRNE SPI-10K-UP para probar LoadPilot en casa.

Hace de inversor en la PC: contesta por Modbus RTU como el equipo real del cliente (visita del 27/11/2026),
con sus rarezas, y deja cambiar los valores desde una ventana.

- Banco de registros cargado del volcado real (spi_10k_up_dump.csv): identidad, n.º de serie, versiones y
  ajustes E0xx/E2xx son los del equipo.
- Esclavo Modbus: solo 0x03/0x04, solo contesta al esclavo 255 y responde con la dirección 0x02.
  Registro inexistente → excepción 02. Cualquier escritura → excepción 01 y aviso en rojo
  (LoadPilot nunca escribe en el inversor).
- El cable es compartido: por el mismo puerto llegan las peticiones Modbus del ESP32 y su log de texto.
  El separador saca las peticiones válidas (dirección, función, CRC) y el resto es log del ESP32.

Uso:
    python srne_sim.py                                   # ventana
    python srne_sim.py --headless --port COM5 --scenario apagon

Solo necesita Python 3 + tkinter + pyserial (pip install pyserial).
"""

import argparse
import codecs
import csv
import json
import math
import os
import queue
import random
import sys
import threading
import time
import unicodedata
from dataclasses import asdict, dataclass, fields

try:
    import serial
    import serial.tools.list_ports
except ImportError:  # el motor y las pruebas funcionan sin pyserial
    serial = None

AQUI = os.path.dirname(os.path.abspath(__file__))
VOLCADO_CSV = os.path.join(AQUI, "spi_10k_up_dump.csv")
VERSION = "1.1"

BAUD_INVERSOR = 9600  # el inversor real habla a 9600 8N1
BITS_POR_BYTE = 10    # 1 de arranque + 8 + 1 de parada

# ---------------------------------------------------------------------------------------------------------------
# CRC y utilidades
# ---------------------------------------------------------------------------------------------------------------


def crc16(datos: bytes) -> int:
    """CRC-16/MODBUS (polinomio 0xA001, inicio 0xFFFF)."""
    crc = 0xFFFF
    for b in datos:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def con_crc(datos: bytes) -> bytes:
    """Añade el CRC al final (byte bajo primero, como manda Modbus)."""
    c = crc16(datos)
    return bytes(datos) + bytes((c & 0xFF, c >> 8))


def crc_ok(trama: bytes) -> bool:
    return len(trama) >= 4 and crc16(trama[:-2]) == (trama[-2] | (trama[-1] << 8))


def hexa(datos: bytes) -> str:
    return " ".join(f"{b:02x}" for b in datos)


def a_u16(valor: float) -> int:
    """Valor entero (con signo o sin él) → registro de 16 bits."""
    v = int(round(valor))
    v = max(-32768, min(65535, v))
    return v & 0xFFFF


def s16(raw: int) -> int:
    return raw - 0x10000 if raw & 0x8000 else raw


def tiempo_trama_s(n_bytes: int, baud: int = BAUD_INVERSOR) -> float:
    return n_bytes * BITS_POR_BYTE / baud


def espera_respuesta_s(n_peticion: int, n_respuesta: int, baud_enlace: int, retraso_ms: float = 0) -> float:
    """Cuánto esperar, desde que llegó la petición, para que la respuesta termine de llegar cuando terminaría
    con el inversor real a 9600 bd (aunque el enlace con el ESP32 vaya más rápido).

    A 9600 bd: petición + silencio de 3,5 caracteres + respuesta. Por el enlace la petición ya tardó lo suyo y
    la respuesta tardará lo suyo; se espera la diferencia.
    """
    real = tiempo_trama_s(n_peticion) + 3.5 * tiempo_trama_s(1) + tiempo_trama_s(n_respuesta)
    enlace = tiempo_trama_s(n_peticion, baud_enlace) + tiempo_trama_s(n_respuesta, baud_enlace)
    return max(0.0, real - enlace) + max(0.0, retraso_ms) / 1000.0


def normalizar(nombre: str) -> str:
    """'Día soleado' → 'dia_soleado'."""
    s = unicodedata.normalize("NFKD", nombre).encode("ascii", "ignore").decode()
    return s.strip().lower().replace(" ", "_").replace("-", "_")


# ---------------------------------------------------------------------------------------------------------------
# Registros
# ---------------------------------------------------------------------------------------------------------------

R_SOC = 0x0100
R_VBAT = 0x0101
R_IBAT = 0x0102
R_PV_V = 0x0107
R_PV_A = 0x0108
R_PV_W = 0x0109
R_EST_CARGA = 0x010B
R_FALLO = 0x0204
R_ESTADO = 0x0210
R_RED_V = 0x0213
R_RED_HZ = 0x0215
R_SAL_V = 0x0216
R_SAL_HZ = 0x0218
R_CARGA_W = 0x021B
R_CARGA_VA = 0x021C
R_CARGA_PCT = 0x021F
R_TEMP1 = 0x0220
R_TEMP2 = 0x0221
R_TEMP3 = 0x0222

# (registro, nombre, escala, unidad, con signo). Son los que el simulador calcula a partir de los mandos.
REGS_VIVOS = [
    (R_SOC, "SOC", 1, "%", False),
    (R_VBAT, "V batería", 0.1, "V", False),
    (R_IBAT, "I batería (+carga)", 0.1, "A", True),
    (R_PV_V, "FV tensión", 0.1, "V", False),
    (R_PV_A, "FV corriente", 0.1, "A", False),
    (R_PV_W, "FV potencia", 1, "W", False),
    (R_EST_CARGA, "Estado de carga", 1, "", False),
    (R_FALLO, "Código de fallo", 1, "", False),
    (R_ESTADO, "Estado 0x0210", 1, "", False),
    (R_RED_V, "Red tensión", 0.1, "V", False),
    (R_RED_HZ, "Red frecuencia", 0.01, "Hz", False),
    (R_SAL_V, "Salida tensión", 0.1, "V", False),
    (R_SAL_HZ, "Salida frecuencia", 0.01, "Hz", False),
    (R_CARGA_W, "Consumo", 1, "W", False),
    (R_CARGA_VA, "Consumo aparente", 1, "VA", False),
    (R_CARGA_PCT, "Consumo (% nominal)", 1, "%", False),
    (R_TEMP1, "Temperatura 1", 0.1, "°C", True),
    (R_TEMP2, "Temperatura 2", 0.1, "°C", True),
    (R_TEMP3, "Temperatura 3", 0.1, "°C", True),
]
INFO_REG = {r[0]: r for r in REGS_VIVOS}

ESTADOS_0210 = {
    0: "retardo de encendido", 1: "en espera", 2: "inicializando", 3: "arranque suave", 4: "con red",
    5: "inversor (batería)", 6: "inversor → red", 7: "red → inversor", 8: "activando batería",
    9: "apagado por el usuario", 10: "fallo",
}
ESTADOS_CARGA = {0: "sin carga", 1: "rápida", 2: "tensión constante", 4: "flotación", 6: "activar litio"}

# Códigos de fallo del manual del SPI-10K-UP (cap. 7.1). Que 0x0204 lleve este número está sin validar.
FALLOS = {
    0: "Normal",
    1: "BatVoltLow · batería baja (aviso)",
    2: "BatOverCurrSw · sobrecorriente de batería",
    3: "BatOpen · batería desconectada",
    4: "BatLowEod · batería agotada, corta la salida",
    5: "BatOverCurrHw · sobrecorriente de batería (hw)",
    6: "BatOverVolt · sobretensión de batería",
    7: "BusOverVoltHw · sobretensión del bus (hw)",
    8: "BusOverVoltSw · sobretensión del bus",
    9: "PvVoltHigh · sobretensión FV",
    10: "PvBoostOCSw · sobrecorriente del elevador FV",
    11: "PvBoostOCHw · sobrecorriente del elevador FV (hw)",
    12: "SpiCommErr · error de comunicación interna",
    13: "OverloadBypass · sobrecarga con red",
    14: "OverloadInverter · sobrecarga del inversor",
    15: "AcOverCurrHw · sobrecorriente de salida",
    16: "AuxDSpReqOffPWM",
    17: "InvShort · cortocircuito en la salida",
    18: "Bussoftfailed · fallo de arranque suave del bus",
    19: "OverTemperMppt · temperatura FV alta",
    20: "OverTemperInv · temperatura del inversor alta",
    21: "FanFail · fallo del ventilador",
    22: "EEPROM · fallo de memoria",
    23: "ModelNumErr · modelo mal configurado",
    24: "Busdiff · desequilibrio del bus",
    25: "BusShort · cortocircuito del bus",
    26: "Rlyshort · relé de salida pegado",
    28: "LinePhaseErr · fase de red errónea",
    29: "BusVoltLow · bus bajo",
    30: "BatCapacityLow1 · batería < 10 % (BMS)",
    31: "BatCapacityLow2 · batería < 5 % (BMS)",
    32: "BatCapacityLowStop · batería vacía, apaga (BMS)",
    58: "BMSComErr · sin comunicación con el BMS",
}

# Potencia nominal de una fase (L-N, 120 V). Deducido del volcado: 2563 VA ↔ 51 %.
VA_NOMINAL = 5000
FACTOR_POTENCIA = 0.94   # 2412 W / 2563 VA en el volcado
R_INTERNA_OHM = 0.005    # caída en la batería por la corriente (para que la tensión se mueva un poco)

# Curva 16S LiFePO4 en reposo: SOC % → V por celda (×16 = banco de 48 V). 99 % → 54,2 V como en el volcado.
CURVA_LFP = [
    (0, 2.80), (5, 3.00), (10, 3.15), (20, 3.22), (30, 3.26), (40, 3.28), (50, 3.30), (60, 3.31),
    (70, 3.32), (80, 3.33), (90, 3.35), (95, 3.37), (99, 3.3875), (100, 3.40),
]
CELDAS = 16


def tension_lfp(soc: float) -> float:
    """Tensión en reposo del banco de 48 V (16 celdas LiFePO4) para un SOC."""
    soc = max(0.0, min(100.0, soc))
    for (s0, v0), (s1, v1) in zip(CURVA_LFP, CURVA_LFP[1:]):
        if soc <= s1:
            return CELDAS * (v0 + (v1 - v0) * (soc - s0) / (s1 - s0))
    return CELDAS * CURVA_LFP[-1][1]


def cargar_volcado(ruta: str = VOLCADO_CSV) -> dict:
    """Lee el volcado real (columnas reg,reg_hex,hex,u16,s16,swapped,ascii) → {registro: valor u16}."""
    banco = {}
    with open(ruta, newline="", encoding="utf-8") as f:
        for fila in csv.DictReader(f):
            banco[int(fila["reg"])] = int(fila["u16"]) & 0xFFFF
    return banco


def texto_valor(reg: int, raw: int) -> str:
    """Valor de un registro en unidades físicas, para mostrar."""
    info = INFO_REG.get(reg)
    if info is None:
        return f"{raw}"
    _, _, escala, unidad, con_signo = info
    v = s16(raw) if con_signo else raw
    if reg == R_ESTADO:
        return f"{v} ({ESTADOS_0210.get(v, '?')})"
    if reg == R_EST_CARGA:
        return f"{v} ({ESTADOS_CARGA.get(v, '?')})"
    if reg == R_FALLO:
        return f"{v} ({FALLOS.get(v, '?').split(' · ')[0]})"
    if escala == 1:
        return f"{v} {unidad}".strip()
    dec = 1 if escala == 0.1 else 2
    return f"{v * escala:.{dec}f} {unidad}".strip()


# ---------------------------------------------------------------------------------------------------------------
# Modelo físico del inversor
# ---------------------------------------------------------------------------------------------------------------


@dataclass
class Mandos:
    """Lo que se mueve desde la ventana. Valores por defecto = los del volcado real."""
    red: bool = True
    soc: float = 99.0
    pv_w: float = 2067
    carga_w: float = 2412
    temp_c: float = 45.4
    vbat_auto: bool = True
    vbat_manual: float = 54.2
    estado: str = "auto_real"      # "auto_real" (red=2) | "auto_srne" (red=4) | "0".."10" fijo
    fallo: int = 0
    fisica: bool = False
    velocidad: int = 1             # 1 = tiempo real, 60 = un minuto por segundo
    capacidad_kwh: float = 10.24   # 48 V × 200 Ah
    cargador_red_w: float = 1000   # lo que carga la red si hay red y la batería no está llena
    carga_max_w: float = 5000
    invertir_signo_ibat: bool = False  # el signo de 0x0102 está sin validar
    # Fijos (del volcado; no tienen mando)
    pv_v: float = 368.9
    red_v: float = 121.3
    red_hz: float = 59.51
    sal_v: float = 120.8
    sal_hz: float = 59.50


ESCENARIOS = {
    "dia_soleado": ("Día soleado", dict(red=True, pv_w=6500, carga_w=1500, temp_c=42, fallo=0)),
    "nublado": ("Nublado", dict(red=True, pv_w=700, carga_w=1500, temp_c=35, fallo=0)),
    "noche": ("Noche", dict(red=True, pv_w=0, carga_w=1200, temp_c=30, fallo=0)),
    "apagon": ("Apagón", dict(red=False, fallo=0)),
    "bateria_baja": ("Batería baja", dict(red=False, soc=12, pv_w=0, carga_w=1500, fallo=0)),
    "fallo": ("Fallo", dict(fallo=20, temp_c=88)),
    "sobrecarga": ("Sobrecarga", dict(carga_w=6500, fallo=0)),
}


def mandos_desde_banco(banco: dict) -> Mandos:
    """Mandos iniciales leídos del volcado, para que el banco recién cargado sea igual que el real."""
    m = Mandos()
    g = banco.get
    m.soc = float(g(R_SOC, 99))
    m.vbat_manual = g(R_VBAT, 542) / 10
    m.pv_w = float(g(R_PV_W, 0))
    if g(R_PV_V, 0) > 0:
        m.pv_v = g(R_PV_V) / 10
    m.carga_w = float(g(R_CARGA_W, 0))
    m.temp_c = s16(g(R_TEMP1, 400)) / 10
    m.fallo = g(R_FALLO, 0)
    if g(R_RED_V, 0) > 800:
        m.red_v = g(R_RED_V) / 10
        m.red_hz = g(R_RED_HZ, 6000) / 100
    if g(R_SAL_V, 0) > 800:
        m.sal_v = g(R_SAL_V) / 10
        m.sal_hz = g(R_SAL_HZ, 6000) / 100
    return m


class Inversor:
    """Banco de registros + mandos. Los registros vivos se recalculan con actualizar()."""

    def __init__(self, banco: dict = None):
        self.banco = dict(banco if banco is not None else cargar_volcado())
        self.banco_original = dict(self.banco)
        self.lock = threading.RLock()
        self.m = mandos_desde_banco(self.banco)
        t1 = s16(self.banco.get(R_TEMP1, 0))
        self.desfase_temp = (s16(self.banco.get(R_TEMP2, t1)) - t1, s16(self.banco.get(R_TEMP3, t1)) - t1)
        self.calc = {}
        self.actualizar()

    # -- cálculo ---------------------------------------------------------------------------------------------
    def potencia_bateria_w(self) -> float:
        """W hacia la batería: + carga, − descarga."""
        m = self.m
        if m.red:
            # Con red, el consumo lo cubre la red; la batería recibe el sobrante FV y el cargador de red.
            p = max(0.0, m.pv_w - m.carga_w) + max(0.0, m.cargador_red_w)
        else:
            p = m.pv_w - m.carga_w
        if m.soc >= 100 and p > 0:
            p = 0.0
        if m.soc <= 0 and p < 0:
            p = 0.0
        if p > 0 and m.soc > 90:  # fase de tensión constante: la corriente baja al acercarse al 100 %
            p = min(p, m.carga_max_w * (100 - m.soc) / 10)
        return max(-m.carga_max_w * 2, min(m.carga_max_w, p))

    def calcular(self) -> dict:
        m = self.m
        p_bat = self.potencia_bateria_w()
        ocv = tension_lfp(m.soc)
        i_bat = p_bat / ocv if ocv > 1 else 0.0
        vbat = ocv + i_bat * R_INTERNA_OHM if m.vbat_auto else m.vbat_manual
        sin_salida = (not m.red) and m.soc <= 0  # batería vacía y sin red: se corta la salida
        carga_w = 0.0 if sin_salida else max(0.0, m.carga_w)
        va = carga_w / FACTOR_POTENCIA
        if m.fallo:
            estado = 10
        elif m.estado == "auto_real":
            estado = 2 if m.red else 5
        elif m.estado == "auto_srne":
            estado = 4 if m.red else 5
        else:
            estado = int(m.estado)
        if p_bat > 1:
            est_carga = 1 if m.soc < 90 else (2 if m.soc < 100 else 4)
        else:
            est_carga = 4 if (m.red and m.soc >= 100) else 0
        pv_w = max(0.0, m.pv_w)
        return dict(
            p_bat=p_bat, i_bat=i_bat, vbat=vbat, estado=estado, est_carga=est_carga,
            pv_w=pv_w, pv_v=m.pv_v if pv_w >= 1 else 0.0, pv_a=pv_w / m.pv_v if pv_w >= 1 and m.pv_v > 0 else 0.0,
            red_v=m.red_v if m.red else 0.0, red_hz=m.red_hz if m.red else 0.0,
            sal_v=0.0 if sin_salida else m.sal_v, sal_hz=0.0 if sin_salida else m.sal_hz,
            carga_w=carga_w, carga_va=va, carga_pct=va / VA_NOMINAL * 100, sin_salida=sin_salida,
        )

    def actualizar(self):
        """Codifica los valores físicos en los registros vivos."""
        with self.lock:
            m = self.m
            c = self.calcular()
            signo = -1 if m.invertir_signo_ibat else 1
            t = m.temp_c * 10
            b = self.banco
            b[R_SOC] = a_u16(max(0, min(100, m.soc)))
            b[R_VBAT] = a_u16(c["vbat"] * 10)
            b[R_IBAT] = a_u16(signo * c["i_bat"] * 10)
            b[R_PV_V] = a_u16(c["pv_v"] * 10)
            b[R_PV_A] = a_u16(c["pv_a"] * 10)
            b[R_PV_W] = a_u16(c["pv_w"])
            b[R_EST_CARGA] = c["est_carga"]
            b[R_FALLO] = a_u16(m.fallo)
            b[R_ESTADO] = a_u16(c["estado"])
            b[R_RED_V] = a_u16(c["red_v"] * 10)
            b[R_RED_HZ] = a_u16(c["red_hz"] * 100)
            b[R_SAL_V] = a_u16(c["sal_v"] * 10)
            b[R_SAL_HZ] = a_u16(c["sal_hz"] * 100)
            b[R_CARGA_W] = a_u16(c["carga_w"])
            b[R_CARGA_VA] = a_u16(c["carga_va"])
            b[R_CARGA_PCT] = a_u16(c["carga_pct"])
            b[R_TEMP1] = a_u16(t)
            b[R_TEMP2] = a_u16(t + self.desfase_temp[0])
            b[R_TEMP3] = a_u16(t + self.desfase_temp[1])
            self.calc = c

    def paso(self, dt_s: float):
        """Avanza la física dt_s segundos reales (multiplicados por la velocidad) y recalcula."""
        with self.lock:
            m = self.m
            if m.fisica and dt_s > 0 and m.capacidad_kwh > 0:
                horas = dt_s * max(1, m.velocidad) / 3600
                m.soc += self.potencia_bateria_w() * horas / (m.capacidad_kwh * 1000) * 100
                m.soc = max(0.0, min(100.0, m.soc))
            self.actualizar()

    # -- escenarios y perfiles ---------------------------------------------------------------------------------
    def escenario(self, nombre: str):
        clave = normalizar(nombre)
        if clave not in ESCENARIOS:
            raise KeyError(f"Escenario desconocido: {nombre}. Hay: {', '.join(ESCENARIOS)}")
        with self.lock:
            for k, v in ESCENARIOS[clave][1].items():
                setattr(self.m, k, v)
            self.actualizar()

    def restaurar(self):
        """Vuelve al volcado real."""
        with self.lock:
            self.banco = dict(self.banco_original)
            fisica, vel = self.m.fisica, self.m.velocidad
            self.m = mandos_desde_banco(self.banco)
            self.m.fisica, self.m.velocidad = fisica, vel
            self.actualizar()

    def leer(self, inicio: int, cantidad: int):
        """Lista de valores, o None si algún registro no existe."""
        with self.lock:
            regs = [self.banco.get(r) for r in range(inicio, inicio + cantidad)]
        return None if any(v is None for v in regs) else regs


def _asignar(obj, datos: dict):
    """Copia solo los campos conocidos, con el tipo del campo."""
    for f in fields(obj):
        if f.name in datos:
            actual = getattr(obj, f.name)
            v = datos[f.name]
            if isinstance(actual, bool):
                v = bool(v)
            elif isinstance(actual, int):
                v = int(v)
            elif isinstance(actual, float):
                v = float(v)
            elif isinstance(actual, str):
                v = str(v)
            setattr(obj, f.name, v)


# ---------------------------------------------------------------------------------------------------------------
# Esclavo Modbus
# ---------------------------------------------------------------------------------------------------------------


@dataclass
class Comunicacion:
    esclavo: int = 255              # el real solo contesta si le preguntan como esclavo 255…
    dir_respuesta: int = 0x02       # …y responde con la dirección 0x02
    bloque_max: int = 1             # el real solo se probó de uno en uno
    si_bloque_grande: str = "exc02"  # "exc02" | "exc03" | "silencio"
    perdidas_pct: float = 0.0
    crc_malo_pct: float = 0.0
    retraso_ms: int = 0
    desconectado: bool = False


EXCEPCIONES = {1: "función no permitida", 2: "registro inexistente", 3: "valor no válido"}
FC_LECTURA = (0x03, 0x04)
FC_ESCRITURA = (0x05, 0x06, 0x0F, 0x10)


@dataclass
class Resultado:
    peticion: bytes
    respuesta: bytes = None
    tipo: str = "ok"         # ok | excepcion | ignorada | perdida | desconectado
    texto: str = ""
    escritura: bool = False
    crc_malo: bool = False


def describir_peticion(t: bytes) -> str:
    fc = t[1]
    if fc in (0x01, 0x02, 0x03, 0x04, 0x05, 0x06):
        a, b = (t[2] << 8) | t[3], (t[4] << 8) | t[5]
        if fc in FC_LECTURA:
            nombre = INFO_REG.get(a, (0, ""))[1]
            return f"esclavo {t[0]} lee 0x{a:04X} ×{b}" + (f" ({nombre})" if nombre and b == 1 else "")
        if fc == 0x06:
            return f"esclavo {t[0]} ESCRIBE 0x{a:04X} = {b}"
        return f"esclavo {t[0]} función 0x{fc:02X} 0x{a:04X} {b}"
    if fc in (0x0F, 0x10):
        a, n = (t[2] << 8) | t[3], (t[4] << 8) | t[5]
        return f"esclavo {t[0]} ESCRIBE {n} registros desde 0x{a:04X} (función 0x{fc:02X})"
    return f"esclavo {t[0]} función 0x{fc:02X}"


class EsclavoModbus:
    def __init__(self, inversor: Inversor, com: Comunicacion = None, rng: random.Random = None):
        self.inv = inversor
        self.com = com or Comunicacion()
        self.rng = rng or random.Random()
        self.cont = dict(peticiones=0, respuestas=0, excepciones=0, ignoradas=0, perdidas=0, crc_malo=0,
                         escrituras=0)

    def _excepcion(self, fc: int, codigo: int) -> bytes:
        return con_crc(bytes((self.com.dir_respuesta & 0xFF, (fc | 0x80) & 0xFF, codigo)))

    def atender(self, trama: bytes) -> Resultado:
        """Recibe una petición ya validada (CRC bien) y decide la respuesta."""
        trama = bytes(trama)
        com = self.com
        r = Resultado(peticion=trama, texto=describir_peticion(trama))
        self.cont["peticiones"] += 1
        fc = trama[1]
        if fc in FC_ESCRITURA:
            r.escritura = True
            self.cont["escrituras"] += 1
        if trama[0] != com.esclavo:
            r.tipo = "ignorada"
            r.texto += f" → sin respuesta (solo contesta al esclavo {com.esclavo}, como el real)"
            self.cont["ignoradas"] += 1
            return r
        if com.desconectado:
            r.tipo = "desconectado"
            r.texto += " → sin respuesta (desconectado)"
            self.cont["perdidas"] += 1
            return r
        if com.perdidas_pct > 0 and self.rng.random() * 100 < com.perdidas_pct:
            r.tipo = "perdida"
            r.texto += " → respuesta perdida (a propósito)"
            self.cont["perdidas"] += 1
            return r

        if fc in FC_LECTURA:
            inicio, cantidad = (trama[2] << 8) | trama[3], (trama[4] << 8) | trama[5]
            if cantidad < 1 or cantidad > 125:
                codigo = 3
            elif cantidad > max(1, com.bloque_max):
                if com.si_bloque_grande == "silencio":
                    r.tipo = "perdida"
                    r.texto += f" → sin respuesta (bloque > {com.bloque_max})"
                    self.cont["perdidas"] += 1
                    return r
                codigo = 3 if com.si_bloque_grande == "exc03" else 2
            else:
                regs = self.inv.leer(inicio, cantidad)
                codigo = 2 if regs is None else 0
            if codigo == 0:
                datos = b"".join(v.to_bytes(2, "big") for v in regs)
                r.respuesta = con_crc(bytes((com.dir_respuesta & 0xFF, fc, len(datos))) + datos)
                if cantidad == 1:
                    r.texto += f" → {texto_valor(inicio, regs[0])}"
                else:
                    r.texto += " → " + ", ".join(str(v) for v in regs)
                self.cont["respuestas"] += 1
            else:
                r.respuesta = self._excepcion(fc, codigo)
                r.tipo = "excepcion"
                extra = f" (bloque > {com.bloque_max})" if cantidad > com.bloque_max and codigo != 0 else ""
                r.texto += f" → excepción {codigo:02d}: {EXCEPCIONES[codigo]}{extra}"
                self.cont["excepciones"] += 1
        else:
            r.respuesta = self._excepcion(fc, 1)
            r.tipo = "excepcion"
            r.texto += f" → excepción 01: {EXCEPCIONES[1]}"
            if r.escritura:
                r.texto += "  ¡LoadPilot NUNCA debe escribir en el inversor!"
            self.cont["excepciones"] += 1

        if com.crc_malo_pct > 0 and self.rng.random() * 100 < com.crc_malo_pct:
            r.respuesta = r.respuesta[:-1] + bytes((r.respuesta[-1] ^ 0x5A,))
            r.crc_malo = True
            r.texto += "  [CRC estropeado a propósito]"
            self.cont["crc_malo"] += 1
        return r


# ---------------------------------------------------------------------------------------------------------------
# Separador de peticiones Modbus y log de texto (cable compartido)
# ---------------------------------------------------------------------------------------------------------------

_LARGO_FIJO = {0x01: 8, 0x02: 8, 0x03: 8, 0x04: 8, 0x05: 8, 0x06: 8}
_FALTAN = -1


class SeparadorTramas:
    """Por el mismo cable llegan peticiones Modbus (binario con CRC) y el log del ESP32 (texto).

    alimentar() devuelve eventos ("log", bytes) y ("modbus", bytes) en orden. Una petición es: dirección,
    función (0x01–0x06 → 8 bytes; 0x0F/0x10 → 9 + n bytes) y CRC correcto. Lo demás es log. Si al final del
    búfer hay algo que podría ser el principio de una petición, se guarda hasta que llegue más o pase el
    tiempo de inactividad (vaciar_si_inactivo).
    """

    INACTIVIDAD_S = 0.05

    def __init__(self):
        self.buf = bytearray()
        self.ultimo = 0.0

    def _trama_en(self, i: int) -> int:
        """Largo de la petición que empieza en i, 0 si no hay, _FALTAN si puede haberla pero faltan bytes."""
        b = self.buf
        n = len(b) - i
        if n < 2:
            return _FALTAN
        fc = b[i + 1]
        if fc in _LARGO_FIJO:
            largo = _LARGO_FIJO[fc]
        elif fc in (0x0F, 0x10):
            if n < 7:
                return _FALTAN
            largo = 9 + b[i + 6]
        else:
            return 0
        if n < largo:
            return _FALTAN
        return largo if crc_ok(bytes(b[i:i + largo])) else 0

    def alimentar(self, datos: bytes, ahora: float = None) -> list:
        self.ultimo = time.monotonic() if ahora is None else ahora
        self.buf += datos
        eventos = []
        i = inicio_texto = 0
        retenido = None
        while i < len(self.buf):
            largo = self._trama_en(i)
            if largo == _FALTAN:
                if retenido is None:
                    retenido = i
                i += 1
                continue
            if largo > 0:
                if i > inicio_texto:
                    eventos.append(("log", bytes(self.buf[inicio_texto:i])))
                eventos.append(("modbus", bytes(self.buf[i:i + largo])))
                i += largo
                inicio_texto = i
                retenido = None
                continue
            i += 1
        corte = retenido if retenido is not None else len(self.buf)
        if corte > inicio_texto:
            eventos.append(("log", bytes(self.buf[inicio_texto:corte])))
        del self.buf[:max(corte, inicio_texto)]
        return eventos

    def vaciar_si_inactivo(self, ahora: float = None, forzar: bool = False) -> list:
        ahora = time.monotonic() if ahora is None else ahora
        if self.buf and (forzar or ahora - self.ultimo >= self.INACTIVIDAD_S):
            resto = bytes(self.buf)
            self.buf.clear()
            return [("log", resto)]
        return []


class TextoLog:
    """Pasa los bytes del log a texto UTF-8 aunque un carácter llegue partido; quita los \\r."""

    def __init__(self):
        self.dec = codecs.getincrementaldecoder("utf-8")(errors="replace")

    def texto(self, datos: bytes) -> str:
        return self.dec.decode(datos).replace("\r", "").replace("\x00", "")


class ArchivoLog:
    """Guarda solo, en logs/ del repo (o junto al .exe), el log del ESP32 con la hora de la PC en cada línea y una
    línea «## sim» cada vez que cambia lo que el simulador le cuenta al maestro: así se ve qué hizo el maestro ante
    cada cambio sin tener que pulsar «Guardar»."""

    def __init__(self, carpeta: str = None):
        if carpeta is None:
            raiz = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
            carpeta = os.path.join(raiz if os.path.exists(os.path.join(raiz, "platformio.ini")) else os.getcwd(), "logs")
        os.makedirs(carpeta, exist_ok=True)
        self.ruta = os.path.join(carpeta, time.strftime("sim-%y%m%d-%H%M%S.log"))
        self.f = open(self.ruta, "a", encoding="utf-8")
        self.resto = ""
        self.ultimo_estado = None

    def texto(self, t: str):
        lineas = (self.resto + t).split("\n")
        self.resto = lineas.pop()
        for l in lineas:
            self.f.write(time.strftime("%H:%M:%S ") + l + "\n")
        self.f.flush()

    def estado(self, e: str):
        if e != self.ultimo_estado:
            self.ultimo_estado = e
            self.f.write(time.strftime("%H:%M:%S ") + "## sim · " + e + "\n")
            self.f.flush()

    def cerrar(self):
        if self.resto:
            self.texto("\n")
        self.f.close()


# ---------------------------------------------------------------------------------------------------------------
# Simulador: puerto serie + hilo de lectura
# ---------------------------------------------------------------------------------------------------------------


def listar_puertos() -> list:
    if serial is None:
        return []
    return [(p.device, p.description) for p in sorted(serial.tools.list_ports.comports(), key=lambda p: p.device)]


class Simulador:
    def __init__(self, inversor: Inversor = None, com: Comunicacion = None):
        self.inv = inversor or Inversor()
        self.esclavo = EsclavoModbus(self.inv, com)
        self.sep = SeparadorTramas()
        self.eventos = queue.Queue()
        self.puerto = None
        self.baud = 115200
        self.bytes_log = 0
        self._hilo = None
        self._parar = threading.Event()

    @property
    def conectado(self) -> bool:
        return self.puerto is not None and self.puerto.is_open

    def conectar(self, nombre: str, baud: int):
        if serial is None:
            raise RuntimeError("Falta pyserial. Instálalo con:  pip install pyserial")
        self.desconectar()
        p = serial.Serial()
        p.port = nombre
        p.baudrate = int(baud)
        p.timeout = 0.01
        p.write_timeout = 1
        p.dtr = False  # antes de abrir: así no se reinicia la placa
        p.rts = False
        p.open()
        self.puerto = p
        self.baud = int(baud)
        self.sep = SeparadorTramas()
        self._parar.clear()
        self._hilo = threading.Thread(target=self._bucle, name="lectura-serie", daemon=True)
        self._hilo.start()

    def desconectar(self):
        self._parar.set()
        if self._hilo and self._hilo is not threading.current_thread():
            self._hilo.join(timeout=1)
        self._hilo = None
        if self.puerto is not None:
            try:
                self.puerto.close()
            except Exception:
                pass
        self.puerto = None

    def reiniciar_esp32(self):
        """Pulso en EN (RTS) con IO0 (DTR) suelto: reinicio normal, no modo de carga."""
        if not self.conectado:
            raise RuntimeError("Primero conecta el puerto.")
        p = self.puerto
        p.dtr = False
        p.rts = True
        time.sleep(0.12)
        p.rts = False

    def _bucle(self):
        p = self.puerto
        while not self._parar.is_set():
            try:
                datos = p.read(p.in_waiting or 1)
            except Exception as e:  # cable quitado, puerto perdido…
                self.eventos.put(("error", f"Error leyendo el puerto: {e}"))
                break
            ahora = time.monotonic()
            evs = self.sep.alimentar(datos, ahora) if datos else self.sep.vaciar_si_inactivo(ahora)
            for tipo, b in evs:
                self.procesar(tipo, b, ahora)
        if not self._parar.is_set():
            self.eventos.put(("desconectado", ""))

    def procesar(self, tipo: str, b: bytes, llegada: float):
        if tipo == "log":
            self.bytes_log += len(b)
            self.eventos.put(("log", b))
            return
        res = self.esclavo.atender(b)
        if res.respuesta is not None and self.conectado:
            espera = espera_respuesta_s(len(b), len(res.respuesta), self.baud, self.esclavo.com.retraso_ms)
            restante = espera - (time.monotonic() - llegada)
            if restante > 0:
                time.sleep(restante)
            try:
                self.puerto.write(res.respuesta)
            except Exception as e:
                self.eventos.put(("error", f"Error escribiendo: {e}"))
        self.eventos.put(("trafico", time.time(), res))


def linea_trafico(t: float, res: Resultado) -> str:
    hora = time.strftime("%H:%M:%S", time.localtime(t)) + f".{int(t * 1000) % 1000:03d}"
    rx = f"RX {hexa(res.peticion)}"
    tx = f"TX {hexa(res.respuesta)}" if res.respuesta is not None else "TX —"
    return f"{hora}  {rx:<28} {tx:<34} {res.texto}"


# ---------------------------------------------------------------------------------------------------------------
# Perfiles
# ---------------------------------------------------------------------------------------------------------------


def perfil_a_dict(inv: Inversor, com: Comunicacion) -> dict:
    with inv.lock:
        return {"simulador": "srne_sim", "version": 1, "mandos": asdict(inv.m), "comunicacion": asdict(com)}


def aplicar_perfil(d: dict, inv: Inversor, com: Comunicacion):
    with inv.lock:
        _asignar(inv.m, d.get("mandos", {}))
        inv.actualizar()
    _asignar(com, d.get("comunicacion", {}))


# ---------------------------------------------------------------------------------------------------------------
# Prueba guiada: qué cambiar en el simulador y qué debe mostrar la web de LoadPilot
# ---------------------------------------------------------------------------------------------------------------

UMBRAL_CRITICO = 20  # Safety.h: criticalSocPct (el aviso se quita por encima de 20 + 5)


def redondeo_web(v: float, d: int = 0) -> str:
    """Como Number.toFixed() de la web: las mitades se redondean hacia fuera."""
    f = 10 ** d
    r = math.floor(abs(v) * f + 0.5) / f
    return f"{-r if v < 0 and r else r:.{d}f}"


def lectura_web(inv: Inversor, com: Comunicacion = None) -> dict:
    """Lo que debe mostrar la web de LoadPilot con los registros de ahora (ESP32-S3: SOC del inversor).

    Sigue a srne::decode (lib/core/SrneMap.cpp) y a la hoja «Inversor» de src/app/web_ui.html.
    """
    if com is not None and (com.desconectado or com.perdidas_pct >= 100):
        return dict(sin_datos=True, soc="--", linea="Sin datos del inversor (a los 30 s)", sub="", red=None,
                    avisos=["El inversor no responde: los relés siguen con su última orden."],
                    filas=[("Lecturas", "sin datos")])
    with inv.lock:
        b = dict(inv.banco)
    soc = b[R_SOC]
    ibat = s16(b[R_IBAT]) / 10
    red_v, sal_v = b[R_RED_V] / 10, b[R_SAL_V] / 10
    estado, fallo, pct = b[R_ESTADO], b[R_FALLO], b[R_CARGA_PCT]
    flag = 1 if estado == 4 else 0 if estado == 5 else -1  # indicio de red del inversor (0x0210, sin validar)
    red = red_v > 80 or (flag == 1 and not ibat < -1)
    falla = bool(fallo) or estado == 10
    if falla:
        modo = "FALLO"
    elif red_v > 80 or flag == 1:
        modo = "BYPASS"
    elif flag == 0 or (red_v < 30 and sal_v > 80):
        modo = "BATERIA"
    else:
        modo = "DESCONOCIDO"
    temp = max(s16(b[r]) / 10 for r in (R_TEMP1, R_TEMP2, R_TEMP3))
    sentido = " · cargando" if ibat >= 1 else " · descargando" if ibat <= -1 else ""
    avisos_inv = [t for t, si in (("fallo", falla), ("sobrecarga", pct > 100)) if si]
    filas = [
        ("Batería (LoadPilot)", f"{soc} %"),
        ("Batería (inversor)", f"{soc} %"),
        ("Tensión de batería", redondeo_web(b[R_VBAT] / 10, 1) + " V"),
        ("Corriente de batería", ("+" if ibat > 0 else "") + redondeo_web(ibat, 1) + " A" + sentido),
        ("Red", ("Sí" if red else "No") + " · " + redondeo_web(red_v) + " V"),
        ("Salida", redondeo_web(sal_v) + " V"),
        ("Consumo", f"{b[R_CARGA_W]} W · {b[R_CARGA_VA]} VA"),
        ("Solar", f"{b[R_PV_W]} W"),
        ("Temperatura", redondeo_web(temp) + " °C"),
        ("Modo", modo),
        ("Código de fallo", str(fallo) if fallo else "0 · ninguno"),
        ("Avisos del inversor", ", ".join(avisos_inv) or "ninguno"),
    ]
    avisos = ["Batería muy baja: lo no esencial está apagado."] if soc < UMBRAL_CRITICO else []
    linea = ("Con red" if red else "Corte de red") + (" · cargando" if ibat >= 1 else
                                                     " · usando batería" if ibat <= -1 else "")
    return dict(sin_datos=False, soc=f"{soc} %", linea=linea, sub=f"Consumo {b[R_CARGA_W]} W", red=red,
                avisos=avisos, filas=filas)


# Cada paso parte de los valores de la visita (sin física) y cambia solo lo que dice "m" (mandos) y "com".
PASOS = [
    dict(titulo="Valores reales de la visita",
         hacer="Nada: son los valores leídos en casa del cliente (red, batería 99 %, sol 2067 W, consumo 2412 W).",
         nota="En la web toca «Inversor» (abajo). Si la batería no dice 99 %, en Ajustes elige 48 V y marca "
              "«Usar el % de batería del inversor» (Más opciones)."),
    dict(titulo="Batería a la mitad", hacer="Batería a 50 %.", m=dict(soc=50),
         nota="El número grande de la web pasa a 50 % en 5 s. La tensión baja poco: el litio es plano."),
    dict(titulo="Batería al 20 %", hacer="Batería a 20 %.", m=dict(soc=20),
         nota="Justo en el límite: todavía no sale el aviso de batería muy baja (es por debajo de 20 %)."),
    dict(titulo="Día soleado", hacer="Batería 80 %, Solar 6500 W, Consumo 1500 W.",
         m=dict(soc=80, pv_w=6500, carga_w=1500, temp_c=42),
         nota="Con red y sol de sobra, la batería se carga: la web dice «cargando» y la pila parpadea."),
    dict(titulo="Noche con red", hacer="Batería 60 %, Solar 0 W, Consumo 1200 W.",
         m=dict(soc=60, pv_w=0, carga_w=1200, temp_c=30),
         nota="El consumo sale de la red y la red carga la batería (cargador de 1000 W)."),
    dict(titulo="Apagón", hacer="Botón de la red → «Apagón» (Batería 60 %, Solar 0 W, Consumo 1200 W).",
         m=dict(red=False, soc=60, pv_w=0, carga_w=1200, temp_c=30),
         nota="La pila se pone roja. Telegram (si hay bot): «🔌 Corte de red» en menos de 1 min. "
              "Los relés «solo con red» se apagan."),
    dict(titulo="Apagón con sol", hacer="Sigue sin red; Solar 3000 W.",
         m=dict(red=False, soc=60, pv_w=3000, carga_w=1200, temp_c=35),
         nota="El sol cubre el consumo y lo que sobra carga la batería."),
    dict(titulo="Batería muy baja sin red", hacer="Sin red, Solar 0 W, Batería 12 %, Consumo 1500 W.",
         m=dict(red=False, soc=12, pv_w=0, carga_w=1500, temp_c=30),
         nota="Aviso rojo en la web. Telegram: «🪫 Batería muy baja (12 %)». Los relés no esenciales se apagan."),
    dict(titulo="Vuelve la red", hacer="Botón de la red → «Hay red»; Batería 40 %.",
         m=dict(red=True, soc=40, pv_w=0, carga_w=1500, temp_c=30),
         nota="Telegram: «⚡ Volvió la red». El aviso de batería se quita al pasar de 25 %."),
    dict(titulo="Sobrecarga", hacer="Consumo 6500 W.", m=dict(soc=40, pv_w=0, carga_w=6500, temp_c=30),
         nota="Más que la potencia de una fase (5000 VA): el inversor marca «sobrecarga»."),
    dict(titulo="Fallo del inversor", hacer="Fallo 20 (temperatura del inversor alta) y Temperatura 88 °C.",
         m=dict(soc=40, pv_w=0, carga_w=1500, fallo=20, temp_c=88),
         nota="Modo FALLO con el código 20."),
    dict(titulo="Se corta la comunicación", hacer="Pestaña «Más opciones» → marca «Inversor desconectado».",
         m=dict(soc=40, pv_w=0, carga_w=1500, temp_c=30), com=dict(desconectado=True),
         nota="Espera 30 s: «Sin datos del inversor» y aviso rojo. Telegram: «⚠️ No llegan datos del inversor». "
              "Los relés siguen como estaban."),
    dict(titulo="Vuelve la comunicación", hacer="Desmarca «Inversor desconectado».",
         m=dict(soc=40, pv_w=0, carga_w=1500, temp_c=30),
         nota="En 5 s vuelven los datos. Telegram: «✅ Vuelven a llegar datos del inversor»."),
]


def aplicar_paso(inv: Inversor, com: Comunicacion, i: int):
    """Pone el simulador como pide el paso i (desde los valores de la visita, sin física)."""
    p = PASOS[i]
    inv.restaurar()
    with inv.lock:
        inv.m.fisica = False
        _asignar(inv.m, p.get("m", {}))
        inv.actualizar()
    c = p.get("com", {})
    com.desconectado = bool(c.get("desconectado", False))
    com.perdidas_pct = com.crc_malo_pct = 0.0


def prueba_markdown() -> str:
    """La prueba guiada como lista para imprimir (tools/srne_sim/PRUEBA.md)."""
    inv, com = Inversor(), Comunicacion()
    out = [
        "# Prueba guiada: simulador → web de LoadPilot (ESP32-S3)",
        "",
        "> Generado por `python tools/srne_sim/srne_sim.py --prueba`. No lo edites a mano: cambia `PASOS` en",
        "> `srne_sim.py` y vuelve a generarlo. La misma prueba está en la ventana del simulador (tarjeta",
        "> «Prueba guiada»): cada paso pone los valores solo.",
        "",
        "## Antes de empezar",
        "",
        "1. Placa con el firmware `esp32s3_pcsim` (`pio run -e esp32s3_pcsim -t upload`), enchufada a la PC.",
        "2. Abre el simulador (`python tools/srne_sim/srne_sim.py`), elige el puerto de la placa y pulsa",
        "   **Conectar**. En la pestaña «Log del ESP32» sale una línea `SOC=…` cada 5 s.",
        "3. Abre la web del maestro desde el móvil (misma Wi-Fi): `http://loadpilot-s3.local` o su IP. Si la PC",
        "   tiene una VPN activa, puede que desde la PC no abra.",
        "4. En la web, **Ajustes**: batería **48 V** y, en «Más opciones», **Usar el % de batería del inversor**",
        "   (son los valores de fábrica del ESP32-S3; compruébalo si guardaste ajustes antes).",
        "5. Toca **Inversor** (abajo, junto a «Qué ha pasado»): es la lista que se compara en cada paso.",
        "   Se actualiza cada 5 s; después de cada cambio, espera unos 10 s.",
        "",
        "Los valores salen de la misma cuenta que hace el firmware. La corriente puede variar ±0,1 A por redondeo.",
        "",
    ]
    for i, p in enumerate(PASOS):
        aplicar_paso(inv, com, i)
        w = lectura_web(inv, com)
        out += [f"## {i + 1}. {p['titulo']}", "", f"**En el simulador:** {p['hacer']}", "",
                f"**Pantalla principal:** {w['soc']} · {w['linea']}" + (f" · {w['sub']}" if w["sub"] else ""), ""]
        for a in w["avisos"]:
            out += [f"**Aviso rojo:** {a}", ""]
        out += ["| Inversor (web) | Debe decir | ✓ |", "|---|---|---|"]
        out += [f"| {k} | {v} | ☐ |" for k, v in w["filas"]]
        out += ["", f"_{p['nota']}_", ""]
    return "\n".join(out)


# ---------------------------------------------------------------------------------------------------------------
# Ventana (mismo estilo que la web de LoadPilot)
# ---------------------------------------------------------------------------------------------------------------

try:
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
except ImportError:
    tk = None

OPC_ESTADO = (["auto_real", "auto_srne"] + [str(k) for k in ESTADOS_0210])
TXT_ESTADO = {"auto_real": "automático, como el real (red 2 / batería 5)",
              "auto_srne": "automático, según SRNE (red 4 / batería 5)"}
TXT_ESTADO.update({str(k): f"fijo {k} · {v}" for k, v in ESTADOS_0210.items()})
TXT_FALLO = [f"{k} · {v}" for k, v in FALLOS.items()]
OPC_BLOQUE = {"exc02": "excepción 02", "exc03": "excepción 03", "silencio": "no contestar"}
VELOCIDADES = {"×1 (tiempo real)": 1, "×60 (1 min por s)": 60, "×600 (10 min por s)": 600}
MAX_LINEAS = 20000

# Colores y letra de src/app/web_ui.html
COL = dict(bg="#ffffff", card="#f6f7f8", tx="#111827", mu="#9ca3af", mu2="#6b7280", ln="#e5e7eb", g1="#16a34a",
           r1="#dc2626", gris="#d1d5db", gf="#dcfce7", rf="#fde2e2", grf="#eceef1", alerta="#fef2f2", alerta_tx="#991b1b")
LETRA = "Segoe UI"
MONO = ("Consolas", 9)


def nitidez_windows():
    """En Windows con escala de pantalla (125 %…), que el texto se vea nítido y no borroso."""
    if sys.platform == "win32":
        try:
            import ctypes
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except Exception:
            pass


def _redondeado(cv, x0, y0, x1, y1, r, **kw):
    """Rectángulo con esquinas redondeadas en un Canvas, como las tarjetas de la web."""
    r = max(0, min(r, (x1 - x0) / 2, (y1 - y0) / 2))
    p = [x0 + r, y0, x1 - r, y0, x1, y0, x1, y0 + r, x1, y1 - r, x1, y1, x1 - r, y1, x0 + r, y1, x0, y1,
         x0, y1 - r, x0, y0 + r, x0, y0]
    return cv.create_polygon(p, smooth=True, **kw)


class Ventana:
    def __init__(self, raiz, sim: Simulador, puerto: str = None, baud: int = 115200):
        self.r = raiz
        self.sim = sim
        self.inv = sim.inv
        self.com = sim.esclavo.com
        self._sinc = False
        self._t_fisica = time.monotonic()
        self._soc_mostrado = None
        self.texto_log = TextoLog()
        self.paso = -1
        try:
            self.archivo = ArchivoLog()
        except OSError:
            self.archivo = None

        raiz.title(f"LoadPilot · Simulador del inversor SPI-10K-UP · v{VERSION}")
        ancho = min(1400, raiz.winfo_screenwidth() - 40)
        alto = min(980, raiz.winfo_screenheight() - 90)
        raiz.geometry(f"{ancho}x{alto}+10+10")
        raiz.minsize(1150, 720)
        raiz.configure(bg=COL["bg"])
        raiz.option_add("*Font", (LETRA, 10))
        raiz.option_add("*TCombobox*Listbox.font", (LETRA, 10))
        self._estilos()

        raiz.columnconfigure(0, weight=1)
        raiz.rowconfigure(3, weight=1)
        self._cabecera(puerto, baud)
        self._aviso()
        self._cuerpo()
        self._pestanas(baud)
        self._refrescar_mandos()
        self._pintar_paso()
        if self.archivo:
            self.t_log.insert("end", f"# Este log se guarda solo en {self.archivo.ruta}\n")
        raiz.protocol("WM_DELETE_WINDOW", self._cerrar)
        raiz.after(100, self._tic)

    # -- piezas con el estilo de la web --------------------------------------------------------------------------
    def _estilos(self):
        e = ttk.Style()
        e.theme_use("clam")
        e.configure(".", background=COL["card"], foreground=COL["tx"], font=(LETRA, 10))
        e.configure("TCombobox", fieldbackground="white", background="white", bordercolor=COL["ln"],
                    lightcolor="white", darkcolor="white", arrowcolor=COL["mu2"], padding=5)
        e.configure("TSpinbox", fieldbackground="white", background="white", bordercolor=COL["ln"],
                    lightcolor="white", darkcolor="white", arrowcolor=COL["mu2"], padding=3)
        e.configure("TCheckbutton", background=COL["card"], indicatorbackground="white",
                    indicatorforeground=COL["tx"], focuscolor=COL["card"])
        e.map("TCheckbutton", background=[("active", COL["card"])])
        e.configure("TNotebook", background=COL["bg"], borderwidth=0, tabmargins=0)
        e.configure("TNotebook.Tab", background=COL["bg"], foreground=COL["mu2"], padding=(16, 7), borderwidth=0,
                    lightcolor=COL["bg"], bordercolor=COL["bg"], focuscolor=COL["bg"])
        e.map("TNotebook.Tab", background=[("selected", COL["card"])], foreground=[("selected", COL["tx"])],
              lightcolor=[("selected", COL["card"])])
        for o in ("Vertical", "Horizontal"):
            e.configure(f"{o}.TScrollbar", background=COL["ln"], troughcolor=COL["card"], bordercolor=COL["card"],
                        lightcolor=COL["ln"], darkcolor=COL["ln"], arrowcolor=COL["mu2"], gripcount=0)

    def _lbl(self, padre, texto="", fg=None, size=10, bold=False, **kw):
        return tk.Label(padre, text=texto, bg=padre["bg"], fg=fg or COL["tx"],
                        font=(LETRA, size, "bold" if bold else "normal"), **kw)

    def _btn(self, padre, texto, cmd, claro=False, size=10, **kw):
        bg = "white" if claro else COL["tx"]
        return tk.Button(padre, text=texto, command=cmd, bg=bg, fg=COL["tx"] if claro else "white",
                         activebackground=COL["ln"] if claro else "#374151",
                         activeforeground=COL["tx"] if claro else "white", relief="flat", bd=0, padx=14, pady=7,
                         cursor="hand2", font=(LETRA, size, "normal" if claro else "bold"), **kw)

    def _tarjeta(self, padre, titulo=None, nota=None):
        f = tk.Frame(padre, bg=COL["card"], padx=18, pady=14)
        if titulo:
            self._lbl(f, titulo, size=12, bold=True).pack(anchor="w")
        if nota:
            self._lbl(f, nota, fg=COL["mu2"], size=9, justify="left", wraplength=380).pack(anchor="w", pady=(0, 4))
        return f

    def _mando(self, padre, nombre, var, desde, hasta, paso, unidad):
        fila = tk.Frame(padre, bg=COL["card"])
        fila.pack(fill="x", pady=(10, 0))
        self._lbl(fila, nombre).pack(side="left")
        valor = self._lbl(fila, "", bold=True)
        valor.pack(side="right")
        e = tk.Scale(padre, variable=var, from_=desde, to=hasta, resolution=paso, orient="horizontal",
                     showvalue=False, bg=COL["tx"], activebackground=COL["g1"], troughcolor=COL["ln"],
                     highlightthickness=0, bd=0, sliderrelief="flat", width=10, sliderlength=22, cursor="hand2")
        e.pack(fill="x", pady=(3, 0))

        def pintar(*_):
            try:
                v = var.get()
            except (tk.TclError, ValueError):
                return
            valor.configure(text=f"{v:.0f} {unidad}" if paso >= 1 else f"{v:.1f} {unidad}")

        var.trace_add("write", pintar)
        return e

    # -- construcción ----------------------------------------------------------------------------------------
    def _cabecera(self, puerto, baud):
        f = tk.Frame(self.r, bg=COL["bg"], padx=20, pady=12)
        f.grid(row=0, column=0, sticky="ew")
        self._lbl(f, "LoadPilot", size=14, bold=True).pack(side="left")
        self._lbl(f, "   simulador del inversor SPI-10K-UP", fg=COL["mu2"], size=11).pack(side="left")
        self.l_estado = self._lbl(f, "● Sin conectar", fg=COL["r1"])
        self.l_estado.pack(side="right", padx=(14, 0))
        self._btn(f, "Reiniciar ESP32", self._reiniciar, claro=True).pack(side="right", padx=(6, 0))
        self.b_conectar = self._btn(f, "Conectar", self._conectar)
        self.b_conectar.pack(side="right", padx=(6, 0))
        self._btn(f, "↻", self._buscar_puertos, claro=True).pack(side="right", padx=(4, 0))
        self.v_puerto = tk.StringVar(value=puerto or "")
        self.cb_puerto = ttk.Combobox(f, textvariable=self.v_puerto, width=34)
        self.cb_puerto.pack(side="right")
        self._lbl(f, "Puerto ", fg=COL["mu2"]).pack(side="right")
        self._buscar_puertos()

    def _aviso(self):
        self.f_aviso = tk.Frame(self.r, bg=COL["r1"])
        self.l_aviso = tk.Label(self.f_aviso, bg=COL["r1"], fg="white", font=(LETRA, 11, "bold"), anchor="w",
                                justify="left")
        self.l_aviso.pack(side="left", fill="x", expand=True, padx=20, pady=8)
        self._btn(self.f_aviso, "Entendido", lambda: self.f_aviso.grid_remove(), claro=True).pack(
            side="right", padx=20, pady=6)
        self.f_aviso.grid(row=1, column=0, sticky="ew")
        self.f_aviso.grid_remove()

    def _cuerpo(self):
        c = tk.Frame(self.r, bg=COL["bg"], padx=20)
        c.grid(row=2, column=0, sticky="ew")
        for i in range(3):
            c.columnconfigure(i, weight=1, uniform="col")
        self._col_mandos(c)
        self._col_web(c)
        self._col_prueba(c)

    def _col_mandos(self, c):
        m = self._tarjeta(c, "El inversor", "Mueve los mandos: el ESP32 lo lee en 5 s.")
        m.grid(row=0, column=0, sticky="nsew", padx=(0, 8))
        self.v_red = tk.BooleanVar()
        self.b_red = tk.Button(m, font=(LETRA, 13, "bold"), relief="flat", bd=0, pady=9, cursor="hand2",
                               fg="white", activeforeground="white", command=lambda: self.v_red.set(not self.v_red.get()))
        self.b_red.pack(fill="x", pady=(8, 2))
        self.v_soc, self.v_pv, self.v_carga, self.v_temp = (tk.DoubleVar() for _ in range(4))
        self._mando(m, "Batería", self.v_soc, 0, 100, 1, "%")
        self.l_bat = self._lbl(m, "", fg=COL["mu2"], size=9)
        self.l_bat.pack(anchor="w")
        self._mando(m, "Solar", self.v_pv, 0, 10000, 50, "W")
        self._mando(m, "Consumo", self.v_carga, 0, 10000, 50, "W")
        self._mando(m, "Temperatura", self.v_temp, -10, 100, 1, "°C")
        fila = tk.Frame(m, bg=COL["card"])
        fila.pack(fill="x", pady=(12, 0))
        self._lbl(fila, "Fallo").pack(side="left")
        self.v_fallo = tk.StringVar()
        ttk.Combobox(fila, textvariable=self.v_fallo, values=TXT_FALLO, width=36).pack(side="right")

    def _col_web(self, c):
        w = self._tarjeta(c, "Lo que debe mostrar la web", "Pantalla principal y, abajo, la lista «Inversor».")
        w.grid(row=0, column=1, sticky="nsew", padx=8)
        arriba = tk.Frame(w, bg=COL["card"])
        arriba.pack(fill="x", pady=(6, 0))
        self.cv = tk.Canvas(arriba, width=100, height=140, bg=COL["card"], highlightthickness=0)
        self.cv.pack(side="left")
        txt = tk.Frame(arriba, bg=COL["card"])
        txt.pack(side="left", fill="x", expand=True, padx=(14, 0))
        self.w_linea = self._lbl(txt, "", size=12, bold=True, anchor="w")
        self.w_linea.pack(anchor="w")
        self.w_sub = self._lbl(txt, "", fg=COL["mu2"], anchor="w")
        self.w_sub.pack(anchor="w")
        self.w_aviso = tk.Label(txt, bg=COL["alerta"], fg=COL["alerta_tx"], font=(LETRA, 9), justify="left",
                                wraplength=240, padx=8, pady=6, anchor="w")
        self.w_filas = tk.Frame(w, bg=COL["card"])
        self.w_filas.pack(fill="x", pady=(8, 0))
        self.w_filas.columnconfigure(1, weight=1)
        self.w_kv = []
        for i in range(13):
            k = self._lbl(self.w_filas, "", fg=COL["mu2"], anchor="w")
            v = self._lbl(self.w_filas, "", bold=True, anchor="e")
            k.grid(row=i, column=0, sticky="w", pady=1)
            v.grid(row=i, column=1, sticky="e", pady=1)
            self.w_kv.append((k, v))

    def _col_prueba(self, c):
        p = self._tarjeta(c, "Prueba guiada", f"{len(PASOS)} pasos. Cada paso pone los valores solo; "
                                              "compáralos con la web. Lista para imprimir: PRUEBA.md.")
        p.grid(row=0, column=2, sticky="nsew", padx=(8, 0))
        self.p_num = self._lbl(p, "", fg=COL["mu2"], size=9)
        self.p_num.pack(anchor="w", pady=(8, 0))
        self.p_tit = self._lbl(p, "", size=13, bold=True, justify="left", wraplength=380)
        self.p_tit.pack(anchor="w")
        self.p_hacer = self._lbl(p, "", justify="left", wraplength=380)
        self.p_hacer.pack(anchor="w", pady=(6, 0))
        self.p_nota = self._lbl(p, "", fg=COL["mu2"], size=9, justify="left", wraplength=380)
        self.p_nota.pack(anchor="w", pady=(6, 0))
        fila = tk.Frame(p, bg=COL["card"])
        fila.pack(fill="x", pady=(10, 0))
        self.b_ant = self._btn(fila, "◀ Anterior", lambda: self._ir_a_paso(self.paso - 1), claro=True)
        self.b_ant.pack(side="left")
        self.b_sig = self._btn(fila, "", lambda: self._ir_a_paso(self.paso + 1))
        self.b_sig.pack(side="right")

        self._lbl(p, "Situaciones rápidas", fg=COL["mu2"], size=9).pack(anchor="w", pady=(16, 4))
        g = tk.Frame(p, bg=COL["card"])
        g.pack(fill="x")
        botones = [(nombre, lambda k=clave: self._escenario(k)) for clave, (nombre, _) in ESCENARIOS.items()]
        botones.append(("Valores de la visita", self._restaurar))
        for i, (texto, cmd) in enumerate(botones):
            self._btn(g, texto, cmd, claro=True, size=9).grid(row=i // 2, column=i % 2, sticky="ew", padx=2, pady=2)
        g.columnconfigure(0, weight=1)
        g.columnconfigure(1, weight=1)

    def _pestanas(self, baud):
        nb = ttk.Notebook(self.r)
        nb.grid(row=3, column=0, sticky="nsew", padx=20, pady=(12, 16))

        g = tk.Frame(nb, bg=COL["card"], padx=10, pady=8)
        nb.add(g, text="Log del ESP32")
        bar = tk.Frame(g, bg=COL["card"])
        bar.pack(fill="x", pady=(0, 6))
        self._btn(bar, "Guardar en archivo…", self._guardar_log, claro=True, size=9).pack(side="left")
        self._btn(bar, "Limpiar", lambda: self._limpiar(self.t_log), claro=True, size=9).pack(side="left", padx=6)
        self.v_auto = tk.BooleanVar(value=True)
        ttk.Checkbutton(bar, text="Seguir el final", variable=self.v_auto).pack(side="left", padx=6)
        self.l_bytes_log = self._lbl(bar, "", fg=COL["mu2"], size=9)
        self.l_bytes_log.pack(side="right")
        self.t_log = self._texto(g)

        t = tk.Frame(nb, bg=COL["card"], padx=10, pady=8)
        nb.add(t, text="Tráfico Modbus")
        bar = tk.Frame(t, bg=COL["card"])
        bar.pack(fill="x", pady=(0, 6))
        self.l_cont = self._lbl(bar, "", fg=COL["mu2"], size=9)
        self.l_cont.pack(side="left")
        self._btn(bar, "Limpiar", lambda: self._limpiar(self.t_trafico), claro=True, size=9).pack(side="right")
        self.v_pausa = tk.BooleanVar()
        ttk.Checkbutton(bar, text="Pausar", variable=self.v_pausa).pack(side="right", padx=8)
        self.t_trafico = self._texto(t)
        self.t_trafico.tag_configure("exc", foreground="#b45309")
        self.t_trafico.tag_configure("sin", foreground=COL["mu"])
        self.t_trafico.tag_configure("esc", foreground="white", background=COL["r1"])
        self.t_trafico.tag_configure("crc", foreground="#a21caf")

        r = tk.Frame(nb, bg=COL["card"], padx=14, pady=10)
        nb.add(r, text="Registros")
        self.l_regs = {}
        por_col = (len(REGS_VIVOS) + 1) // 2
        for i, (reg, nombre, *_r) in enumerate(REGS_VIVOS):
            col, fila = 3 * (i // por_col), i % por_col
            tk.Label(r, text=f"0x{reg:04X}", bg=COL["card"], fg=COL["mu"], font=MONO).grid(row=fila, column=col, sticky="w")
            self._lbl(r, nombre, fg=COL["mu2"]).grid(row=fila, column=col + 1, sticky="w", padx=8)
            l = self._lbl(r, "", bold=True)
            l.grid(row=fila, column=col + 2, sticky="w", padx=(0, 40))
            self.l_regs[reg] = l

        self._opciones(nb, baud)

    def _opciones(self, nb, baud):
        o = tk.Frame(nb, bg=COL["card"], padx=14, pady=10)
        nb.add(o, text="Más opciones")
        for i in range(3):
            o.columnconfigure(i, weight=1, uniform="op")

        def grupo(col, titulo):
            f = tk.Frame(o, bg=COL["card"])
            f.grid(row=0, column=col, sticky="nw", padx=(0, 24))
            self._lbl(f, titulo, bold=True).grid(row=0, column=0, columnspan=2, sticky="w", pady=(0, 4))
            return f

        def fila(f, n, texto, w):
            self._lbl(f, texto, fg=COL["mu2"]).grid(row=n, column=0, sticky="w", pady=2)
            w.grid(row=n, column=1, sticky="w", padx=8, pady=2)

        def spin(f, var, a, b, paso):
            return ttk.Spinbox(f, textvariable=var, from_=a, to=b, increment=paso, width=8)

        k = grupo(0, "Comunicación")
        self.v_desc = tk.BooleanVar()
        ttk.Checkbutton(k, text="Inversor desconectado (no contesta nada)", variable=self.v_desc).grid(
            row=1, column=0, columnspan=2, sticky="w", pady=2)
        self.v_perd, self.v_crcm = tk.DoubleVar(), tk.DoubleVar()
        self.v_retraso, self.v_bloque, self.v_esclavo, self.v_dir = (tk.IntVar() for _ in range(4))
        fila(k, 2, "% respuestas perdidas", spin(k, self.v_perd, 0, 100, 5))
        fila(k, 3, "% CRC malo", spin(k, self.v_crcm, 0, 100, 5))
        fila(k, 4, "Retraso extra (ms)", spin(k, self.v_retraso, 0, 5000, 50))
        fila(k, 5, "Bloque máximo (registros)", spin(k, self.v_bloque, 1, 125, 1))
        self.v_si_bloque = tk.StringVar()
        fila(k, 6, "Si piden un bloque mayor", ttk.Combobox(k, textvariable=self.v_si_bloque, state="readonly",
                                                            width=14, values=list(OPC_BLOQUE.values())))
        fila(k, 7, "Contesta al esclavo", spin(k, self.v_esclavo, 0, 255, 1))
        fila(k, 8, "Dirección en la respuesta", spin(k, self.v_dir, 0, 255, 1))

        b = grupo(1, "Batería e inversor")
        self.v_vbat_auto, self.v_vbat = tk.BooleanVar(), tk.DoubleVar()
        ttk.Checkbutton(b, text="Tensión automática (curva 16S LiFePO4)", variable=self.v_vbat_auto).grid(
            row=1, column=0, columnspan=2, sticky="w", pady=2)
        self.e_vbat = spin(b, self.v_vbat, 40, 60, 0.1)
        fila(b, 2, "Tensión manual (V)", self.e_vbat)
        self.v_estado = tk.StringVar()
        fila(b, 3, "Estado 0x0210", ttk.Combobox(b, textvariable=self.v_estado, state="readonly", width=34,
                                                 values=[TXT_ESTADO[k] for k in OPC_ESTADO]))
        self.v_invertir = tk.BooleanVar()
        ttk.Checkbutton(b, text="Invertir el signo de la corriente (0x0102 sin validar)",
                        variable=self.v_invertir).grid(row=4, column=0, columnspan=2, sticky="w", pady=2)

        f = grupo(2, "Física y archivo")
        self.v_fisica, self.v_vel = tk.BooleanVar(), tk.StringVar()
        ttk.Checkbutton(f, text="Física: la batería se carga y descarga sola", variable=self.v_fisica).grid(
            row=1, column=0, columnspan=2, sticky="w", pady=2)
        fila(f, 2, "Velocidad", ttk.Combobox(f, textvariable=self.v_vel, state="readonly", width=18,
                                             values=list(VELOCIDADES)))
        self.v_cap, self.v_cargador = tk.DoubleVar(), tk.DoubleVar()
        fila(f, 3, "Capacidad (kWh)", spin(f, self.v_cap, 0.5, 100, 0.5))
        fila(f, 4, "Cargador de red (W)", spin(f, self.v_cargador, 0, 10000, 100))
        self.v_baud = tk.StringVar(value=str(baud))
        fila(f, 5, "Baudios del enlace", ttk.Combobox(f, textvariable=self.v_baud, width=10, values=[
            "115200", "9600", "57600", "74880", "230400", "460800", "921600"]))
        botones = tk.Frame(f, bg=COL["card"])
        botones.grid(row=6, column=0, columnspan=2, sticky="w", pady=(8, 0))
        self._btn(botones, "Guardar perfil…", self._guardar_perfil, claro=True, size=9).pack(side="left")
        self._btn(botones, "Cargar perfil…", self._cargar_perfil, claro=True, size=9).pack(side="left", padx=6)

        todas = (self.v_red, self.v_soc, self.v_pv, self.v_carga, self.v_temp, self.v_vbat_auto, self.v_vbat,
                 self.v_estado, self.v_fallo, self.v_fisica, self.v_vel, self.v_invertir, self.v_cap,
                 self.v_cargador, self.v_desc, self.v_perd, self.v_crcm, self.v_retraso, self.v_bloque,
                 self.v_esclavo, self.v_dir, self.v_si_bloque)
        for var in todas:
            var.trace_add("write", lambda *_: self._aplicar())

    def _texto(self, padre):
        f = tk.Frame(padre, bg=COL["card"])
        f.pack(fill="both", expand=True)
        t = tk.Text(f, font=MONO, wrap="none", height=10, undo=False, bg="white", fg=COL["tx"], relief="flat",
                    bd=0, padx=8, pady=6, highlightthickness=1, highlightbackground=COL["ln"],
                    highlightcolor=COL["ln"])
        sy = ttk.Scrollbar(f, orient="vertical", command=t.yview)
        sx = ttk.Scrollbar(f, orient="horizontal", command=t.xview)
        t.configure(yscrollcommand=sy.set, xscrollcommand=sx.set)
        t.grid(row=0, column=0, sticky="nsew")
        sy.grid(row=0, column=1, sticky="ns")
        sx.grid(row=1, column=0, sticky="ew")
        f.rowconfigure(0, weight=1)
        f.columnconfigure(0, weight=1)
        return t

    # -- mandos ↔ modelo ---------------------------------------------------------------------------------------
    def _refrescar_mandos(self):
        """Modelo → ventana (al arrancar, tras un escenario, un paso o un perfil)."""
        self._sinc = True
        try:
            m, com = self.inv.m, self.com
            self.v_red.set(m.red)
            self.v_soc.set(int(m.soc + 0.5))
            self._soc_mostrado = int(m.soc + 0.5)
            self.v_pv.set(m.pv_w)
            self.v_carga.set(m.carga_w)
            self.v_temp.set(m.temp_c)
            self.v_vbat_auto.set(m.vbat_auto)
            self.v_vbat.set(m.vbat_manual)
            self.v_estado.set(TXT_ESTADO.get(m.estado, TXT_ESTADO["auto_real"]))
            self.v_fallo.set(f"{m.fallo} · {FALLOS.get(m.fallo, 'desconocido')}")
            self.v_fisica.set(m.fisica)
            self.v_vel.set(next((t for t, v in VELOCIDADES.items() if v == m.velocidad), list(VELOCIDADES)[0]))
            self.v_invertir.set(m.invertir_signo_ibat)
            self.v_cap.set(m.capacidad_kwh)
            self.v_cargador.set(m.cargador_red_w)
            self.v_desc.set(com.desconectado)
            self.v_perd.set(com.perdidas_pct)
            self.v_crcm.set(com.crc_malo_pct)
            self.v_retraso.set(com.retraso_ms)
            self.v_bloque.set(com.bloque_max)
            self.v_esclavo.set(com.esclavo)
            self.v_dir.set(com.dir_respuesta)
            self.v_si_bloque.set(OPC_BLOQUE.get(com.si_bloque_grande, OPC_BLOQUE["exc02"]))
        finally:
            self._sinc = False
        self.e_vbat.configure(state="disabled" if self.inv.m.vbat_auto else "normal")
        self._pintar_red()
        self._pintar_lecturas()

    @staticmethod
    def _num(var, defecto):
        try:
            return var.get()
        except (tk.TclError, ValueError):
            return defecto

    def _aplicar(self):
        """Ventana → modelo (cada vez que se toca un mando)."""
        if self._sinc:
            return
        with self.inv.lock:
            m, com = self.inv.m, self.com
            m.red = bool(self.v_red.get())
            soc = self._num(self.v_soc, m.soc)
            if abs(soc - m.soc) >= 0.5:  # solo si lo movió el usuario (la física guarda decimales)
                m.soc = float(soc)
            m.pv_w = float(self._num(self.v_pv, m.pv_w))
            m.carga_w = float(self._num(self.v_carga, m.carga_w))
            m.temp_c = float(self._num(self.v_temp, m.temp_c))
            m.vbat_auto = bool(self.v_vbat_auto.get())
            m.vbat_manual = float(self._num(self.v_vbat, m.vbat_manual))
            texto = self.v_estado.get()
            m.estado = next((k for k, t in TXT_ESTADO.items() if t == texto), m.estado)
            try:
                m.fallo = max(0, min(65535, int(self.v_fallo.get().split("·")[0].strip() or 0)))
            except ValueError:
                pass
            m.fisica = bool(self.v_fisica.get())
            m.velocidad = VELOCIDADES.get(self.v_vel.get(), m.velocidad)
            m.invertir_signo_ibat = bool(self.v_invertir.get())
            m.capacidad_kwh = max(0.1, float(self._num(self.v_cap, m.capacidad_kwh)))
            m.cargador_red_w = max(0.0, float(self._num(self.v_cargador, m.cargador_red_w)))
            self.inv.actualizar()
        com.desconectado = bool(self.v_desc.get())
        com.perdidas_pct = float(self._num(self.v_perd, com.perdidas_pct))
        com.crc_malo_pct = float(self._num(self.v_crcm, com.crc_malo_pct))
        com.retraso_ms = int(self._num(self.v_retraso, com.retraso_ms))
        com.bloque_max = max(1, int(self._num(self.v_bloque, com.bloque_max)))
        com.esclavo = int(self._num(self.v_esclavo, com.esclavo)) & 0xFF
        com.dir_respuesta = int(self._num(self.v_dir, com.dir_respuesta)) & 0xFF
        com.si_bloque_grande = next((k for k, t in OPC_BLOQUE.items() if t == self.v_si_bloque.get()),
                                    com.si_bloque_grande)
        self.e_vbat.configure(state="disabled" if m.vbat_auto else "normal")
        self._pintar_red()
        self._pintar_lecturas()

    def _pintar_red(self):
        if self.v_red.get():
            self.b_red.configure(text="⚡  Hay red", bg=COL["g1"], activebackground="#15803d")
        else:
            self.b_red.configure(text="Apagón  ·  sin red", bg=COL["r1"], activebackground="#b91c1c")

    # -- prueba guiada -----------------------------------------------------------------------------------------
    def _ir_a_paso(self, i):
        if not 0 <= i < len(PASOS):
            return
        self.paso = i
        aplicar_paso(self.inv, self.com, i)
        self._refrescar_mandos()
        self._pintar_paso()

    def _pintar_paso(self):
        if self.paso < 0:
            self.p_num.configure(text="Sin empezar")
            self.p_tit.configure(text="Comprueba que la web lee bien al inversor")
            self.p_hacer.configure(text="Conecta el puerto, abre la web en el móvil y toca «Inversor» (abajo). "
                                        "Luego pulsa «Empezar».")
            self.p_nota.configure(text="También puedes mover los mandos a tu gusto: la tarjeta del centro dice "
                                       "siempre lo que debe salir en la web.")
            self.b_sig.configure(text="Empezar ▶")
            self.b_ant.configure(state="disabled")
            return
        p = PASOS[self.paso]
        self.p_num.configure(text=f"Paso {self.paso + 1} de {len(PASOS)}")
        self.p_tit.configure(text=p["titulo"])
        self.p_hacer.configure(text="En el simulador: " + p["hacer"])
        self.p_nota.configure(text="".join(ch for ch in p["nota"] if ord(ch) <= 0xFFFF))  # Tk no pinta emojis
        self.b_ant.configure(state="normal" if self.paso > 0 else "disabled")
        ultimo = self.paso == len(PASOS) - 1
        self.b_sig.configure(text="Terminado ✓" if ultimo else "Siguiente ▶", state="disabled" if ultimo else "normal")

    # -- acciones ----------------------------------------------------------------------------------------------
    def _buscar_puertos(self):
        puertos = listar_puertos()
        self.cb_puerto.configure(values=[f"{d} — {desc}" for d, desc in puertos])
        if not self.v_puerto.get() and puertos:
            ch340 = [p for p in puertos if "CH34" in p[1].upper()]
            d, desc = (ch340 or puertos)[0]
            self.v_puerto.set(f"{d} — {desc}")

    def _conectar(self):
        if self.sim.conectado:
            self.sim.desconectar()
            self._estado_conexion()
            return
        nombre = self.v_puerto.get().split("—")[0].strip()
        if not nombre:
            messagebox.showwarning("Puerto", "Elige un puerto COM.")
            return
        try:
            self.sim.conectar(nombre, int(self.v_baud.get()))
        except Exception as e:
            messagebox.showerror("No se pudo abrir el puerto", str(e))
        self._estado_conexion()

    def _estado_conexion(self):
        if self.sim.conectado:
            self.b_conectar.configure(text="Desconectar")
            self.l_estado.configure(text=f"● Conectado a {self.sim.puerto.port}", fg=COL["g1"])
        else:
            self.b_conectar.configure(text="Conectar")
            self.l_estado.configure(text="● Sin conectar", fg=COL["r1"])

    def _reiniciar(self):
        try:
            self.sim.reiniciar_esp32()
        except Exception as e:
            messagebox.showwarning("Reiniciar ESP32", str(e))

    def _escenario(self, clave):
        self.inv.escenario(clave)
        self._refrescar_mandos()

    def _restaurar(self):
        self.inv.restaurar()
        self._refrescar_mandos()

    def _guardar_perfil(self):
        ruta = filedialog.asksaveasfilename(defaultextension=".json", filetypes=[("Perfil", "*.json")],
                                            initialdir=AQUI, title="Guardar perfil")
        if ruta:
            with open(ruta, "w", encoding="utf-8") as f:
                json.dump(perfil_a_dict(self.inv, self.com), f, ensure_ascii=False, indent=2)

    def _cargar_perfil(self):
        ruta = filedialog.askopenfilename(filetypes=[("Perfil", "*.json")], initialdir=AQUI, title="Cargar perfil")
        if not ruta:
            return
        try:
            with open(ruta, encoding="utf-8") as f:
                aplicar_perfil(json.load(f), self.inv, self.com)
        except Exception as e:
            messagebox.showerror("Perfil", f"No se pudo cargar: {e}")
        self._refrescar_mandos()

    def _guardar_log(self):
        ruta = filedialog.asksaveasfilename(defaultextension=".log", filetypes=[("Log", "*.log *.txt")],
                                            initialfile=time.strftime("esp32-%y%m%d-%H%M%S.log"),
                                            title="Guardar log del ESP32")
        if ruta:
            with open(ruta, "w", encoding="utf-8") as f:
                f.write(self.t_log.get("1.0", "end-1c"))

    @staticmethod
    def _limpiar(t):
        t.delete("1.0", "end")

    def _avisar_escritura(self, res: Resultado):
        self.l_aviso.configure(text=f"¡ESCRITURA RECIBIDA!  {res.texto.split(' → ')[0]}   "
                                    f"(RX {hexa(res.peticion)})  —  LoadPilot nunca debe escribir en el inversor.")
        self.f_aviso.grid()
        self.r.bell()

    @staticmethod
    def _recortar(t):
        lineas = int(t.index("end-1c").split(".")[0])
        if lineas > MAX_LINEAS:
            t.delete("1.0", f"{lineas - MAX_LINEAS}.0")

    # -- bucle ---------------------------------------------------------------------------------------------------
    def _tic(self):
        try:
            self._eventos()
            ahora = time.monotonic()
            if ahora - self._t_fisica >= 0.25:
                self.inv.paso(ahora - self._t_fisica)
                self._t_fisica = ahora
                self._pintar_lecturas()
                if self.archivo:
                    w = lectura_web(self.inv, self.com)
                    self.archivo.estado(f"{w['linea']} · SOC {w['soc']}" + (f" · {w['sub']}" if w['sub'] else ""))
        finally:
            self.r.after(100, self._tic)

    def _eventos(self):
        log = []
        for _ in range(2000):
            try:
                ev = self.sim.eventos.get_nowait()
            except queue.Empty:
                break
            if ev[0] == "log":
                log.append(self.texto_log.texto(ev[1]))
            elif ev[0] == "trafico":
                _, t, res = ev
                if res.escritura:
                    self._avisar_escritura(res)
                if not self.v_pausa.get():
                    tag = ("esc" if res.escritura else "crc" if res.crc_malo else
                           "exc" if res.tipo == "excepcion" else "" if res.tipo == "ok" else "sin")
                    self.t_trafico.insert("end", linea_trafico(t, res) + "\n", tag)
                    self._recortar(self.t_trafico)
                    self.t_trafico.see("end")
            elif ev[0] == "error":
                self.sim.desconectar()
                self._estado_conexion()
                self.l_estado.configure(text="● " + ev[1], fg=COL["r1"])
            elif ev[0] == "desconectado":
                self._estado_conexion()
        if log:
            if self.archivo:
                self.archivo.texto("".join(log))
            self.t_log.insert("end", "".join(log))
            self._recortar(self.t_log)
            if self.v_auto.get():
                self.t_log.see("end")

    def _pintar_pila(self, w):
        """La pila de la web: borde verde con red, rojo sin red, gris sin datos; relleno = SOC."""
        cv = self.cv
        cv.delete("all")
        color, relleno = ((COL["gris"], COL["grf"]) if w["sin_datos"] else
                          (COL["g1"], COL["gf"]) if w["red"] else (COL["r1"], COL["rf"]))
        _redondeado(cv, 36, 2, 64, 12, 4, fill=color)
        _redondeado(cv, 8, 10, 92, 136, 20, fill=COL["card"], outline=color, width=3)
        if not w["sin_datos"]:
            soc = max(0, min(100, int(w["soc"].split()[0])))
            alto = 118 * soc / 100
            if alto > 2:
                _redondeado(cv, 13, 131 - alto, 87, 131, 14, fill=relleno, outline="")
        cv.create_text(50, 74, text=w["soc"].replace(" ", ""), font=(LETRA, 20), fill=COL["tx"])

    def _pintar_lecturas(self):
        with self.inv.lock:
            banco = dict(self.inv.banco)
            c = dict(self.inv.calc)
            soc = self.inv.m.soc
        for reg, l in self.l_regs.items():
            l.configure(text=texto_valor(reg, banco.get(reg, 0)))
        p = c.get("p_bat", 0)
        estado = "cargando" if p > 1 else "descargando" if p < -1 else "en reposo"
        extra = " · ¡sin salida, batería vacía!" if c.get("sin_salida") else ""
        self.l_bat.configure(text=f"{c.get('vbat', 0):.1f} V · {c.get('i_bat', 0):+.1f} A · {estado} "
                                  f"({p:+.0f} W){extra}")
        if int(soc + 0.5) != self._soc_mostrado:  # la física movió el SOC
            self._sinc = True
            try:
                self._soc_mostrado = int(soc + 0.5)
                self.v_soc.set(self._soc_mostrado)
            finally:
                self._sinc = False

        w = lectura_web(self.inv, self.com)
        self._pintar_pila(w)
        self.w_linea.configure(text=w["linea"], fg=COL["mu2"] if w["sin_datos"] else
                               COL["g1"] if w["red"] else COL["r1"])
        self.w_sub.configure(text=w["sub"])
        if w["avisos"]:
            self.w_aviso.configure(text="\n".join(w["avisos"]))
            self.w_aviso.pack(anchor="w", fill="x", pady=(8, 0))
        else:
            self.w_aviso.pack_forget()
        for i, (k, v) in enumerate(self.w_kv):
            fila = w["filas"][i] if i < len(w["filas"]) else ("", "")
            k.configure(text=fila[0])
            v.configure(text=fila[1])

        k = self.sim.esclavo.cont
        self.l_cont.configure(text=(f"peticiones {k['peticiones']} · ok {k['respuestas']} · excepciones "
                                    f"{k['excepciones']} · ignoradas {k['ignoradas']} · perdidas {k['perdidas']} · "
                                    f"CRC malo {k['crc_malo']} · escrituras {k['escrituras']}"))
        self.l_bytes_log.configure(text=f"{self.sim.bytes_log} bytes de log")

    def _cerrar(self):
        self.sim.desconectar()
        if self.archivo:
            self.archivo.cerrar()
        self.r.destroy()


# ---------------------------------------------------------------------------------------------------------------
# Sin ventana
# ---------------------------------------------------------------------------------------------------------------


def modo_sin_ventana(sim: Simulador, puerto: str, baud: int, duracion: float) -> int:
    try:
        sim.conectar(puerto, baud)
    except Exception as e:
        print(f"No se pudo abrir {puerto}: {e}", file=sys.stderr)
        return 2
    m = sim.inv.m
    print(f"Simulador SRNE en {puerto} a {baud} bd. Red {'SÍ' if m.red else 'NO'}, SOC {m.soc:.0f} %, "
          f"FV {m.pv_w:.0f} W, consumo {m.carga_w:.0f} W, fallo {m.fallo}. Ctrl+C para salir.", flush=True)
    texto = TextoLog()
    archivo = ArchivoLog()
    print(f"El log se guarda en {archivo.ruta}", flush=True)
    inicio = t_ant = time.monotonic()
    escrituras = 0
    try:
        while duracion <= 0 or time.monotonic() - inicio < duracion:
            try:
                ev = sim.eventos.get(timeout=0.1)
            except queue.Empty:
                ev = None
            if ev is not None:
                if ev[0] == "log":
                    t = texto.texto(ev[1])
                    archivo.texto(t)
                    sys.stdout.write(t)
                elif ev[0] == "trafico":
                    res = ev[2]
                    escrituras += res.escritura
                    marca = "!!! ESCRITURA " if res.escritura else ""
                    sys.stdout.write("\n[modbus] " + marca + linea_trafico(ev[1], res) + "\n")
                elif ev[0] in ("error", "desconectado"):
                    print(f"\n[simulador] {ev[1] or 'puerto cerrado'}", file=sys.stderr)
                    return 3
                sys.stdout.flush()
            ahora = time.monotonic()
            if ahora - t_ant >= 0.25:
                sim.inv.paso(ahora - t_ant)
                t_ant = ahora
    except KeyboardInterrupt:
        pass
    finally:
        sim.desconectar()
        archivo.cerrar()
        print(f"\n[simulador] contadores: {sim.esclavo.cont}")
    return 1 if escrituras else 0


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Simulador del inversor SRNE SPI-10K-UP para LoadPilot.")
    p.add_argument("--headless", action="store_true", help="sin ventana: imprime el log y el tráfico")
    p.add_argument("--port", help="puerto serie, p. ej. COM5")
    p.add_argument("--baud", type=int, default=115200, help="baudios del enlace con el ESP32 (115200)")
    p.add_argument("--scenario", help=f"escenario inicial: {', '.join(ESCENARIOS)}")
    p.add_argument("--perfil", help="perfil JSON guardado desde la ventana")
    p.add_argument("--fisica", action="store_true", help="activar la física (SOC según FV - consumo)")
    p.add_argument("--velocidad", type=int, default=None, help="multiplicador del tiempo (1, 60, 600)")
    p.add_argument("--duracion", type=float, default=0, help="segundos antes de salir (0 = hasta Ctrl+C)")
    p.add_argument("--listar-puertos", action="store_true", help="lista los puertos serie y sale")
    p.add_argument("--prueba", action="store_true", help="imprime la prueba guiada (PRUEBA.md) y sale")
    a = p.parse_args(argv)

    if a.prueba:
        sys.stdout.reconfigure(encoding="utf-8")
        print(prueba_markdown())
        return 0

    if a.listar_puertos:
        for d, desc in listar_puertos():
            print(f"{d}\t{desc}")
        return 0

    sim = Simulador()
    if a.perfil:
        with open(a.perfil, encoding="utf-8") as f:
            aplicar_perfil(json.load(f), sim.inv, sim.esclavo.com)
    if a.scenario:
        try:
            sim.inv.escenario(a.scenario)
        except KeyError as e:
            p.error(str(e.args[0]))
    if a.fisica:
        sim.inv.m.fisica = True
    if a.velocidad:
        sim.inv.m.velocidad = a.velocidad
    sim.inv.actualizar()

    if a.headless:
        if not sys.stdout.isatty():  # redirigido a archivo: UTF-8 para que "→" y "ñ" no rompan
            try:
                sys.stdout.reconfigure(encoding="utf-8", errors="replace")
            except AttributeError:
                pass
        if not a.port:
            p.error("--headless necesita --port (usa --listar-puertos para verlos)")
        return modo_sin_ventana(sim, a.port, a.baud, a.duracion)

    if tk is None:
        print("Este Python no tiene tkinter; usa --headless.", file=sys.stderr)
        return 2
    nitidez_windows()
    raiz = tk.Tk()
    Ventana(raiz, sim, a.port, a.baud)
    raiz.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
