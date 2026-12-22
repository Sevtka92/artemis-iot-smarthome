/**
 * @file peripherals_hw.cpp
 * @brief Implementacja inicjalizacji GPIO oraz nadpróbkowania (oversampling) przetwornika ADC1
 *        dla analogowego wyjścia czujnika gazu MQ-2.
 */

#include "peripherals_hw.h"
#include "board_config.h"

static const uint8_t  ADC_RESOLUTION_BITS      = 12U;  ///< Rozdzielczość bitowa przetwornika ADC1 (zakres 0..4095)
static const uint8_t  ADC_OVERSAMPLING_SAMPLES = 8U;   ///< Liczba próbek pobieranych w pojedynczym cyklu pomiarowym
static const uint16_t ADC_SAMPLE_SPACING_US    = 200U; ///< Odstęp czasowy między kolejnymi konwersjami SAR ADC (µs)
static const uint8_t  ADC_TRIMMED_OUTLIERS     = 2U;   ///< Liczba odrzucanych wartości skrajnych (1 minimum + 1 maksimum)

void peripherals_init() {
    pinMode(PIN_BUTTON, INPUT_PULLUP);

    analogReadResolution(ADC_RESOLUTION_BITS);
    analogSetPinAttenuation(PIN_MQ2_AOUT, ADC_11db);
}

uint16_t mq2_read_raw_adc() {
    uint32_t accumulated_samples = 0;
    uint16_t min_sample          = UINT16_MAX; ///< Najniższa zarejestrowana próbka w serii pomiarowej
    uint16_t max_sample          = 0;          ///< Najwyższa zarejestrowana próbka w serii pomiarowej

    // Pętla pobiera serię próbek z odstępem 200 µs w celu odfiltrowania zakłóceń impulsowych radia 2.4 GHz
    for (uint8_t sample_index = 0; sample_index < ADC_OVERSAMPLING_SAMPLES; sample_index++) {
        uint16_t current_sample = (uint16_t)analogRead(PIN_MQ2_AOUT);
        accumulated_samples += current_sample;
        if (current_sample < min_sample) min_sample = current_sample;
        if (current_sample > max_sample) max_sample = current_sample;

        if ((sample_index + 1U) < ADC_OVERSAMPLING_SAMPLES) {
            delayMicroseconds(ADC_SAMPLE_SPACING_US);
        }
    }

    uint32_t trimmed_sum = accumulated_samples - min_sample - max_sample;
    return (uint16_t)(trimmed_sum / (ADC_OVERSAMPLING_SAMPLES - ADC_TRIMMED_OUTLIERS));
}