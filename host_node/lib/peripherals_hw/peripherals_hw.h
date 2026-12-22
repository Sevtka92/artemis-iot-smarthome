/**
 * @file peripherals_hw.h
 * @brief Publiczny interfejs inicjalizacji peryferiów sprzętowych jednostki centralnej
 *        (przycisk lokalny oraz magistrala I2C czujnika temperatury i wilgotności SHT40).
 */

#ifndef PERIPHERALS_HW_H
#define PERIPHERALS_HW_H

#include <Arduino.h>

/**
 * @brief Konfiguruje wyprowadzenie przycisku lokalnego oraz inicjalizuje magistralę I2C.
 */
void peripherals_init();

/**
 * @brief Wykonuje pomiar wysokiej precyzji z czujnika Sensirion SHT40 z weryfikacją sumy CRC-8.
 * @param out_temperature_celsius Wskaźnik na zmienną wynikową temperatury w stopniach Celsjusza (°C).
 * @param out_humidity_percent    Wskaźnik na zmienną wynikową wilgotności względnej (% RH).
 * @return true po poprawnym odczycie i weryfikacji obu sum kontrolnych CRC-8.
 */
bool sht40_read_measurements(float *out_temperature_celsius, float *out_humidity_percent);

#endif // PERIPHERALS_HW_H