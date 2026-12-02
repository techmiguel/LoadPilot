# 0019 · Relés por ESP-NOW, sin depender del router

Estado: aceptada · 2026-11-29 · sustituye en parte a [0007](0007-reles-por-http.md) y [0008](0008-red-ap-sta.md)

**Contexto:** en casa el router está en la salida del inversor, pero puede reiniciarse o fallar, y el usuario no
quiere que el control de los relés dependa de ningún punto de acceso. Hay 1–2 relés a menos de 10 m. Por HTTP, cada
corte de Wi-Fi obliga a los relés a reasociarse y pedir IP, y cada petición puede bloquear el bucle hasta 4 s.

**Decisión:**
- **Protocolo propio sobre ESP-NOW** (`lib/core/RelayProto.h`, v1), compartido tal cual con SmartRele
  (`scripts/sync_lplink.py` lo copia a `firmware/lib/lplink`). Paquetes ≤ 250 bytes, little-endian.
- **Autenticación con la contraseña que ya existe:** cada paquete lleva 8 bytes de HMAC-SHA256 con una clave
  derivada de la contraseña de administrador del relé (la de "contraseña de los relés" en Ajustes → Conexión).
  Contra repeticiones: cada orden lleva el `rnonce` de un solo uso que dio el relé; cada respuesta repite el
  `mnonce` aleatorio del maestro. Un reintento de la misma orden (se perdió la respuesta) no la ejecuta dos veces:
  una rutina no vuelve a empezar.
- **Descubrimiento por nombre:** el relé se anuncia (Hello) con su nombre de equipo, su nombre y su IP; el maestro lo
  empareja con la configuración (`host` "smartrele-xxxxxx.local", la IP o el nombre). No hay que configurar MAC.
  Al arrancar, el maestro pregunta "¿quién está?" (Discover) para no esperar.
- **Canal:** manda el del router si el maestro está conectado; si no, el del AP del maestro. Un relé que deja de
  oír al maestro 75 s lo busca: en su canal si está atado a un router, o recorriendo 1–13 (~2 s) si no.
- **Router intermitente (`StaPolicy`):** si falta más de un minuto, maestro y relés dejan de buscarlo en bucle
  (cada búsqueda salta de canal y no se oiría ESP-NOW). Escuchan solo su canal una vez por minuto (~0,1 s) y se
  reconectan en cuanto aparece; cada 10 min, un intento completo por si cambió de canal.
- **Transición sin cortes (`RelayRouter`):** cada relé va por ESP-NOW en cuanto se anuncia y por HTTP mientras
  tanto. Un relé con firmware antiguo sigue funcionando. Un relé que ya habla ESP-NOW no cae a HTTP por un fallo
  suelto (cada intento HTTP puede bloquear segundos); sí si no se le oye en 10 min.
- **Reinicios de un relé** (corte de luz, OTA): se detectan por su `bootId` (ESP-NOW) o por su `uptime` (HTTP). No
  cuentan como cambio manual: se le reenvía la intención en cuanto se anuncia.

**Consecuencias:**
- La Wi-Fi propia del maestro queda para entrar a su web con el móvil sin router; los relés ya no la necesitan.
- SmartRele 1.4 solo abre su punto de acceso si nadie lo gestiona (sin red configurada, o sin red y sin maestro en
  5 min) o con una pulsación corta de SW1; y siempre en el canal actual.
- RAM: ~3 KB más en el D1 Mini (2 KB son de la librería ESP-NOW del SDK). Medir el heap en placa con Telegram
  conectado (`/log`, línea "resumen").
- Sin cifrado del contenido (solo autenticación): alguien cerca puede ver el estado de un relé, no cambiarlo.
- Pruebas: `test_espnow` (protocolo de punta a punta con radio simulada, pérdidas, canales, reinicios, repeticiones,
  contraseña distinta) y `test_stapolicy`. Lo que no se puede probar en PC (radio real, alcance, convivencia con el
  AP) se valida en el piloto (docs/PILOTO.md, V11–V15).
