/**
 * @file signal_io.cpp
 * @brief Implementacja nieblokującego sterownika diody RGB (wspólna katoda)
 *        oraz dwutonowego buzzera piezo opartego na znacznikach czasu millis().
 */

#include "signal_io.h"
#include "board_config.h"

static const uint32_t ALARM_PHASE_DURATION_MS = 250UL; ///< Czas pojedynczej półfazy syreny i naprzemiennego migania R/B (ms)
static const uint32_t BLINK_PHASE_DURATION_MS = 500UL; ///< Czas pojedynczej półfazy standardowego migania diody (ms)
static const uint8_t  LED_STATE_ON            = HIGH;  ///< Poziom logiczny zapalający kanał RGB (wspólna katoda do GND)
static const uint8_t  LED_STATE_OFF           = LOW;   ///< Poziom logiczny gaszący kanał RGB
static const uint8_t  BUZZER_PIN_IDLE_LEVEL   = LOW;   ///< Stan spoczynkowy wyjścia PWM tranzystora buzzera

static SignalLedMode_t    current_led_mode    = SIG_LED_OFF; ///< Aktywny tryb świecenia diody RGB
static SignalBuzzerMode_t current_buzzer_mode = SIG_BUZ_OFF; ///< Aktywny tryb ciągły buzzera
static bool               phase_toggle        = false;       ///< Przełącznik półfazy (false = faza A, true = faza B)
static uint32_t           last_phase_ms       = 0;           ///< Znacznik czasu (millis) ostatniej zmiany półfazy
static uint32_t           beep_until_ms       = 0;           ///< Znacznik czasu (millis) zakończenia jednorazowego tonu
static bool               tone_is_playing     = false;       ///< Flaga aktualnie generowanego sygnału na pinie buzzera

/**
 * @brief Ustawia stany logiczne poszczególnych kanałów diody RGB (z pominięciem kanałów o indeksie -1).
 */
static void write_rgb_channels(bool red_on, bool green_on, bool blue_on) {
#if (PIN_LED_R >= 0)
    digitalWrite(PIN_LED_R, red_on ? LED_STATE_ON : LED_STATE_OFF);
#else
    (void)red_on;
#endif
#if (PIN_LED_G >= 0)
    digitalWrite(PIN_LED_G, green_on ? LED_STATE_ON : LED_STATE_OFF);
#else
    (void)green_on;
#endif
#if (PIN_LED_B >= 0)
    digitalWrite(PIN_LED_B, blue_on ? LED_STATE_ON : LED_STATE_OFF);
#else
    (void)blue_on;
#endif
}

/**
 * @brief Odwzorowuje aktualny tryb pracy i półfazę na fizyczne wyjścia diody RGB.
 */
static void apply_led_output() {
    switch (current_led_mode) {
        case SIG_LED_GREEN:      write_rgb_channels(false, true,  false); break;
        case SIG_LED_YELLOW:     write_rgb_channels(true,  true,  false); break;
        case SIG_LED_RED:        write_rgb_channels(true,  false, false); break;
        case SIG_LED_BLUE:       write_rgb_channels(false, false, true);  break;
        case SIG_LED_BLINK_RED:  write_rgb_channels(!phase_toggle, false, false); break;
        case SIG_LED_BLINK_BLUE: write_rgb_channels(false, false, !phase_toggle); break;
        case SIG_LED_ALARM_RB:   write_rgb_channels(!phase_toggle, false, phase_toggle); break;
        default:                 write_rgb_channels(false, false, false); break;
    }
}

/**
 * @brief Rozpoczyna generowanie fali prostokątnej o zadanej częstotliwości na pinie buzzera.
 */
static void buzzer_start_tone(uint16_t frequency_hz) {
#if (PIN_BUZZER >= 0)
    tone(PIN_BUZZER, frequency_hz);
    tone_is_playing = true;
#else
    (void)frequency_hz;
#endif
}

/**
 * @brief Wyłącza generator PWM buzzera i wymusza niski stan spoczynkowy na wyjściu tranzystora.
 */
static void buzzer_stop_tone() {
#if (PIN_BUZZER >= 0)
    if (tone_is_playing) {
        noTone(PIN_BUZZER);
        pinMode(PIN_BUZZER, OUTPUT);
        digitalWrite(PIN_BUZZER, BUZZER_PIN_IDLE_LEVEL);
        tone_is_playing = false;
    }
#endif
}

void signal_io_init() {
#if (PIN_LED_R >= 0)
    pinMode(PIN_LED_R, OUTPUT);
#endif
#if (PIN_LED_G >= 0)
    pinMode(PIN_LED_G, OUTPUT);
#endif
#if (PIN_LED_B >= 0)
    pinMode(PIN_LED_B, OUTPUT);
#endif
#if (PIN_BUZZER >= 0)
    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, BUZZER_PIN_IDLE_LEVEL);
#endif
    write_rgb_channels(false, false, false);
    current_led_mode    = SIG_LED_OFF;
    current_buzzer_mode = SIG_BUZ_OFF;
    phase_toggle        = false;
    beep_until_ms       = 0;
    last_phase_ms       = millis();
}

void signal_led_set(SignalLedMode_t mode) {
    if (current_led_mode == mode) return;
    current_led_mode = mode;
    phase_toggle     = false;
    last_phase_ms    = millis();
    apply_led_output();
}

void signal_buzzer_set(SignalBuzzerMode_t mode) {
    if (current_buzzer_mode == mode) return;
    current_buzzer_mode = mode;
    beep_until_ms       = 0;

    if (mode == SIG_BUZ_ALARM) {
        phase_toggle  = false;
        last_phase_ms = millis();
        buzzer_start_tone(BUZZER_FREQUENCY_HIGH_HZ);
    } else {
        buzzer_stop_tone();
    }
}

void signal_beep_low(uint16_t duration_ms) {
    if (current_buzzer_mode == SIG_BUZ_ALARM || duration_ms == 0) return;
    buzzer_start_tone(BUZZER_FREQUENCY_LOW_HZ);
    beep_until_ms = millis() + duration_ms;
}

void signal_beep_high(uint16_t duration_ms) {
    if (current_buzzer_mode == SIG_BUZ_ALARM || duration_ms == 0) return;
    buzzer_start_tone(BUZZER_FREQUENCY_HIGH_HZ);
    beep_until_ms = millis() + duration_ms;
}

void signal_io_tick() {
    uint32_t now_ms = millis();

    if (current_buzzer_mode == SIG_BUZ_OFF && beep_until_ms != 0) {
        if ((int32_t)(now_ms - beep_until_ms) >= 0) {
            beep_until_ms = 0;
            buzzer_stop_tone();
        }
    }

    bool needs_fast_cycle = (current_led_mode == SIG_LED_ALARM_RB || current_buzzer_mode == SIG_BUZ_ALARM);
    bool needs_slow_cycle = (current_led_mode == SIG_LED_BLINK_RED || current_led_mode == SIG_LED_BLINK_BLUE);
    if (!needs_fast_cycle && !needs_slow_cycle) return;

    uint32_t phase_period_ms = needs_fast_cycle ? ALARM_PHASE_DURATION_MS : BLINK_PHASE_DURATION_MS;
    if ((now_ms - last_phase_ms) < phase_period_ms) return;

    last_phase_ms = now_ms;
    phase_toggle  = !phase_toggle;
    apply_led_output();

    if (current_buzzer_mode == SIG_BUZ_ALARM) {
        buzzer_start_tone(phase_toggle ? BUZZER_FREQUENCY_LOW_HZ : BUZZER_FREQUENCY_HIGH_HZ);
    }
}