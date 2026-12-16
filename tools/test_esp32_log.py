import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import esp32_log as e  # noqa: E402


def test_lineas_con_utf8_partido_y_crlf():
    l = e.Lineas()
    assert l.alimentar(b"SOC=99% bater\xc3") == []
    assert l.alimentar(b"\xada\r\n# en marcha\r\nmedia") == ["SOC=99% batería", "# en marcha"]
    assert l.vaciar() == ["media"] and l.vaciar() == []


def test_clasificar():
    assert e.clasificar("assert failed: udp_new_ip_type") == "!!"
    assert e.clasificar("Backtrace: 0x40377145:0x3fcae3c0") == "!!"
    assert e.clasificar("rst:0xc (RTC_SW_CPU_RST),boot:0x8") == "!!"
    assert e.clasificar("rst:0x1 (POWERON),boot:0x8 (SPI_FAST_FLASH_BOOT)") == "  "  # enchufar no es un fallo
    assert e.clasificar("LOADPILOT-FW:esp32s3 · reinicio: reinicio pedido · arranques seguidos: 1") == "  "
    assert e.clasificar("LOADPILOT-FW:esp32s3:0.5.0 · reinicio: excepción") == "!!"
    assert e.clasificar("LOADPILOT-FW:esp32s3:0.5.0 · reinicio: encendido") == "  "
    assert e.clasificar("# USB: inversor conectado (1A86:7523)") == "! "
    assert e.clasificar("# inversor sin datos: última lectura 0 bytes") == "! "
    assert e.clasificar("SOC=99.0% (tensión 93%) bat=54.2V +9A") == "  "
