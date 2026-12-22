/**
 * @file ui_tft.h
 * @brief Publiczny interfejs sterownika wyświetlacza graficznego ST7789 (240x240 px, RGB565).
 */

#ifndef UI_TFT_H
#define UI_TFT_H

#include <Arduino.h>

/**
 * @brief Inicjalizuje wyświetlacz ST7789, ustawia orientację oraz czyści ekran.
 */
void ui_tft_init();

/**
 * @brief Odświeża zmodyfikowane sekcje ekranu TFT na podstawie bieżącego stanu g_host.
 */
void ui_tft_update();

#endif // UI_TFT_H