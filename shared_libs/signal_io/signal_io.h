/**
 * @file signal_io.h
 * @brief Publiczny interfejs sterownika sygnalizacji optyczno-akustycznej:
 *        obsługa wspólnej diody RGB (100% mocy) oraz dwutonowego buzzera piezo.
 */

#ifndef SIGNAL_IO_H
#define SIGNAL_IO_H

#include <Arduino.h>
#include <stdint.h>

static const uint16_t BUZZER_FREQUENCY_LOW_HZ     = 1800U; ///< Częstotliwość dolna (klawisze, niski ton syreny)
static const uint16_t BUZZER_FREQUENCY_HIGH_HZ    = 2700U; ///< Częstotliwość górna (akceptacja PIN, parowanie, wysoki ton syreny)
static const uint16_t SIGNAL_BEEP_LOW_DEFAULT_MS  = 60U;   ///< Domyślny czas trwania krótkiego sygnału dolnego (ms)
static const uint16_t SIGNAL_BEEP_HIGH_DEFAULT_MS = 120U;  ///< Domyślny czas trwania krótkiego sygnału górnego (ms)

/// Tryby świecenia wspólnej diody sygnalizacyjnej RGB.
typedef enum : uint8_t {
    SIG_LED_OFF = 0,    ///< Dioda wygaszona
    SIG_LED_GREEN,      ///< Stałe światło zielone
    SIG_LED_YELLOW,     ///< Stałe światło żółte (R + G: ostrzeżenie gazowe poziom 1)
    SIG_LED_RED,        ///< Stałe światło czerwone (uzbrojenie / błąd krytyczny)
    SIG_LED_BLUE,       ///< Stałe światło niebieskie (aktywne okno parowania Zigbee)
    SIG_LED_BLINK_RED,  ///< Miganie czerwone co 500 ms (odliczanie 10 s na kod PIN)
    SIG_LED_BLINK_BLUE, ///< Miganie niebieskie co 500 ms (sygnalizacja pomocnicza)
    SIG_LED_ALARM_RB    ///< Naprzemienne miganie czerwony / niebieski co 250 ms (alarm krytyczny)
} SignalLedMode_t;

/// Tryby ciągłej pracy buzzera.
typedef enum : uint8_t {
    SIG_BUZ_OFF = 0, ///< Buzzer wyciszony
    SIG_BUZ_ALARM    ///< Ciągła syrena naprzemienna 1800 Hz <-> 2700 Hz co 250 ms
} SignalBuzzerMode_t;

/**
 * @brief Konfiguruje piny RGB oraz buzzera z board_config.h i ustawia stan spoczynkowy (OFF).
 */
void signal_io_init();

/**
 * @brief Ustawia bieżący tryb świecenia wspólnej diody RGB.
 * @param mode Docelowy tryb świecenia z wyliczenia SignalLedMode_t.
 */
void signal_led_set(SignalLedMode_t mode);

/**
 * @brief Ustawia ciągły tryb pracy buzzera (wyłączony lub dwutonowa syrena alarmowa).
 * @param mode Docelowy tryb akustyczny z wyliczenia SignalBuzzerMode_t.
 */
void signal_buzzer_set(SignalBuzzerMode_t mode);

/**
 * @brief Wyzwala jednorazowy, nieblokujący sygnał tonem dolnym (ignorowany podczas trwania syreny).
 * @param duration_ms Czas trwania tonu w milisekundach.
 */
void signal_beep_low(uint16_t duration_ms = SIGNAL_BEEP_LOW_DEFAULT_MS);

/**
 * @brief Wyzwala jednorazowy, nieblokujący sygnał tonem górnym (ignorowany podczas trwania syreny).
 * @param duration_ms Czas trwania tonu w milisekundach.
 */
void signal_beep_high(uint16_t duration_ms = SIGNAL_BEEP_HIGH_DEFAULT_MS);

/**
 * @brief Nieblokująca aktualizacja faz migania LED, syreny i wygaszania krótkich tonów.
 */
void signal_io_tick();

#endif // SIGNAL_IO_H