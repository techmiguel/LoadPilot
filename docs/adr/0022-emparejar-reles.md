# 0022 · Emparejar relés desde la web, también sin contraseña

Estado: aceptada · 2026-12-05 · amplía [0019](0019-reles-por-espnow.md)

**Contexto:** un SmartRele nuevo no se emparejaba. Viene sin contraseña de administrador y firma su Hello con la
clave vacía; el maestro, con la contraseña de los relés de la casa, lo descartaba como "otra contraseña". Además
había que escribir a mano su nombre de equipo ("smartrele-xxxxxx.local") o su IP, que un usuario no conoce.

**Decisión:**
- El maestro verifica cada paquete con su clave y, si falla, con la **clave vacía**. Los Hello que no son de la
  configuración se guardan (máx. 3, 3 min) con su estado: misma contraseña, sin contraseña u otra (este último se lee
  sin verificar: el contenido de ESP-NOW no va cifrado; solo se muestra, nunca se le ordena nada).
- `GET /api/nearby` los lista y lanza un Discover con las dos claves para que contesten ya. La web los muestra y
  añade el elegido con su `host` exacto y, si no tiene contraseña, `"open": true` en su configuración.
- Un relé con `open` habla con la clave vacía; uno sin `open` **solo** con la de los relés. Así un aparato sin
  contraseña no puede hacerse pasar por un relé que sí la tiene (mismo nombre o IP).
- El protocolo y el firmware de SmartRele no cambian (`lib/core/RelayProto`, `RelayEndpoint` sin tocar).

**Consecuencias:**
- Un relé sin contraseña lo puede manejar cualquiera que esté cerca (como ya pasaba con su web HTTP). La web lo
  marca en "Más opciones"; poner contraseña al relé y la misma en Ajustes lo cierra.
- RAM: ~250 B más en el D1 Mini (lista de relés cercanos y segunda clave).
- Pruebas: `test_espnow` (listado con los tres estados, Discover inmediato, relé `open` controlado, sin suplantación).
