// Validación de configuración (plan §8): una configuración inválida se rechaza entera, nunca a medias.
// Devuelve nullptr si es válida, o un mensaje corto en español para la web / Telegram. C++ puro.
#pragma once
#include "Rules.h"
#include "Safety.h"

constexpr uint32_t MIN_CYCLE_PHASE_S = 300;  // 5 min: protege el relé (50–100 mil maniobras, plan §4.3)

const char* validate(const RelayConfig& c);
const char* validate(const SafetyConfig& c);
// Valida todos los relés; en `badIndex` deja el primero inválido (-1 si todos son válidos).
const char* validate(const RelayConfig* cfgs, uint8_t n, int& badIndex);
