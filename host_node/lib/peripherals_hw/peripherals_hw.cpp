/**
 * @file peripherals_hw.cpp
 * @brief Implementacja obsługi magistrali I2C oraz sterownika czujnika Sensirion SHT40
 *        z programową weryfikacją sum kontrolnych CRC-8.
 */

#include "peripherals_hw.h"
#include "board_config.h"
#include <Wire.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

static const uint8_t  SHT40_CMD_MEASURE_HIGH_PRECISION = 0xFD;     ///< Rozkaz pomiaru wysokiej powtarzalności (High Repeatability)
static const uint8_t  SHT40_RESPONSE_LENGTH_BYTES      = 6U;       ///< Rozmiar ramki odpowiedzi SHT40 (2B Temp + CRC + 2B RH + CRC)
static const uint8_t  SHT40_CRC_DATA_BLOCK_BYTES       = 2U;       ///< Liczba bajtów danych objętych pojedynczą sumą kontrolną CRC-8
static const uint8_t  SHT40_CRC8_POLYNOMIAL            = 0x31;     ///< Wielomian generujący sumę CRC-8 (x^8 + x^5 + x^4 + 1)
static const uint8_t  SHT40_CRC8_INITIAL_VALUE         = 0xFF;     ///< Wartość początkowa rejestru obliczeniowego CRC-8
static const uint8_t  CRC8_BITS_PER_BYTE               = 8U;       ///< Liczba bitów przetwarzanych dla każdego bajtu danych
static const uint8_t  CRC8_MSB_MASK                    = 0x80;     ///< Maska najstarszego bitu (MSB) w rejestrze CRC-8

static const uint32_t I2C_CLOCK_FREQUENCY_HZ           = 100000UL; ///< Częstotliwość taktowania magistrali I2C (100 kHz Standard)
static const uint16_t I2C_BUS_TIMEOUT_MS               = 20U;      ///< Maksymalny czas oczekiwania na odpowiedź magistrali I2C (ms)
static const uint32_t SHT40_CONVERSION_DELAY_MS        = 10UL;     ///< Czas konwersji przetwornika A/C wewnątrz układu SHT40 (ms)

static const float    SHT40_ADC_FULL_SCALE             = 65535.0f; ///< Maksymalna wartość 16-bitowego słowa pomiarowego SHT40
static const float    SHT40_TEMP_OFFSET_C              = -45.0f;   ///< Przesunięcie charakterystyki temperatury w nocie katalogowej (°C)
static const float    SHT40_TEMP_SPAN_C                = 175.0f;   ///< Zakres przetwarzania temperatury w nocie katalogowej (°C)
static const float    SHT40_HUMIDITY_OFFSET_PCT        = -6.0f;    ///< Przesunięcie charakterystyki wilgotności względnej (% RH)
static const float    SHT40_HUMIDITY_SPAN_PCT          = 125.0f;   ///< Zakres przetwarzania wilgotności względnej (% RH)
static const float    HUMIDITY_MIN_PERCENT             = 0.0f;     ///< Dolne ograniczenie fizyczne wilgotności względnej (% RH)
static const float    HUMIDITY_MAX_PERCENT             = 100.0f;   ///< Górne ograniczenie fizyczne wilgotności względnej (% RH)

/**
 * @brief Oblicza sumę kontrolną CRC-8 zgodną ze specyfikacją Sensirion SHT4x.
 */
static uint8_t sht40_calculate_crc8(const uint8_t *data_bytes, size_t data_length) {
    uint8_t crc_value = SHT40_CRC8_INITIAL_VALUE;
    for (size_t byte_index = 0; byte_index < data_length; byte_index++) {
        crc_value ^= data_bytes[byte_index];
        for (uint8_t bit_index = 0; bit_index < CRC8_BITS_PER_BYTE; bit_index++) {
            crc_value = (crc_value & CRC8_MSB_MASK)
                            ? (uint8_t)((crc_value << 1) ^ SHT40_CRC8_POLYNOMIAL)
                            : (uint8_t)(crc_value << 1);
        }
    }
    return crc_value;
}

void peripherals_init() {
    pinMode(PIN_BUTTON, INPUT_PULLUP);

    Wire.setTimeOut(I2C_BUS_TIMEOUT_MS);
    if (!Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, I2C_CLOCK_FREQUENCY_HZ)) {
        if (Serial) {
            Serial.println("[ERR] I2C init failed");
        }
    }
}

bool sht40_read_measurements(float *out_temperature_celsius, float *out_humidity_percent) {
    if (out_temperature_celsius == NULL || out_humidity_percent == NULL) return false;

    Wire.beginTransmission(SHT40_I2C_ADDRESS);
    Wire.write(SHT40_CMD_MEASURE_HIGH_PRECISION);
    if (Wire.endTransmission() != 0) {
        if (Serial) {
            Serial.println("[ERR] SHT40 I2C write failed");
        }
        return false;
    }

    vTaskDelay(pdMS_TO_TICKS(SHT40_CONVERSION_DELAY_MS));

    uint8_t received_bytes = Wire.requestFrom((uint8_t)SHT40_I2C_ADDRESS, SHT40_RESPONSE_LENGTH_BYTES);
    if (received_bytes != SHT40_RESPONSE_LENGTH_BYTES) {
        if (Serial) {
            Serial.println("[ERR] SHT40 I2C read timeout");
        }
        return false;
    }

    uint8_t raw_bytes[SHT40_RESPONSE_LENGTH_BYTES];
    for (uint8_t byte_index = 0; byte_index < SHT40_RESPONSE_LENGTH_BYTES; byte_index++) {
        raw_bytes[byte_index] = Wire.read();
    }

    // Weryfikacja CRC-8 osobno dla słowa temperatury (bajty 0..1, CRC w bajcie 2) oraz wilgotności (bajty 3..4, CRC w bajcie 5)
    if (sht40_calculate_crc8(&raw_bytes[0], SHT40_CRC_DATA_BLOCK_BYTES) != raw_bytes[2] ||
        sht40_calculate_crc8(&raw_bytes[3], SHT40_CRC_DATA_BLOCK_BYTES) != raw_bytes[5]) {
        if (Serial) {
            Serial.println("[ERR] SHT40 CRC8 mismatch");
        }
        return false;
    }

    uint16_t raw_temperature = ((uint16_t)raw_bytes[0] << 8) | raw_bytes[1];
    uint16_t raw_humidity    = ((uint16_t)raw_bytes[3] << 8) | raw_bytes[4];

    *out_temperature_celsius = SHT40_TEMP_OFFSET_C + (SHT40_TEMP_SPAN_C * ((float)raw_temperature / SHT40_ADC_FULL_SCALE));
    float humidity_percent   = SHT40_HUMIDITY_OFFSET_PCT + (SHT40_HUMIDITY_SPAN_PCT * ((float)raw_humidity / SHT40_ADC_FULL_SCALE));

    if (humidity_percent > HUMIDITY_MAX_PERCENT) humidity_percent = HUMIDITY_MAX_PERCENT;
    if (humidity_percent < HUMIDITY_MIN_PERCENT) humidity_percent = HUMIDITY_MIN_PERCENT;
    *out_humidity_percent = humidity_percent;

    return true;
}