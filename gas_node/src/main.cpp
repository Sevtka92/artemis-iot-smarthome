/**
 * @file main.cpp
 * @brief Program główny węzła detekcji gazu Gas Node (ESP32-C6 + MQ-2):
 *        30-sekundowe okno wygrzewania sensora, dwuprogowa detekcja z histerezą,
 *        lokalna sygnalizacja optyczno-akustyczna, ręczny tryb serwisowy OTA (2..4 s)
 *        oraz automatyczna synchronizacja kanału ESP-NOW.
 */

#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include "board_config.h"
#include "wifi_mqtt_config.h"
#include "ota_manager.h"
#include "peripherals_hw.h"
#include "signal_io.h"
#include "esp_now_protocol.h"
#include "radio_espnow.h"

static const uint32_t SERIAL_BAUD_RATE               = 115200UL; ///< Prędkość transmisji portu szeregowego UART (bps)
static const uint32_t BOOT_SERIAL_DELAY_MS           = 300UL;    ///< Opóźnienie stabilizacji konsoli szeregowej po starcie (ms)
static const uint32_t WIFI_DISCONNECT_SETTLE_MS      = 150UL;    ///< Czas stabilizacji sterownika po zatrzymaniu Wi-Fi STA (ms)
static const uint32_t BUTTON_DEBOUNCE_MS             = 40UL;     ///< Czas eliminacji drgań styków przycisku fizycznego (ms)
static const uint32_t BUTTON_OTA_MIN_HOLD_MS         = 2000UL;   ///< Dolny próg strefy ręcznego trybu OTA (2 s, dioda zielona)
static const uint32_t BUTTON_CANCEL_MIN_HOLD_MS      = 4000UL;   ///< Próg bezpiecznego anulowania operacji przy zbyt długim trzymaniu
static const uint16_t BUTTON_ZONE_FEEDBACK_BEEP_MS   = 80U;      ///< Czas krótkiego sygnału dźwiękowego przy wejściu w strefę OTA (ms)
static const uint16_t OTA_TOGGLE_BEEP_MS             = 200U;     ///< Czas sygnału dźwiękowego przełączenia trybu serwisowego OTA (ms)
static const uint32_t GAS_WARMUP_DURATION_MS         = 30000UL;  ///< Minimalny czas wygrzewania elementu grzejnego MQ-2 po starcie (30 s)
static const uint32_t GAS_SAMPLE_INTERVAL_MS         = 200UL;    ///< Interwał próbkowania przetwornika ADC czujnika MQ-2 (ms)
static const uint32_t HEARTBEAT_INTERVAL_MS          = 1000UL;   ///< Interwał wysyłki cyklicznego pakietu obecności CMD_HEARTBEAT (ms)
static const uint16_t GAS_WARN_BEEP_DURATION_MS      = 150U;     ///< Czas krótkiego sygnału dźwiękowego przy wejściu w stan ostrzeżenia (ms)
static const uint8_t  GAS_PACKET_MAX_RETRIES         = 4U;       ///< Maksymalna liczba prób transmisji pakietu Unicast do Hosta
static const uint32_t MAIN_LOOP_PERIOD_MS            = 10UL;     ///< Okres pojedynczego obiegu pętli głównej Arduino loop() (ms)

/// Strefy czasowe przytrzymania przycisku serwisowego.
typedef enum : uint8_t {
    BUTTON_ZONE_NONE = 0,  ///< Brak aktywnej strefy przytrzymania (poniżej 2 s)
    BUTTON_ZONE_OTA_MODE,  ///< Strefa 2..4 s: przełączenie trybu serwisowego OTA (dioda zielona)
    BUTTON_ZONE_CANCELLED  ///< Strefa powyżej 4 s: bezpieczne anulowanie operacji
} ButtonHoldZone_t;

static uint8_t          current_gas_level       = GAS_WARMUP;       ///< Bieżący stan czujnika (start w trybie wygrzewania)
static uint16_t         last_gas_raw_adc        = 0;                ///< Ostatni uśredniony odczyt przetwornika ADC (0..4095)
static uint32_t         boot_timestamp_ms       = 0;                ///< Znacznik czasu uruchomienia układu (millis)
static uint32_t         tx_packet_sequence      = 0;                ///< Monotoniczny licznik wysłanych ramek ESP-NOW
static uint32_t         last_sample_ms          = 0;                ///< Znacznik czasu (millis) ostatniego pomiaru ADC
static uint32_t         last_heartbeat_ms       = 0;                ///< Znacznik czasu (millis) ostatniego pakietu Heartbeat
static bool             ota_server_initialized  = false;            ///< Flaga uruchomionego serwera ArduinoOTA w bieżącej sesji
static bool             ota_service_mode_active = false;            ///< Flaga aktywnego ręcznego trybu serwisowego OTA
static bool             button_is_pressed       = false;            ///< Flaga aktualnie wciśniętego przycisku fizycznego
static ButtonHoldZone_t button_active_zone      = BUTTON_ZONE_NONE; ///< Ostatnio zasygnalizowana strefa przytrzymania przycisku
static uint32_t         button_pressed_since_ms = 0;                ///< Znacznik czasu (millis) wykrycia wciśnięcia przycisku

/**
 * @brief Przywraca sygnalizację LED z zachowaniem priorytetu stanów zagrożenia nad trybem OTA.
 */
static void restore_idle_led() {
    if (current_gas_level == GAS_ALARM) {
        signal_led_set(SIG_LED_ALARM_RB);
    } else if (current_gas_level == GAS_WARN) {
        signal_led_set(SIG_LED_YELLOW);
    } else if (ota_service_mode_active) {
        signal_led_set(SIG_LED_GREEN);
    } else {
        signal_led_set(SIG_LED_OFF);
    }
}

/**
 * @brief Rozłącza sesję Wi-Fi STA bez automatycznego wznawiania i synchronizuje kanał z Hostem.
 */
static void disconnect_wifi_keep_espnow() {
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false);
    delay(WIFI_DISCONNECT_SETTLE_MS);
    esp_wifi_set_ps(WIFI_PS_NONE);
    radio_espnow_sync_channel(&tx_packet_sequence);
}

/**
 * @brief Przełącza ręczny tryb serwisowy OTA (łączy Wi-Fi STA przy wejściu i rozłącza przy wyjściu).
 */
static void toggle_ota_mode() {
    ota_service_mode_active = !ota_service_mode_active;
    if (ota_service_mode_active) {
        ota_server_initialized = false;
        WiFi.setAutoReconnect(true);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        restore_idle_led();
        signal_beep_high(OTA_TOGGLE_BEEP_MS);
        if (Serial) {
            Serial.printf("[%lu ms] [OTA] OTA WLACZONA - laczenie z Wi-Fi...\n", millis());
        }
    } else {
        ota_server_initialized = false;
        disconnect_wifi_keep_espnow();
        restore_idle_led();
        signal_beep_low(OTA_TOGGLE_BEEP_MS);
        if (Serial) {
            Serial.printf("[%lu ms] [OTA] OTA WYLACZONA - Wi-Fi rozlaczone\n", millis());
        }
    }
}

/**
 * @brief Obsługuje przycisk serwisowy PIN_BUTTON: 2..4 s przełączenie OTA, powyżej 4 s anulowanie.
 */
static void handle_button() {
    bool     raw_button_low = (digitalRead(PIN_BUTTON) == LOW);
    uint32_t now_ms         = millis();

    if (raw_button_low && !button_is_pressed) {
        button_is_pressed       = true;
        button_active_zone      = BUTTON_ZONE_NONE;
        button_pressed_since_ms = now_ms;
    } else if (raw_button_low && button_is_pressed) {
        uint32_t held_duration_ms = now_ms - button_pressed_since_ms;
        if (held_duration_ms >= BUTTON_CANCEL_MIN_HOLD_MS && button_active_zone != BUTTON_ZONE_CANCELLED) {
            button_active_zone = BUTTON_ZONE_CANCELLED;
            restore_idle_led();
        } else if (held_duration_ms >= BUTTON_OTA_MIN_HOLD_MS &&
                   held_duration_ms < BUTTON_CANCEL_MIN_HOLD_MS &&
                   button_active_zone != BUTTON_ZONE_OTA_MODE) {
            button_active_zone = BUTTON_ZONE_OTA_MODE;
            signal_led_set(SIG_LED_GREEN);
            signal_beep_high(BUTTON_ZONE_FEEDBACK_BEEP_MS);
        }
    } else if (!raw_button_low && button_is_pressed) {
        uint32_t held_duration_ms = now_ms - button_pressed_since_ms;
        button_is_pressed         = false;
        button_active_zone        = BUTTON_ZONE_NONE;

        if (held_duration_ms < BUTTON_DEBOUNCE_MS) {
            return;
        } else if (held_duration_ms >= BUTTON_OTA_MIN_HOLD_MS && held_duration_ms < BUTTON_CANCEL_MIN_HOLD_MS) {
            toggle_ota_mode();
        } else {
            restore_idle_led();
            if (held_duration_ms >= BUTTON_CANCEL_MIN_HOLD_MS && Serial) {
                Serial.printf("[%lu ms] [BTN] Akcja anulowana (powyzej 4 s)\n", millis());
            }
        }
    }
}

/**
 * @brief Steruje lokalną diodą RGB i syreną odpowiednio do poziomu zagrożenia gazowego.
 * @param level Aktualny stan logiczny z wyliczenia GasLevel_t.
 */
static void apply_gas_outputs(uint8_t level) {
    if (level == GAS_ALARM) {
        signal_led_set(SIG_LED_ALARM_RB);
        signal_buzzer_set(SIG_BUZ_ALARM);
    } else if (level == GAS_WARN) {
        signal_buzzer_set(SIG_BUZ_OFF);
        signal_led_set(SIG_LED_YELLOW);
        signal_beep_low(GAS_WARN_BEEP_DURATION_MS);
    } else {
        signal_buzzer_set(SIG_BUZ_OFF);
        restore_idle_led();
    }
}

/**
 * @brief Buduje i wysyła zaszyfrowany pakiet Unicast ze stanem czujnika gazu do Hosta.
 * @param command Typ komunikatu (CMD_HEARTBEAT lub CMD_GAS_EVENT).
 * @param raw_adc Uśredniony odczyt przetwornika ADC.
 * @param level   Aktualny stan logiczny GasLevel_t.
 */
static void send_gas_packet(PacketCmd command, uint16_t raw_adc, uint8_t level) {
    EspNowPacket_t packet = {};
    packet.source_type         = TYPE_GAS;
    packet.command             = command;
    packet.sequence_number     = ++tx_packet_sequence;
    packet.payload.gas.raw_adc = raw_adc;
    packet.payload.gas.level   = level;

    bool tx_success = radio_espnow_send_reliable(MAC_HOST, &packet, GAS_PACKET_MAX_RETRIES);
    if (!tx_success && Serial) {
        Serial.printf("[%lu ms] [ERR] ESP-NOW TX fail (cmd=%u)\n", millis(), (unsigned)command);
    }
    if (command == CMD_HEARTBEAT) {
        radio_espnow_track_heartbeat(&tx_packet_sequence, tx_success, !ota_service_mode_active);
    }
}

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
    // Wyłączenie blokującego timeoutu TX w sterowniku HWCDC przy zamkniętym monitorze USB
    Serial.setTxTimeoutMs(0);
#endif
    delay(BOOT_SERIAL_DELAY_MS);
    boot_timestamp_ms = millis();
    if (Serial) {
        Serial.printf("[%lu ms] [BOOT] Gas Node start (nagrzewanie MQ-2: 30 s)\n", boot_timestamp_ms);
    }

    peripherals_init();
    signal_io_init();

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setHostname("gas_node");
    WiFi.disconnect(false);
    delay(WIFI_DISCONNECT_SETTLE_MS);

    if (radio_espnow_init() && radio_espnow_add_peer(MAC_HOST)) {
        radio_espnow_sync_channel(&tx_packet_sequence);
        if (Serial) {
            Serial.printf("[%lu ms] [ESPNOW] AES-128 Unicast gotowy MAC=%s\n",
                          millis(), WiFi.macAddress().c_str());
        }
    }
}

void loop() {
    if (ota_service_mode_active) {
        if (!ota_server_initialized && WiFi.status() == WL_CONNECTED) {
            ota_init("gas_node");
            ota_server_initialized = true;
            if (Serial) {
                Serial.printf("[%lu ms] [OTA] Gotowe do wgrywania (IP=%s, CH=%d)\n",
                              millis(), WiFi.localIP().toString().c_str(), WiFi.channel());
            }
        }
        if (ota_server_initialized) {
            ota_handle();
        }
    }

    signal_io_tick();
    handle_button();
    uint32_t now_ms = millis();

    if ((now_ms - last_sample_ms) >= GAS_SAMPLE_INTERVAL_MS) {
        last_sample_ms   = now_ms;
        last_gas_raw_adc = mq2_read_raw_adc();

        // Blokada wyzwalania fałszywych alarmów w trakcie pierwszych 30 s wygrzewania sensora MQ-2
        uint8_t next_gas_level = GAS_WARMUP;
        if ((now_ms - boot_timestamp_ms) >= GAS_WARMUP_DURATION_MS) {
            uint8_t previous_eval_level = (current_gas_level == GAS_WARMUP) ? GAS_OK : current_gas_level;
            next_gas_level = gas_eval_level(
                previous_eval_level,
                last_gas_raw_adc,
                THRESHOLD_GAS_WARN_RAW,
                THRESHOLD_GAS_ALARM_RAW,
                THRESHOLD_GAS_HYST_RAW
            );
        }

        if (next_gas_level != current_gas_level) {
            if (Serial) {
                Serial.printf("[%lu ms] [GAS] Zmiana stanu: %u -> %u (ADC=%u)\n",
                              now_ms, (unsigned)current_gas_level, (unsigned)next_gas_level, (unsigned)last_gas_raw_adc);
            }
            current_gas_level = next_gas_level;
            apply_gas_outputs(current_gas_level);
            send_gas_packet(CMD_GAS_EVENT, last_gas_raw_adc, current_gas_level);
        }
    }

    if ((now_ms - last_heartbeat_ms) >= HEARTBEAT_INTERVAL_MS) {
        last_heartbeat_ms = now_ms;
        send_gas_packet(CMD_HEARTBEAT, last_gas_raw_adc, current_gas_level);
    }

    delay(MAIN_LOOP_PERIOD_MS);
}