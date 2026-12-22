/**
 * @file board_config.h
 * @brief Konfiguracja sprzętowa koordynatora sieci Zigbee 3.0 (ESP32-C6):
 *        identyfikator węzła w protokole ESP-NOW oraz mapowanie wyprowadzeń GPIO.
 */

#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <Arduino.h>
#include "esp_now_protocol.h"

#define MY_NODE_DEVICE_TYPE     TYPE_ZIGBEE_RELAY ///< Kategoria sprzętowa koordynatora Zigbee w protokole ESP-NOW

#define PIN_BUZZER              0                 ///< Wyjście sygnału PWM sterujące tranzystorem buzzera
#define PIN_BUTTON              17                ///< Przycisk wielofunkcyjny (parowanie / tryb OTA / Factory Reset)

#define PIN_LED_R               18                ///< Kanał czerwony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_G               20                ///< Kanał zielony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_B               19                ///< Kanał niebieski wspólnej diody RGB (-1 = wyłączony)

#endif // BOARD_CONFIG_H