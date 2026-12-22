/**
 * @file keypad_i2c.h
 * @brief Publiczny interfejs sterownika klawiatury pojemnościowej I2C 4x4 (adres 0x65)
 *        z automatem stanów eliminującym przesłuchy sąsiednich pól i wielokrotne kliknięcia.
 */

#ifndef KEYPAD_I2C_H
#define KEYPAD_I2C_H

#include <Arduino.h>

/**
 * @brief Inicjalizuje magistralę I2C w trybie Fast-Mode (400 kHz) i sprawdza obecność kontrolera klawiatury.
 * @return true jeśli układ pod adresem KEYPAD_I2C_ADDRESS odpowiedział potwierdzeniem ACK.
 */
bool keypad_i2c_init();

/**
 * @brief Nieblokujący automat stanów (250 Hz) dekodujący pojedyncze dotknięcie klawisza.
 * @return Znak ASCII naciśniętego klawisza lub '\0' przy braku nowego zdarzenia.
 */
char keypad_i2c_poll_key();

#endif // KEYPAD_I2C_H