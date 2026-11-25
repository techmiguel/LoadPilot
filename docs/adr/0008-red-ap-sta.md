# 0008 · Red propia del maestro + punto de acceso del móvil

Estado: aceptada · 2026-11-25

**Contexto:** en casa, internet llega por el punto de acceso de un móvil, que puede salir de casa.

**Decisión:** el maestro crea su propia Wi-Fi para los relés (AP) y se conecta al móvil solo para internet (STA).

**Consecuencias:** el control local no depende del móvil. AP y STA comparten canal: si el móvil cambia de canal, los relés se reconectan.
