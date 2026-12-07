// Plantilla de credenciales. Copia este fichero a include/secrets.h (ignorado por Git) y rellénalo.
// Si secrets.h no existe, el firmware compila con estos valores vacíos (así la CI compila sin secretos).
#pragma once

#define LP_WIFI_SSID ""        // red con internet (punto de acceso del móvil)
#define LP_WIFI_PASS ""
#define LP_SMARTRELE_HOST ""   // IP o nombre del SmartRele, p. ej. "192.168.1.50"
#define LP_SMARTRELE_PASS ""   // contraseña de administrador del SmartRele (vacía si no tiene)
#define LP_AP_PASS ""          // clave de la Wi-Fi propia del maestro (8+ caracteres; vacía = sin red propia)
#define LP_OTA_PASS ""         // clave de actualización OTA (vacía = OTA desactivada)
#define LP_TG_TOKEN ""          // token del bot (@BotFather); vacío = Telegram desactivado
#define LP_TG_CHATS ""          // ids de chat autorizados separados por comas, p. ej. "123456789"
#define LP_TG_TOKEN_S3 ""       // bot del maestro ESP32-S3: otro distinto (dos maestros con el mismo bot se quitan los mensajes)
#define LP_ADMIN_PASS ""        // contraseña de la web del maestro (usuario admin); vacía = solo lectura
