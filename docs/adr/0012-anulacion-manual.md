# 0012 · Anulación manual temporal

Estado: aceptada · 2026-11-25

**Contexto:** un relé se puede cambiar desde su propia web mientras el maestro lo controla.

**Decisión:** si el relé cambia sin orden del maestro, se respeta durante un tiempo configurable y luego el maestro retoma.

**Consecuencias:** el reconciliador compara estado real y esperado, y registra la anulación en el historial.
