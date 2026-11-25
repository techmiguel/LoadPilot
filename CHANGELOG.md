# Cambios

Formato basado en [Keep a Changelog](https://keepachangelog.com/es-ES/1.1.0/); versiones [SemVer](https://semver.org/lang/es/).

## [Sin publicar] · F1 Núcleo
### Añadido
- `SocEstimator`: SOC combinado (conteo de carga + tensión en reposo + 100 % al llenarse). El firmware ya
  lo muestra junto al SOC del inversor y al de tensión.
- Motor de reglas con histéresis y confirmación por condición, y plantillas (esencial con racionamiento,
  excedente solar, solo con red, horario condicionado).
- Capa de seguridad: protección de batería, tiempos mínimos, arranque escalonado, límite de potencia.
- `RelayLink`, `Reconciler` (solo envía cambios, reintentos, anulación manual) y `Controller`.
- Validación de configuración.
- Relés simulados y escenario de apagón nocturno; 37 pruebas en PC.

## [0.1.0] · 2026-11-25 · F0 Cimientos
### Añadido
- Comunicación con el inversor Sumry/PowMr: Modbus RTU de solo lectura (2400 8N1, esclavo 5), lectura en
  bloque 4501–4561, excepciones no estándar y orden de bytes del bloque 45xx.
- Capa `InverterDriver` con modelo común, driver Sumry y driver simulado; autopruebas al arrancar.
- SOC estimado por tensión para LiFePO4 24 V (el SOC del inversor no es fiable).
- Herramientas: escáner Modbus, volcado de registros a CSV y panel web.
- Proyecto renombrado a **LoadPilot**; estructura `lib/core`, `lib/sim`, `lib/inverter`, `src/app`, `src/tools`.
- Pruebas del núcleo en PC (`native`) y CI de GitHub Actions.
- Reparto de flash 4m2m preparado para OTA.
- Documentación: plan, arquitectura, decisiones (ADR), mapa de registros y cableado.
