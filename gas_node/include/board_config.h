/**
 * @file board_config.h
 * @brief Konfiguracja sprzętowa satelity detekcji gazu Gas Node (ESP32-C6 + MQ-2):
 *        identyfikator węzła w protokole ESP-NOW, mapowanie GPIO oraz progi ADC.
 */

#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <Arduino.h>
#include "esp_now_protocol.h"

#define MY_NODE_DEVICE_TYPE     TYPE_GAS    ///< Kategoria sprzętowa satelity gazu w protokole ESP-NOW

#define PIN_BUZZER              2           ///< Wyjście sygnału PWM sterujące tranzystorem buzzera
#define PIN_BUTTON              17          ///< Przycisk fizyczny na płytce satelity (INPUT_PULLUP)

#define PIN_LED_R               18          ///< Kanał czerwony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_G               20          ///< Kanał zielony wspólnej diody RGB (-1 = wyłączony)
#define PIN_LED_B               19          ///< Kanał niebieski wspólnej diody RGB (-1 = wyłączony)

#define PIN_MQ2_AOUT            1           ///< Wejście analogowe ADC1 z dzielnika napięcia 10k/20k czujnika MQ-2

#define THRESHOLD_GAS_WARN_RAW  600U        ///< Próg wejścia w stan ostrzeżenia gazowego (poziom 1, skala 12-bit)
#define THRESHOLD_GAS_ALARM_RAW 1000U       ///< Próg wejścia w stan alarmu krytycznego (poziom 2, skala 12-bit)
#define THRESHOLD_GAS_HYST_RAW  80U         ///< Szerokość pętli histerezy powrotu (< 520 oraz < 920)

#endif // BOARD_CONFIG_H