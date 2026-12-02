# 0008 · Red propia del maestro + punto de acceso del móvil

Estado: aceptada · 2026-11-25

**Contexto:** en casa, internet llega por el punto de acceso de un móvil, que puede salir de casa.

**Decisión:** el maestro crea su propia Wi-Fi para los relés (AP) y se conecta al móvil solo para internet (STA).

**Consecuencias:** el control local no depende del móvil. AP y STA comparten canal: si el móvil cambia de canal, los relés se reconectan.

**Actualización (2026-11-29):** en casa internet llega por el router, que está en la salida del inversor. Los relés
ya no dependen de ninguna Wi-Fi: hablan con el maestro por ESP-NOW ([0019](0019-reles-por-espnow.md)). La Wi-Fi propia
del maestro queda para entrar a su web con el móvil cuando no hay router. Si el router falta más de un minuto, el
maestro deja de buscarlo en bucle y vigila su canal cada minuto (`StaPolicy`).
