# Piloto en casa (fase F7)

Objetivo ([PLAN.md §10 F7](PLAN.md)): **dos semanas** de uso real sin intervenir, ajustar con datos del
historial y validar lo pendiente. Al terminar: versión **v1.0** y la instalación replicable para el cliente.

Estado al empezar (26/11/2026): control activo con 1 relé ("Rele 1", esencial, 3 h apagado / 1 h encendido
sin red), Telegram activo, firmware 0.2.1.

---

## 1. Validaciones pendientes (una vez)

Cada una se marca con la fecha y la evidencia (captura de `/estado`, línea del registro o CSV).

| # | Qué validar | Cómo | Hecho |
|---|---|---|---|
| V1 | **Detección de red al volver la luz** | Aviso "Volvió la red (…)" en Telegram con su origen; el relé se enciende en ~30 s | ✅ 26/11 01:31: relé encendido a los 30 s |
| V2 | Registros de red 4502 / 4503 | Con red: comparar con la pantalla del inversor | ◐ 4502 = 123 V coherente; falta 4503 y la pantalla |
| V3 | Bits de red 4553 / 4554 | Registro: `# inversor: modo … estado 0x… 0x…` con y sin red | ✅ ver sumry.md; los bits de odya no aplican |
| V4 | Valores de 4501 (modo) | Aviso "El inversor cambió de modo X → Y" en Telegram | ✅ 3 = batería, 4 = con red |
| V5 | FV: 4504 / 4505 | Con sol: comparar con la pantalla | — No aplica: en casa no hay paneles. Se asume el mapa de odya; validar en una instalación con FV |
| V6 | 4512 = VA, 4513 = W | Con una carga conocida (p. ej. un hervidor) | ☐ |
| V7 | Rutina 3 h / 1 h en un apagón largo | Eventos: apagado → (3 h) → rutina 60/180 | ☐ |
| V8 | Anulación manual 2 h | Cambiar el relé desde su web; ver "manual" y la vuelta a las reglas | ☐ |
| V9 | OTA por la web | Ajustes → Actualizar firmware: subir el `.bin` desde el móvil | ✅ 26/11: funciona desde la 0.2.6 (antes se atascaba por falta de memoria con Telegram conectado) |
| V10 | Contraseña en el SmartRele | Ponerla en el relé y en Ajustes → Conexión; el maestro sigue mandando (digest) | ☐ |
| V11 | **ESP-NOW** (0.3.0 + SmartRele 1.4.0) | La web y Telegram dicen "ESP-NOW · SmartRele 1.4.0"; `/log`: "por ESP-NOW" | ☐ |
| V12 | Sin router | Apagar el router 10 min: el relé sigue obedeciendo (forzar desde la web del maestro por su Wi-Fi propia); al volver, el maestro se reconecta solo en ≤ 1 min | ☐ |
| V13 | Memoria con ESP-NOW y botones | `/log` "resumen": heap mínimo con Telegram conectado tras usar los botones un rato (≥ 6 KB) | ☐ |
| V14 | Reinicio del relé | Cortarle la luz al relé: al volver, el maestro le devuelve su orden en segundos y no lo marca "manual" | ☐ |
| V15 | OTA de un relé por Telegram | Enviar el `.bin` de SmartRele al bot → [Nevera]: progreso, "1.4.0 → 1.4.x" y vuelve con su orden | ☐ |
| V16 | Roles | Un chat `:ver` no puede encender (el botón responde "Tu usuario solo puede ver") | ☐ |

---

## 2. Revisión diaria (2 minutos)

1. `/estado` en Telegram: modo, SOC, consumo y relé coherentes con lo que ves en casa.
2. Avisos del día: ¿cada apagón y cada vuelta de la red tienen su aviso?
3. Web → **Eventos**: cada cambio del relé tiene un motivo que se entiende.
4. Web → `/log` o resumen: `fallidas` < 1 %, `heap` mínimo > 6 KB, sin reinicios inesperados.

Anota cualquier sorpresa (fecha, hora, qué pasó) en la sección 5.

---

## 3. Calibración con el historial (al final de cada semana)

Descarga `api/history` (CSV) desde la web y revisa:

| Qué | Cómo se ve en el CSV | Ajuste |
|---|---|---|
| SOC combinado | Tras cargar a tope debe marcar ~100 %; en reposo, acercarse a la tensión | `SocConfig` (tensión de llena, corriente de reposo) o la tabla de `BatterySoc.h` |
| Duración de la batería en apagón | Bajada de `soc` por hora con el consumo típico | Rutinas de la plantilla (encendido/apagado) |
| Umbral "SOC bajo" (40 %) | ¿Se llega a la rutina austera? ¿Demasiado pronto/tarde? | `socLow` e histéresis |
| Consumo del relé | Diferencia de `carga_w` con el relé encendido y apagado | `nominalW` (límite de potencia) |

---

## 4. Criterios de terminado (v1.0)

- [ ] 14 días sin reiniciar el maestro por fallo (los avisos de arranque solo por actualizaciones).
- [ ] Ninguna intervención manual necesaria para que el relé haga lo esperado.
- [ ] V1–V8 validadas, salvo V5 (sin paneles en casa); V9–V10 recomendables.
- [ ] Lecturas fallidas < 1 % y memoria mínima > 6 KB en todo el periodo.
- [ ] `docs/inverters/sumry.md` actualizado con lo validado.
- [ ] Esta guía y [GUIA.md](GUIA.md) permiten repetir la instalación desde cero.

---

## 5. Diario del piloto

| Fecha | Qué pasó | Acción |
|---|---|---|
| 25/11 | Con Telegram conectado quedaban ~5 KB de RAM: web y Telegram dejaron de responder tras usar el relé | Dieta de memoria → ~12 KB (0.2.1) |
| 25/11 | Petición: al irse la luz, 3 h apagado y 1 h encendido | Plantilla esencial "empezar por la fase apagada" |
| 25/11 | Garantizar el encendido al volver la red | Detección doble (tensión + bits) y anulación de forzados/manuales al cambiar la red |
| 26/11 01:31 | Volvió la luz: 4502 = 123 V, modo 3 → 4, relé ENCENDIDO a los 30 s; sin errores del relé | Segunda fuente de red: modo 4 (los bits de odya no aplican) |
| 26/11 | La actualización por la web se quedaba a medias (por Telegram, bien) | Se suelta Telegram durante la subida (0.2.6); validado |
