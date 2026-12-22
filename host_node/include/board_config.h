/**
 * @file board_config.h
 * @brief Konfiguracja sprzętowa jednostki centralnej Host Node (ESP32-S3):
 *        identyfikator węzła w protokole ESP-NOW oraz mapowanie wyprowadzeń GPIO.
 */

#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <Arduino.h>
#include "esp_now_protocol.h"

#define MY_NODE_DEVICE_TYPE     TYPE_HOST   ///< Kategoria sprzętowa węzła w protokole ESP-NOW

#define PIN_I2C_SDA             5           ///< Linia danych SDA magistrali I2C czujnika SHT40
#define PIN_I2C_SCL             6           ///< Linia zegarowa SCL magistrali I2C czujnika SHT40
#define SHT40_I2C_ADDRESS       0x44        ///< 7-bitowy adres sprzętowy I2C czujnika SHT40

#define PIN_BUZZER              4           ///< Wyjście sygnału PWM sterujące tranzystorem buzzera
#define PIN_BUTTON              43          ///< Przycisk fizyczny na płycie głównej (INPUT_PULLUP)

#define PIN_LED_R               3           ///< Kanał czerwony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_G               2           ///< Kanał zielony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_B               1           ///< Kanał niebieski wspólnej diody RGB (-1 = wyłączony)

#endif // BOARD_CONFIG_H