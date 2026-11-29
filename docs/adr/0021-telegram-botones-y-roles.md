# 0021 · Telegram con botones y roles por chat

Estado: aceptada · 2026-11-29 · amplía [0011](0011-remoto-por-telegram.md)

**Contexto:** el usuario quiere ver todos los detalles y mandar los relés a mano "de forma muy simple e intuitiva",
y quizá dejar que otras personas solo miren.

**Decisión:**
- **Menús con botones que editan el mismo mensaje** (`lib/core/TelegramUi`, probado en PC): Inicio (estado + un botón
  por relé) → Relé (qué hace, por qué, qué viene, enlace y versión) → Encender / Apagar / Automático → ¿cuánto
  tiempo? (30 min … 8 h o "hasta que cambie la red", que caduca al cambiar la red por ADR 0018).
- Cualquier mensaje abre el menú. Las órdenes de texto (`/forzar`, `/liberar`, `/actualizar`) siguen valiendo.
- **Roles en la lista de chats** de Ajustes → Conexión: `123:admin, 456:control, 789:ver`. Sin rol = admin (como
  hasta ahora). `ver`: estado y avisos; `control`: + encender/apagar/automático; `admin`: + firmware.
- Consulta cada 5 s durante 2 min después de usarlo (los botones responden rápido) y cada 30 s el resto del tiempo.
- Textos fijos en flash (`TXT()`, `F()`): en el ESP8266 un literal ocupa RAM.

**Consecuencias:** un botón pulsado trae el mensaje entero (~2 KB): se leen las actualizaciones de una en una y, si
alguna no cabe, se salta en vez de quedarse atascado. Cada edición es una petición TLS (~0,5 s con el bucle parado).

**Actualización (2026-11-29, 0.3.2):** a petición del usuario, aún más simple: en el Inicio, un botón de un toque por
relé (lo contrario de lo que se ve, hasta que cambie la red) y órdenes en palabras (`encender`, `apagar`, `auto`).
Cuando un tiempo mínimo retiene la orden, el bot dice cuánto falta en vez de callar.

