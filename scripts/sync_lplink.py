"""Copia el protocolo ESP-NOW compartido (ADR 0019) de LoadPilot a SmartRele, o comprueba que son iguales.

    python scripts/sync_lplink.py ../smartrele            copia y actualiza firmware/lib/lplink/SOURCE
    python scripts/sync_lplink.py ../smartrele --check    solo compara (sale con 1 si difieren)

El protocolo se edita SOLO en LoadPilot (lib/core), donde está probado (test_espnow); SmartRele lleva una copia.
"""
import hashlib
import pathlib
import re
import sys

FILES = ["Sha256", "RelayProto", "FwInfo", "RelayEndpoint", "StaPolicy"]
HEADERS = ["Text"]  # solo .h
ROOT = pathlib.Path(__file__).resolve().parent.parent


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    dest = pathlib.Path(sys.argv[1]) / "firmware" / "lib" / "lplink"
    check = "--check" in sys.argv
    version = re.search(r'LOADPILOT_VERSION=\\"([^\\"]+)', (ROOT / "platformio.ini").read_text()).group(1)
    lines, differ = [f"Copia de LoadPilot {version} (lib/core). No editar aquí: ver scripts/sync_lplink.py en LoadPilot."], False
    for name, exts in [(f, (".h", ".cpp")) for f in FILES] + [(h, (".h",)) for h in HEADERS]:
        for ext in exts:
            src = ROOT / "lib" / "core" / (name + ext)
            dst = dest / (name + ext)
            data = src.read_bytes()
            if not dst.exists() or dst.read_bytes() != data:
                differ = True
                print(("DIFIERE " if check else "copiado ") + dst.name)
                if not check:
                    dest.mkdir(parents=True, exist_ok=True)
                    dst.write_bytes(data)
            lines.append(f"{hashlib.sha256(data).hexdigest()}  {name + ext}")
    if not check:
        (dest / "SOURCE").write_text("\n".join(lines) + "\n")
    print("iguales" if not differ else ("difieren" if check else "sincronizado"))
    return 1 if (check and differ) else 0


if __name__ == "__main__":
    sys.exit(main())
