/**
 * @file ota_manager.h
 * @brief Publiczny interfejs modułu bezprzewodowych aktualizacji oprogramowania (ArduinoOTA).
 */

#ifndef OTA_MANAGER_H
#define OTA_MANAGER_H

/**
 * @brief Konfiguruje nazwę sieciową mDNS, opcjonalne hasło autoryzacji i uruchamia serwer OTA.
 * @param hostname Nazwa urządzenia widoczna w sieci lokalnej podczas wgrywania oprogramowania.
 */
void ota_init(const char *hostname);

/**
 * @brief Obsługuje przychodzące żądania aktualizacji OTA (wywoływać cyklicznie w pętli).
 */
void ota_handle();

#endif // OTA_MANAGER_H