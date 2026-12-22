/**
 * @file ota_manager.cpp
 * @brief Implementacja obsługi aktualizacji bezprzewodowych ArduinoOTA dla węzłów ESP32.
 */

#include "ota_manager.h"
#include "wifi_mqtt_config.h"
#include <ArduinoOTA.h>

/**
 * @brief Inicjalizuje usługę ArduinoOTA z nazwą mDNS oraz hasłem z pliku konfiguracyjnego.
 */
void ota_init(const char *hostname) {
    ArduinoOTA.setHostname(hostname);
#ifdef OTA_PASSWORD
    ArduinoOTA.setPassword(OTA_PASSWORD);
#endif
    ArduinoOTA.begin();
}

/**
 * @brief Przetwarza bieżące ramki protokołu aktualizacji OTA.
 */
void ota_handle() {
    ArduinoOTA.handle();
}