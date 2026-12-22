/**
 * @file keypad_i2c.cpp
 * @brief Implementacja sterownika klawiatury pojemnościowej I2C 4x4 z filtracją czasową
 *        (histereza zwolnienia, martwy czas po puszczeniu oraz okres refrakcji) i dekodowaniem LSB.
 */

#include "keypad_i2c.h"
#include "board_config.h"
#include "signal_io.h"
#include <Wire.h>

static const uint32_t I2C_CLOCK_FAST_MODE_HZ       = 400000UL; ///< Częstotliwość taktowania magistrali I2C Fast-Mode (400 kHz)
static const uint8_t  KEYPAD_I2C_RESPONSE_BYTES    = 2U;       ///< Rozmiar ramki statusu klawiszy (16-bitowa maska TP0..TP15)
static const uint8_t  KEYPAD_MATRIX_KEY_COUNT      = 16U;      ///< Liczba fizycznych pól dotykowych klawiatury 4x4
static const uint8_t  BYTE_SHIFT_BITS              = 8U;       ///< Przesunięcie bitowe starszego bajtu maski klawiszy
static const uint32_t KEYPAD_POLL_INTERVAL_MS      = 4UL;      ///< Okres nadpróbkowania klawiatury (250 Hz)
static const uint32_t KEYPAD_RELEASE_STABLE_MS     = 35UL;     ///< Minimalny czas zerowej maski przed ponownym uzbrojeniem (ms)
static const uint32_t KEYPAD_POST_RELEASE_GUARD_MS = 100UL;    ///< Martwy czas ochronny po puszczeniu klawisza (ms)
static const uint32_t KEYPAD_REFRACTORY_PERIOD_MS  = 180UL;    ///< Minimalny odstęp czasu między kolejnymi kliknięciami (ms)
static const uint16_t KEYPAD_BEEP_DURATION_MS      = 50U;      ///< Czas trwania dolnego tonu potwierdzającego dotknięcie pola (ms)

/// Tablica odwzorowania indeksów kanałów pojemnościowych TP0..TP15 na znaki ASCII.
static const char KEYPAD_CHAR_MAP[KEYPAD_MATRIX_KEY_COUNT] = {
    '1', '4', '7', '*', // TP0..TP3   (Kolumna 1)
    '2', '5', '8', '0', // TP4..TP7   (Kolumna 2)
    '3', '6', '9', '#', // TP8..TP11  (Kolumna 3)
    'A', 'B', 'C', 'D'  // TP12..TP15 (Kolumna 4)
};

static uint32_t last_poll_ms         = 0;     ///< Znacznik czasu (millis) ostatniego odczytu magistrali I2C
static uint32_t last_press_ms        = 0;     ///< Znacznik czasu (millis) ostatniego zaakceptowanego kliknięcia
static uint32_t last_rearm_ms        = 0;     ///< Znacznik czasu (millis) ponownego uzbrojenia automatu po puszczeniu
static uint32_t zero_stable_since_ms = 0;     ///< Znacznik czasu (millis) wykrycia zerowej maski dotyku
static bool     keypad_is_armed      = true;  ///< Flaga gotowości automatu na kolejne zbocze narastające
static uint16_t last_valid_i2c_mask  = 0;     ///< Ostatnia poprawnie odczytana 16-bitowa maska stanu klawiszy

/**
 * @brief Odczytuje 16-bitową maskę stanu kanałów dotykowych z kontrolera I2C.
 */
static uint16_t read_keypad_raw_mask() {
    if (Wire.requestFrom((uint8_t)KEYPAD_I2C_ADDRESS, KEYPAD_I2C_RESPONSE_BYTES) == KEYPAD_I2C_RESPONSE_BYTES) {
        uint8_t lsb         = Wire.read();
        uint8_t msb         = Wire.read();
        last_valid_i2c_mask = (uint16_t)lsb | ((uint16_t)msb << BYTE_SHIFT_BITS);
    }
    return last_valid_i2c_mask;
}

bool keypad_i2c_init() {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setClock(I2C_CLOCK_FAST_MODE_HZ);

    Wire.beginTransmission((uint8_t)KEYPAD_I2C_ADDRESS);
    bool is_online = (Wire.endTransmission() == 0);
    if (is_online) {
        read_keypad_raw_mask();
    }
    return is_online;
}

char keypad_i2c_poll_key() {
    uint32_t now_ms = millis();
    if ((now_ms - last_poll_ms) < KEYPAD_POLL_INTERVAL_MS) {
        return '\0';
    }
    last_poll_ms = now_ms;

    uint16_t current_mask = read_keypad_raw_mask();
    char     decoded_key  = '\0';

    if (current_mask == 0) {
        if (!keypad_is_armed && ((now_ms - zero_stable_since_ms) >= KEYPAD_RELEASE_STABLE_MS)) {
            keypad_is_armed = true;
            last_rearm_ms   = now_ms;
        }
    } else {
        zero_stable_since_ms = now_ms;

        if (keypad_is_armed) {
            if (((now_ms - last_press_ms) >= KEYPAD_REFRACTORY_PERIOD_MS) &&
                ((now_ms - last_rearm_ms) >= KEYPAD_POST_RELEASE_GUARD_MS)) {
                last_press_ms = now_ms;

                // Wybór najniższego zapalonego bitu (LSB) eliminuje wielokrotne odczyty przy przesłuchu sąsiednich pól
                int bit_index = __builtin_ctz(current_mask);
                decoded_key   = KEYPAD_CHAR_MAP[bit_index];
                signal_beep_low(KEYPAD_BEEP_DURATION_MS);
            }
            keypad_is_armed = false;
        }
    }

    return decoded_key;
}