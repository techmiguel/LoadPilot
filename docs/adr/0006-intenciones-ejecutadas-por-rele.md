# 0006 · El maestro envía intenciones, el relé las ejecuta

Estado: aceptada · 2026-11-25

**Contexto:** SmartRele ya tiene rutina cíclica y temporizador propios.

**Decisión:** el maestro envía "encender / apagar / rutina X-Y" solo cuando la intención cambia; el relé la ejecuta localmente.

**Consecuencias:** si el maestro se cae, los relés siguen con la última orden. Reenviar una rutina la reinicia en fase ON: el reconciliador solo envía cambios.
