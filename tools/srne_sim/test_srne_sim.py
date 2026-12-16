"""Pruebas del simulador SRNE (motor, sin ventana ni puerto serie).

    python -m pytest tools/srne_sim
"""

import json
import os
import random

import pytest

import srne_sim as s


@pytest.fixture
def inv():
    return s.Inversor()


@pytest.fixture
def esclavo(inv):
    return s.EsclavoModbus(inv, s.Comunicacion(), rng=random.Random(1))


def pet(esclavo_id, fc, reg, n):
    return s.con_crc(bytes((esclavo_id, fc, reg >> 8, reg & 0xFF, n >> 8, n & 0xFF)))


# -- CRC --------------------------------------------------------------------------------------------------------

def test_crc_trama_real():
    assert s.crc16(bytes.fromhex("ff0301000001")) == 0x2890
    assert s.con_crc(bytes.fromhex("ff0301000001")) == bytes.fromhex("ff03010000019028")
    assert s.crc_ok(bytes.fromhex("02030200 63bc6d".replace(" ", "")))
    assert not s.crc_ok(bytes.fromhex("0203020063bc6e"))


def test_crc_vector_conocido():
    assert s.crc16(b"123456789") == 0x4B37  # CRC-16/MODBUS de referencia


# -- Trama real de la visita ------------------------------------------------------------------------------------

def test_trama_real_byte_a_byte_con_el_volcado(esclavo):
    r = esclavo.atender(bytes.fromhex("ff03010000019028"))
    assert r.tipo == "ok"
    assert r.respuesta == bytes.fromhex("0203020063bc6d")


def test_trama_real_tras_mover_el_soc(inv, esclavo):
    inv.m.soc = 40
    inv.actualizar()
    assert esclavo.atender(bytes.fromhex("ff03010000019028")).respuesta != bytes.fromhex("0203020063bc6d")
    inv.m.soc = 99
    inv.actualizar()
    assert esclavo.atender(bytes.fromhex("ff03010000019028")).respuesta == bytes.fromhex("0203020063bc6d")


def test_volcado_conserva_identidad(inv):
    serie = "".join(chr(inv.banco[r] & 0xFF) for r in range(0x0035, 0x0049)).rstrip("\0")
    assert serie == "SR-2507290046-301680"
    assert [inv.banco[r] for r in range(0x0014, 0x0018)] == [820, 106, 300, 305]
    assert inv.banco[0xE001] == 1400  # ajustes E0xx intactos


def test_valores_iniciales_como_el_volcado(inv):
    b = inv.banco
    assert b[s.R_SOC] == 99
    assert b[s.R_VBAT] == 542
    assert b[s.R_PV_W] == 2067
    assert b[s.R_CARGA_W] == 2412
    assert b[s.R_ESTADO] == 2        # con red el real marcó 2
    assert b[s.R_EST_CARGA] == 2
    assert b[s.R_RED_V] == 1213
    assert b[s.R_TEMP1] == 454 and b[s.R_TEMP2] == 433 and b[s.R_TEMP3] == 402
    assert abs(b[s.R_CARGA_PCT] - 51) <= 1


# -- Esclavo y excepciones --------------------------------------------------------------------------------------

def test_solo_contesta_al_esclavo_255(esclavo):
    for otro in (1, 2):
        r = esclavo.atender(pet(otro, 3, 0x0100, 1))
        assert r.respuesta is None and r.tipo == "ignorada"
    assert esclavo.cont["ignoradas"] == 2


def test_direcciones_configurables(esclavo):
    esclavo.com.esclavo = 1
    esclavo.com.dir_respuesta = 1
    r = esclavo.atender(pet(1, 3, 0x0100, 1))
    assert r.respuesta[:5] == bytes((1, 3, 2, 0, 99)) and s.crc_ok(r.respuesta)


def test_funcion_04_igual_que_03(esclavo):
    r = esclavo.atender(pet(255, 4, 0x0100, 1))
    assert r.respuesta[:5] == bytes((2, 4, 2, 0, 99))


def test_registro_inexistente_excepcion_02(esclavo):
    r = esclavo.atender(pet(255, 3, 0x0300, 1))
    assert r.tipo == "excepcion"
    assert r.respuesta == s.con_crc(bytes((0x02, 0x83, 0x02)))


def test_bloque_mayor_que_el_maximo(esclavo):
    r = esclavo.atender(pet(255, 3, 0x0100, 2))
    assert r.respuesta == s.con_crc(bytes((0x02, 0x83, 0x02)))
    esclavo.com.si_bloque_grande = "exc03"
    assert esclavo.atender(pet(255, 3, 0x0100, 2)).respuesta[2] == 3
    esclavo.com.si_bloque_grande = "silencio"
    assert esclavo.atender(pet(255, 3, 0x0100, 2)).respuesta is None


def test_bloque_permitido(esclavo):
    esclavo.com.bloque_max = 4
    r = esclavo.atender(pet(255, 3, 0x0100, 4))
    assert r.respuesta[:3] == bytes((2, 3, 8))
    assert r.respuesta[3:5] == bytes((0, 99)) and r.respuesta[5:7] == (542).to_bytes(2, "big")
    assert s.crc_ok(r.respuesta)
    # un bloque que cruza un hueco del mapa → excepción 02
    assert esclavo.atender(pet(255, 3, 0x0110, 4)).respuesta[2] == 2


def test_escrituras_excepcion_01_y_aviso(esclavo):
    r = esclavo.atender(s.con_crc(bytes.fromhex("ff06e0010064")))
    assert r.escritura and r.tipo == "excepcion"
    assert r.respuesta == s.con_crc(bytes((0x02, 0x86, 0x01)))
    r = esclavo.atender(s.con_crc(bytes.fromhex("ff10e00100020400010002")))
    assert r.escritura and r.respuesta == s.con_crc(bytes((0x02, 0x90, 0x01)))
    assert esclavo.cont["escrituras"] == 2


def test_inversor_no_cambia_con_escrituras(inv, esclavo):
    antes = dict(inv.banco)
    esclavo.atender(s.con_crc(bytes.fromhex("ff0601000000")))
    assert inv.banco == antes


def test_desconectado_perdidas_y_crc_malo(esclavo):
    esclavo.com.desconectado = True
    assert esclavo.atender(pet(255, 3, 0x0100, 1)).respuesta is None
    esclavo.com.desconectado = False
    esclavo.com.perdidas_pct = 100
    assert esclavo.atender(pet(255, 3, 0x0100, 1)).tipo == "perdida"
    esclavo.com.perdidas_pct = 0
    esclavo.com.crc_malo_pct = 100
    r = esclavo.atender(pet(255, 3, 0x0100, 1))
    assert r.crc_malo and not s.crc_ok(r.respuesta)
    assert r.respuesta[:5] == bytes((2, 3, 2, 0, 99))


def test_perdidas_aproximadas():
    e = s.EsclavoModbus(s.Inversor(), s.Comunicacion(perdidas_pct=30), rng=random.Random(7))
    perdidas = sum(e.atender(pet(255, 3, 0x0100, 1)).respuesta is None for _ in range(1000))
    assert 230 < perdidas < 370


# -- Tiempos a 9600 bd ------------------------------------------------------------------------------------------

def test_tiempo_como_a_9600():
    # enlace a 9600: solo queda el silencio de 3,5 caracteres
    assert s.espera_respuesta_s(8, 7, 9600) == pytest.approx(3.5 * 10 / 9600)
    # enlace rápido: hay que esperar casi toda la trama a 9600
    rapido = s.espera_respuesta_s(8, 7, 115200)
    assert rapido == pytest.approx((8 + 3.5 + 7) * 10 / 9600 - 15 * 10 / 115200)
    assert s.espera_respuesta_s(8, 7, 115200, retraso_ms=100) == pytest.approx(rapido + 0.1)


# -- Separador log / Modbus -------------------------------------------------------------------------------------

REAL = bytes.fromhex("ff03010000019028")


def eventos_juntos(evs):
    """Junta los trozos de log seguidos para comparar sin depender de dónde se cortó."""
    salida = []
    for tipo, b in evs:
        if salida and tipo == "log" and salida[-1][0] == "log":
            salida[-1] = ("log", salida[-1][1] + b)
        else:
            salida.append((tipo, b))
    return salida


def test_separa_log_y_peticion():
    sep = s.SeparadorTramas()
    evs = sep.alimentar(b"[I] arranque\r\n" + REAL + b"[I] SOC=99\r\n", 0)
    evs += sep.vaciar_si_inactivo(1)
    assert eventos_juntos(evs) == [("log", b"[I] arranque\r\n"), ("modbus", REAL), ("log", b"[I] SOC=99\r\n")]


def test_peticion_partida_en_varios_trozos():
    sep = s.SeparadorTramas()
    datos = b"hola\n" + REAL + b"fin\n" + REAL
    evs = []
    for i, b in enumerate(datos):
        evs += sep.alimentar(bytes((b,)), i * 0.001)
    evs += sep.vaciar_si_inactivo(10)
    assert eventos_juntos(evs) == [("log", b"hola\n"), ("modbus", REAL), ("log", b"fin\n"), ("modbus", REAL)]


def test_peticiones_seguidas_y_escrituras():
    sep = s.SeparadorTramas()
    fc10 = s.con_crc(bytes.fromhex("ff10e00100020400010002"))
    fc06 = s.con_crc(bytes.fromhex("ff06e0010064"))
    evs = sep.alimentar(REAL + REAL + fc10 + b"x" + fc06, 0)
    assert eventos_juntos(evs) == [("modbus", REAL), ("modbus", REAL), ("modbus", fc10), ("log", b"x"),
                                   ("modbus", fc06)]


def test_crc_malo_es_log():
    sep = s.SeparadorTramas()
    malo = REAL[:-1] + b"\x00"
    evs = sep.alimentar(malo + b"\n", 0) + sep.vaciar_si_inactivo(1)
    assert eventos_juntos(evs) == [("log", malo + b"\n")]


def test_texto_al_azar_no_da_falsos_positivos():
    rng = random.Random(3)
    letras = bytes(range(0x20, 0x7F)) + b"\r\n\t"
    texto = bytes(rng.choice(letras) for _ in range(50000))
    sep = s.SeparadorTramas()
    evs = []
    for i in range(0, len(texto), 37):
        evs += sep.alimentar(texto[i:i + 37], 0)
    evs += sep.vaciar_si_inactivo(1)
    assert all(t == "log" for t, _ in evs)
    assert b"".join(b for _, b in evs) == texto


def test_no_retiene_texto_mas_de_lo_necesario():
    sep = s.SeparadorTramas()
    evs = sep.alimentar(b"linea completa\n", 0)
    # como mucho se guarda el último byte por si empieza una petición
    assert len(b"".join(b for _, b in evs)) >= len(b"linea completa\n") - 1
    assert sep.vaciar_si_inactivo(0.01) == []
    assert sep.vaciar_si_inactivo(0.06) != [] or not sep.buf


def test_texto_log_utf8_partido():
    t = s.TextoLog()
    datos = "Batería ñ\r\n".encode()
    assert t.texto(datos[:4]) + t.texto(datos[4:]) == "Batería ñ\n"


# -- Codificación -----------------------------------------------------------------------------------------------

def test_apagon(inv):
    inv.escenario("apagon")
    b = inv.banco
    assert b[s.R_RED_V] == 0 and b[s.R_RED_HZ] == 0
    assert b[s.R_ESTADO] == 5
    assert b[s.R_SAL_V] > 1000


def test_estado_automatico_y_fijo(inv):
    inv.m.estado = "auto_srne"
    inv.actualizar()
    assert inv.banco[s.R_ESTADO] == 4
    inv.m.estado = "7"
    inv.actualizar()
    assert inv.banco[s.R_ESTADO] == 7
    inv.m.fallo = 20
    inv.actualizar()
    assert inv.banco[s.R_ESTADO] == 10 and inv.banco[s.R_FALLO] == 20


def test_corriente_con_signo(inv):
    inv.m.red = False
    inv.m.pv_w, inv.m.carga_w, inv.m.soc = 0, 2000, 50
    inv.actualizar()
    raw = inv.banco[s.R_IBAT]
    assert raw > 0x8000  # descarga → negativo en complemento a dos
    assert s.s16(raw) == round(-2000 / s.tension_lfp(50) * 10)
    inv.m.invertir_signo_ibat = True
    inv.actualizar()
    assert s.s16(inv.banco[s.R_IBAT]) > 0


def test_temperatura_negativa(inv):
    inv.m.temp_c = -5
    inv.actualizar()
    assert s.s16(inv.banco[s.R_TEMP1]) == -50


def test_sobrecarga(inv):
    inv.escenario("Sobrecarga")
    assert inv.banco[s.R_CARGA_PCT] > 100
    assert inv.banco[s.R_CARGA_VA] > inv.banco[s.R_CARGA_W]


def test_fv_a_cero_de_noche(inv):
    inv.escenario("noche")
    assert inv.banco[s.R_PV_W] == 0 and inv.banco[s.R_PV_V] == 0 and inv.banco[s.R_PV_A] == 0


def test_todos_los_escenarios(inv):
    for clave, (nombre, _) in s.ESCENARIOS.items():
        inv.escenario(nombre)
        inv.escenario(clave)
    with pytest.raises(KeyError):
        inv.escenario("terremoto")


# -- Física -----------------------------------------------------------------------------------------------------

def test_curva_16s():
    assert s.tension_lfp(99) == pytest.approx(54.2)
    v = [s.tension_lfp(x) for x in range(0, 101, 5)]
    assert v == sorted(v)
    assert 44 < s.tension_lfp(0) < 46 and 54 < s.tension_lfp(100) < 55


def test_soc_baja_de_noche_sin_red(inv):
    inv.m.fisica = True
    inv.escenario("apagon")
    inv.m.soc, inv.m.pv_w, inv.m.carga_w, inv.m.capacidad_kwh = 50, 0, 1024, 10.24
    inv.paso(3600)  # una hora
    assert inv.m.soc == pytest.approx(40, abs=0.01)
    assert inv.banco[s.R_SOC] == 40


def test_soc_sube_con_sol(inv):
    inv.m.fisica = True
    inv.m.red, inv.m.soc, inv.m.pv_w, inv.m.carga_w = False, 50, 3000, 1000
    inv.actualizar()
    v0 = inv.banco[s.R_VBAT]
    inv.paso(600)
    assert inv.m.soc > 50
    assert inv.banco[s.R_VBAT] >= v0


def test_la_red_carga_la_bateria(inv):
    inv.m.fisica = True
    inv.m.red, inv.m.soc, inv.m.pv_w, inv.m.carga_w, inv.m.cargador_red_w = True, 30, 0, 2000, 1500
    inv.actualizar()
    assert inv.calc["p_bat"] == pytest.approx(1500)
    assert s.s16(inv.banco[s.R_IBAT]) > 0
    inv.paso(60)
    assert inv.m.soc > 30


def test_velocidad_x60(inv):
    a, b = s.Inversor(), s.Inversor()
    for x, vel in ((a, 1), (b, 60)):
        x.m.fisica, x.m.velocidad = True, vel
        x.m.red, x.m.soc, x.m.pv_w, x.m.carga_w = False, 50, 0, 2000
        x.paso(10)
    assert (50 - b.m.soc) == pytest.approx(60 * (50 - a.m.soc), rel=1e-6)


def test_soc_entre_0_y_100(inv):
    inv.m.fisica, inv.m.velocidad = True, 600
    inv.m.red, inv.m.soc, inv.m.pv_w, inv.m.carga_w = False, 2, 0, 8000
    for _ in range(100):
        inv.paso(60)
    assert inv.m.soc == 0
    assert inv.calc["sin_salida"] and inv.banco[s.R_SAL_V] == 0
    inv.m.pv_w, inv.m.carga_w = 9000, 0
    for _ in range(500):
        inv.paso(60)
    assert 99.5 <= inv.m.soc <= 100


def test_sin_fisica_el_soc_no_se_mueve(inv):
    inv.m.red, inv.m.carga_w, inv.m.pv_w = False, 5000, 0
    inv.paso(3600)
    assert inv.m.soc == 99


def test_vbat_manual(inv):
    inv.m.vbat_auto, inv.m.vbat_manual = False, 47.3
    inv.actualizar()
    assert inv.banco[s.R_VBAT] == 473


# -- Perfiles ---------------------------------------------------------------------------------------------------

def test_perfil_ida_y_vuelta(inv):
    com = s.Comunicacion(bloque_max=8, perdidas_pct=12.5)
    inv.escenario("bateria_baja")
    d = json.loads(json.dumps(s.perfil_a_dict(inv, com)))
    otro, com2 = s.Inversor(), s.Comunicacion()
    s.aplicar_perfil(d, otro, com2)
    assert otro.m == inv.m and com2 == com
    assert otro.banco[s.R_SOC] == 12


def test_restaurar_vuelve_al_volcado(inv):
    inv.escenario("fallo")
    inv.restaurar()
    assert inv.banco == s.Inversor().banco


# -- De punta a punta, con un puerto falso -----------------------------------------------------------------------

class PuertoFalso:
    """Imita lo justo de serial.Serial: lo que 'manda el ESP32' se lee, lo que contesta el simulador se guarda."""

    def __init__(self, entrada: bytes):
        self.entrada = bytearray(entrada)
        self.salida = bytearray()
        self.is_open = True
        self.port = "FALSO"

    @property
    def in_waiting(self):
        return len(self.entrada)

    def read(self, n):
        import time
        if not self.entrada:
            time.sleep(0.005)
            return b""
        trozo = bytes(self.entrada[:n])
        del self.entrada[:n]
        return trozo

    def write(self, datos):
        self.salida += datos

    def close(self):
        self.is_open = False


def test_simulador_de_punta_a_punta():
    import threading
    import time
    sim = s.Simulador()
    sim.puerto = PuertoFalso(b"[I] LoadPilot\r\n" + REAL + b"[I] SOC 99 %\r\n" + s.con_crc(bytes.fromhex("ff06e0010064")))
    sim.baud = 115200
    hilo = threading.Thread(target=sim._bucle, daemon=True)
    hilo.start()
    time.sleep(0.3)
    sim._parar.set()
    hilo.join(1)
    assert bytes(sim.puerto.salida) == bytes.fromhex("0203020063bc6d") + s.con_crc(bytes((0x02, 0x86, 0x01)))
    eventos = []
    while not sim.eventos.empty():
        eventos.append(sim.eventos.get())
    log = b"".join(e[1] for e in eventos if e[0] == "log")
    assert log == b"[I] LoadPilot\r\n[I] SOC 99 %\r\n"
    trafico = [e[2] for e in eventos if e[0] == "trafico"]
    assert [r.escritura for r in trafico] == [False, True]


# -- prueba guiada ------------------------------------------------------------------------------------------------


def test_prueba_md_al_dia():
    with open(os.path.join(s.AQUI, "PRUEBA.md"), encoding="utf-8") as f:
        assert f.read().strip() == s.prueba_markdown().strip(), "regenera: srne_sim.py --prueba > PRUEBA.md"


def test_lectura_web_como_la_visita(inv):
    w = s.lectura_web(inv)
    filas = dict(w["filas"])
    assert w["soc"] == "99 %" and w["linea"].startswith("Con red")
    assert filas["Tensión de batería"] == "54.2 V" and filas["Modo"] == "BYPASS" and filas["Red"] == "Sí · 121 V"


def test_pasos_apagon_critica_fallo_y_sin_datos():
    inv, com = s.Inversor(), s.Comunicacion()
    por_titulo = {p["titulo"]: i for i, p in enumerate(s.PASOS)}
    s.aplicar_paso(inv, com, por_titulo["Apagón"])
    w = s.lectura_web(inv, com)
    assert w["linea"] == "Corte de red · usando batería" and dict(w["filas"])["Modo"] == "BATERIA"
    s.aplicar_paso(inv, com, por_titulo["Batería muy baja sin red"])
    assert s.lectura_web(inv, com)["avisos"]
    s.aplicar_paso(inv, com, por_titulo["Fallo del inversor"])
    f = dict(s.lectura_web(inv, com)["filas"])
    assert f["Modo"] == "FALLO" and f["Código de fallo"] == "20" and f["Temperatura"] == "88 °C"
    s.aplicar_paso(inv, com, por_titulo["Se corta la comunicación"])
    assert s.lectura_web(inv, com)["sin_datos"]
    s.aplicar_paso(inv, com, por_titulo["Vuelve la comunicación"])
    assert not com.desconectado and not inv.m.fisica


def test_redondeo_como_la_web():
    assert s.redondeo_web(2.5) == "3" and s.redondeo_web(-0.25, 1) == "-0.3" and s.redondeo_web(-0.04, 1) == "0.0"


def test_archivo_log_hora_por_linea_y_cambios_del_simulador(tmp_path):
    a = s.ArchivoLog(str(tmp_path))
    a.texto("SOC=80% bat=")
    a.texto("52.1V\n# inversor OK\nmedia")
    a.estado("Con red · SOC 80 %")
    a.estado("Con red · SOC 80 %")  # sin cambios: no se repite
    a.cerrar()
    lineas = open(a.ruta, encoding="utf-8").read().splitlines()
    assert [l[9:] for l in lineas] == ["SOC=80% bat=52.1V", "# inversor OK", "## sim · Con red · SOC 80 %", "media"]
    assert all(l[2] == ":" and l[5] == ":" for l in lineas)
