/**
 * @file peripherals_hw.h
 * @brief Publiczny interfejs inicjalizacji i obsługi peryferiów sprzętowych satelity gazu
 *        (przycisk lokalny oraz 12-bitowy przetwornik ADC1 czujnika MQ-2).
 */

#ifndef PERIPHERALS_HW_H
#define PERIPHERALS_HW_H

#include <Arduino.h>

/**
 * @brief Konfiguruje wyprowadzenie przycisku oraz rozdzielczość i tłumik 11 dB przetwornika ADC1.
 */
void peripherals_init();

/**
 * @brief Wykonuje uśredniony odczyt z 8 próbek 12-bitowego przetwornika ADC1 czujnika MQ-2.
 * @return Uśredniona wartość surowa ADC z zakresu 0..4095.
 */
uint16_t mq2_read_raw_adc();

#endif // PERIPHERALS_HW_H