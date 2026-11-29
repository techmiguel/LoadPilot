// Textos fijos en flash en el ESP8266 (ADR 0015): allí un literal ocupa RAM, y los menús de Telegram son varios KB.
// TXT("…") solo vale como FORMATO de snprintf (la libc del núcleo los lee de la flash); no pasarlo a strlen, memcpy
// ni como argumento %s. En PC es el literal tal cual (y el compilador comprueba los formatos).
#pragma once
#if defined(ARDUINO_ARCH_ESP8266)
#include <pgmspace.h>
#define TXT(s) PSTR(s)
#else
#define TXT(s) (s)
#endif
