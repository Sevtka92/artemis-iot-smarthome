/**
 * @file board_config.h
 * @brief Konfiguracja sprzętowa satelity kontroli dostępu Door Node (ESP32-C6):
 *        identyfikator węzła w protokole ESP-NOW, mapowanie GPIO oraz parametry strefy drzwi.
 */

#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <Arduino.h>
#include "esp_now_protocol.h"

#define MY_NODE_DEVICE_TYPE     TYPE_DOOR   ///< Kategoria sprzętowa satelity drzwi w protokole ESP-NOW

#define PIN_I2C_SDA             22          ///< Linia danych SDA magistrali I2C klawiatury pojemnościowej
#define PIN_I2C_SCL             23          ///< Linia zegarowa SCL magistrali I2C klawiatury pojemnościowej
#define KEYPAD_I2C_ADDRESS      0x65        ///< 7-bitowy adres sprzętowy I2C kontrolera klawiatury 4x4

#define PIN_BUZZER              0           ///< Wyjście sygnału PWM sterujące tranzystorem buzzera
#define PIN_BUTTON              17          ///< Przycisk fizyczny na płytce satelity (INPUT_PULLUP)

#define PIN_LED_R               18          ///< Kanał czerwony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_G               20          ///< Kanał zielony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_B               19          ///< Kanał niebieski wspólnej diody RGB (-1 = wyłączony)

#define PIN_REED_DOOR           2           ///< Wejście kontaktronu drzwiowego (INPUT_PULLUP do GND)
#define DOOR_CLOSED_PIN_STATE   LOW         ///< Stan logiczny pinu odpowiadający zamkniętym drzwiom

#define DOOR_PIN_CODE           "1234"      ///< Stały 4-cyfrowy kod rozbrajania strefy alarmowej
#define DOOR_KEY_ARM            'A'         ///< Klawisz inicjujący uzbrojenie systemu
#define DOOR_KEY_CONFIRM        '#'         ///< Klawisz zatwierdzenia kodu PIN lub anulowania uzbrajania

#endif // BOARD_CONFIG_H