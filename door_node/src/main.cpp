/**
 * @file main.cpp
 * @brief Program główny satelity kontroli dostępu Door Node (ESP32-C6 + kontaktron + klawiatura I2C):
 *        maszyna stanów strefy wejściowej, 1-sekundowe wyciszanie syreny podczas wpisywania kodu PIN,
 *        ręczny tryb serwisowy OTA (2..4 s) oraz automatyczna synchronizacja kanału ESP-NOW.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <string.h>
#include "esp_wifi.h"
#include "board_config.h"
#include "wifi_mqtt_config.h"
#include "ota_manager.h"
#include "keypad_i2c.h"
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
static const uint32_t ENTRY_COUNTDOWN_DURATION_MS    = 10000UL;  ///< Czas na wpisanie kodu PIN po otwarciu uzbrojonych drzwi (10 s)
static const uint32_t ALARM_SIREN_MAX_DURATION_MS    = 300000UL; ///< Maksymalny czas ciągłej pracy syreny alarmowej (5 min)
static const uint32_t SIREN_KEY_MUTE_DURATION_MS     = 1000UL;   ///< Czas chwilowego wyciszenia syreny podczas wpisywania PIN-u (1 s)
static const uint32_t HEARTBEAT_INTERVAL_MS          = 1000UL;   ///< Interwał wysyłki pakietu obecności CMD_HEARTBEAT (ms)
static const uint32_t REED_DEBOUNCE_DURATION_MS      = 40UL;     ///< Czas eliminacji drgań styków kontaktronu (ms)
static const uint8_t  PIN_CODE_MAX_LENGTH            = 4U;       ///< Długość kodu PIN (liczba cyfr)
static const uint8_t  DOOR_PACKET_MAX_RETRIES        = 4U;       ///< Maksymalna liczba prób transmisji pakietu zdarzeniowego CMD_DOOR_EVENT
static const uint8_t  DOOR_HEARTBEAT_MAX_RETRIES     = 2U;       ///< Maksymalna liczba prób transmisji cyklicznego pakietu CMD_HEARTBEAT
static const uint16_t BEEP_CONFIRM_DURATION_MS       = 200U;     ///< Czas sygnału dźwiękowego potwierdzenia operacji (ms)
static const uint16_t BEEP_WARN_DURATION_MS          = 150U;     ///< Czas sygnału ostrzegawczego przy otwarciu uzbrojonych drzwi (ms)
static const uint16_t BEEP_ERROR_DURATION_MS         = 300U;     ///< Czas niskiego sygnału odrzucenia błędnego kodu PIN (ms)
static const uint32_t MAIN_LOOP_PERIOD_MS            = 4UL;      ///< Okres pojedynczego obiegu pętli głównej Arduino loop() (250 Hz)

/// Strefy czasowe przytrzymania przycisku serwisowego.
typedef enum : uint8_t {
    BUTTON_ZONE_NONE = 0,  ///< Brak aktywnej strefy przytrzymania (poniżej 2 s)
    BUTTON_ZONE_OTA_MODE,  ///< Strefa 2..4 s: przełączenie trybu serwisowego OTA (dioda zielona)
    BUTTON_ZONE_CANCELLED  ///< Strefa powyżej 4 s: bezpieczne anulowanie operacji
} ButtonHoldZone_t;

static DoorState_t      door_state              = DOOR_DISARMED;    ///< Bieżący stan maszyny bezpieczeństwa drzwi
static bool             arm_pending             = false;            ///< Flaga oczekiwania na domknięcie drzwi po wciśnięciu 'A'
static bool             alarm_siren_silenced    = false;            ///< Flaga trwałego wyciszenia syreny po upływie 5 min alarmu
static uint32_t         siren_mute_until_ms     = 0;                ///< Znacznik czasu końca 1 s wyciszenia podczas wpisywania PIN-u
static uint32_t         state_entered_ms        = 0;                ///< Znacznik czasu (millis) wejścia w stan COUNTDOWN lub ALARM
static uint32_t         tx_packet_sequence      = 0;                ///< Monotoniczny licznik wysłanych ramek ESP-NOW
static uint32_t         last_heartbeat_ms       = 0;                ///< Znacznik czasu (millis) ostatniego pakietu Heartbeat
static bool             ota_server_initialized  = false;            ///< Flaga uruchomionego serwera ArduinoOTA w bieżącej sesji
static bool             ota_service_mode_active = false;            ///< Flaga aktywnego ręcznego trybu serwisowego OTA
static bool             button_is_pressed       = false;            ///< Flaga aktualnie wciśniętego przycisku fizycznego
static ButtonHoldZone_t button_active_zone      = BUTTON_ZONE_NONE; ///< Ostatnio zasygnalizowana strefa przytrzymania przycisku
static uint32_t         button_pressed_since_ms = 0;                ///< Znacznik czasu (millis) wykrycia wciśnięcia przycisku

static bool             reed_switch_closed      = true;             ///< Odfiltrowany stan kontaktronu (true = drzwi zamknięte)
static bool             reed_last_raw_closed    = true;             ///< Poprzedni surowy odczyt pinu kontaktronu
static uint32_t         reed_change_ms          = 0;                ///< Znacznik czasu (millis) ostatniej zmiany surowego stanu pinu

static char             pin_buffer[PIN_CODE_MAX_LENGTH + 1U] = {0}; ///< Bufor aktualnie wpisywanych cyfr kodu PIN
static uint8_t          pin_length                           = 0;   ///< Liczba cyfr wprowadzonych do bufora

/**
 * @brief Przywraca sygnalizację LED z zachowaniem priorytetu stanów śluzy drzwiowej nad trybem OTA.
 */
static void restore_idle_led() {
    if (door_state == DOOR_ALARM) {
        signal_led_set(alarm_siren_silenced ? SIG_LED_RED : SIG_LED_ALARM_RB);
    } else if (door_state == DOOR_COUNTDOWN) {
        signal_led_set(SIG_LED_BLINK_RED);
    } else if (door_state == DOOR_ARMED) {
        signal_led_set(SIG_LED_RED);
    } else if (arm_pending) {
        signal_led_set(SIG_LED_BLINK_BLUE);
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
 * @brief Konwertuje kod stanu drzwi na czytelną etykietę tekstową dla logów diagnostycznych.
 */
static const char* door_state_to_str(DoorState_t state) {
    switch (state) {
        case DOOR_ARMED:     return "ARMED";
        case DOOR_COUNTDOWN: return "COUNTDOWN";
        case DOOR_ALARM:     return "ALARM";
        default:             return "DISARMED";
    }
}

/**
 * @brief Buduje i wysyła zaszyfrowany pakiet Unicast ze stanem śluzy drzwiowej do Hosta.
 * @param command Typ komunikatu (CMD_HEARTBEAT lub CMD_DOOR_EVENT).
 */
static void send_door_packet(PacketCmd command) {
    EspNowPacket_t packet = {};
    packet.source_type            = TYPE_DOOR;
    packet.command                = command;
    packet.sequence_number        = ++tx_packet_sequence;
    packet.payload.door.state     = (uint8_t)door_state;
    packet.payload.door.reed_open = reed_switch_closed ? 0 : 1;

    uint8_t max_retries = (command == CMD_HEARTBEAT) ? DOOR_HEARTBEAT_MAX_RETRIES : DOOR_PACKET_MAX_RETRIES;
    bool tx_success = radio_espnow_send_reliable(MAC_HOST, &packet, max_retries);
    if (!tx_success && Serial) {
        Serial.printf("[%lu ms] [ERR] ESP-NOW TX fail (cmd=%u)\n", millis(), (unsigned)command);
    }
    if (command == CMD_HEARTBEAT) {
        radio_espnow_track_heartbeat(&tx_packet_sequence, tx_success, !ota_service_mode_active);
    }
}

/**
 * @brief Przełącza stan maszyny bezpieczeństwa drzwi, aktualizuje wyjścia LED/buzzer i raportuje zmianę.
 * @param next_state Docelowy stan z wyliczenia DoorState_t.
 */
static void set_door_state(DoorState_t next_state) {
    door_state           = next_state;
    state_entered_ms     = millis();
    alarm_siren_silenced = false;
    siren_mute_until_ms  = 0;
    pin_length           = 0;
    pin_buffer[0]        = '\0';

    switch (next_state) {
        case DOOR_DISARMED:
            arm_pending = false;
            signal_buzzer_set(SIG_BUZ_OFF);
            restore_idle_led();
            signal_beep_high(BEEP_CONFIRM_DURATION_MS);
            break;

        case DOOR_ARMED:
            arm_pending = false;
            signal_buzzer_set(SIG_BUZ_OFF);
            signal_led_set(SIG_LED_RED);
            signal_beep_high(BEEP_CONFIRM_DURATION_MS);
            break;

        case DOOR_COUNTDOWN:
            signal_buzzer_set(SIG_BUZ_OFF);
            signal_led_set(SIG_LED_BLINK_RED);
            signal_beep_low(BEEP_WARN_DURATION_MS);
            break;

        case DOOR_ALARM:
            signal_led_set(SIG_LED_ALARM_RB);
            signal_buzzer_set(SIG_BUZ_ALARM);
            break;
    }

    if (Serial) {
        Serial.printf("[%lu ms] [DOOR] Stan -> %s (reed=%s)\n",
                      millis(), door_state_to_str(door_state), reed_switch_closed ? "CLOSED" : "OPEN");
    }
    send_door_packet(CMD_DOOR_EVENT);
}

/**
 * @brief Filtruje drgania styków kontaktronu i wykrywa stabilną zmianę położenia drzwi.
 * @return true wyłącznie przy zatwierdzonej zmianie stanu kontaktronu.
 */
static bool update_reed_switch() {
    bool     raw_closed = (digitalRead(PIN_REED_DOOR) == DOOR_CLOSED_PIN_STATE);
    uint32_t now_ms     = millis();

    if (raw_closed != reed_last_raw_closed) {
        reed_last_raw_closed = raw_closed;
        reed_change_ms       = now_ms;
    }

    if ((now_ms - reed_change_ms) >= REED_DEBOUNCE_DURATION_MS && raw_closed != reed_switch_closed) {
        reed_switch_closed = raw_closed;
        if (Serial) {
            Serial.printf("[%lu ms] [DOOR] Kontaktron: %s\n", now_ms, reed_switch_closed ? "CLOSED" : "OPEN");
        }
        return true;
    }
    return false;
}

/**
 * @brief Obsługuje znaki z klawiatury dotykowej I2C, w tym 1-sekundowe wyciszenie syreny w trakcie alarmu.
 * @param key Znak odczytany z klawiatury matrycowej.
 */
static void handle_keypad_char(char key) {
    if (door_state == DOOR_DISARMED) {
        if (key == DOOR_KEY_ARM) {
            if (reed_switch_closed) {
                set_door_state(DOOR_ARMED);
            } else {
                arm_pending = true;
                signal_led_set(SIG_LED_BLINK_BLUE);
                signal_beep_high(BEEP_CONFIRM_DURATION_MS);
                if (Serial) {
                    Serial.printf("[%lu ms] [DOOR] Oczekiwanie na zamkniecie drzwi do uzbrojenia\n", millis());
                }
            }
        } else if (arm_pending && key == DOOR_KEY_CONFIRM) {
            arm_pending = false;
            restore_idle_led();
            signal_beep_low(BEEP_WARN_DURATION_MS);
            if (Serial) {
                Serial.printf("[%lu ms] [DOOR] Anulowano uzbrajanie\n", millis());
            }
        } else {
            signal_beep_high(BEEP_CONFIRM_DURATION_MS);
        }
        return;
    }

    // W stanie alarmu każde dotknięcie klawisza wycisza syrenę na 1 s i emituje sygnał potwierdzenia
    if (door_state == DOOR_ALARM && !alarm_siren_silenced) {
        signal_buzzer_set(SIG_BUZ_OFF);
        siren_mute_until_ms = millis() + SIREN_KEY_MUTE_DURATION_MS;
        signal_beep_high(BEEP_CONFIRM_DURATION_MS);
    }

    if (key >= '0' && key <= '9') {
        if (pin_length >= PIN_CODE_MAX_LENGTH) {
            pin_length = 0;
        }
        pin_buffer[pin_length++] = key;
        pin_buffer[pin_length]   = '\0';
    } else if (key == DOOR_KEY_CONFIRM) {
        if (door_check_pin(pin_buffer, DOOR_PIN_CODE)) {
            if (Serial) {
                Serial.printf("[%lu ms] [DOOR] Poprawny PIN -> rozbrojenie\n", millis());
            }
            set_door_state(DOOR_DISARMED);
        } else {
            if (Serial) {
                Serial.printf("[%lu ms] [DOOR] Bledny PIN\n", millis());
            }
            pin_length    = 0;
            pin_buffer[0] = '\0';
            signal_beep_low(BEEP_ERROR_DURATION_MS);
            if (door_state == DOOR_ALARM && !alarm_siren_silenced) {
                siren_mute_until_ms = 0;
                signal_buzzer_set(SIG_BUZ_ALARM);
            }
        }
    } else {
        pin_length    = 0;
        pin_buffer[0] = '\0';
    }
}

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
    // Wyłączenie blokującego timeoutu TX w sterowniku HWCDC przy zamkniętym monitorze USB
    Serial.setTxTimeoutMs(0);
#endif
    delay(BOOT_SERIAL_DELAY_MS);
    if (Serial) {
        Serial.printf("[%lu ms] [BOOT] Door Node start\n", millis());
    }

    pinMode(PIN_REED_DOOR, INPUT_PULLUP);
    pinMode(PIN_BUTTON, INPUT_PULLUP);
    signal_io_init();

    reed_switch_closed   = (digitalRead(PIN_REED_DOOR) == DOOR_CLOSED_PIN_STATE);
    reed_last_raw_closed = reed_switch_closed;

    if (keypad_i2c_init()) {
        if (Serial) {
            Serial.printf("[%lu ms] [BOOT] Klawiatura I2C 0x%02X OK\n", millis(), KEYPAD_I2C_ADDRESS);
        }
    } else if (Serial) {
        Serial.printf("[%lu ms] [ERR] Brak klawiatury I2C 0x%02X\n", millis(), KEYPAD_I2C_ADDRESS);
    }

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setHostname("door_node");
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
            ota_init("door_node");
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

    if (update_reed_switch()) {
        if (door_state == DOOR_DISARMED && arm_pending && reed_switch_closed) {
            set_door_state(DOOR_ARMED);
        } else if (door_state == DOOR_ARMED && !reed_switch_closed) {
            set_door_state(DOOR_COUNTDOWN);
        } else {
            send_door_packet(CMD_DOOR_EVENT);
        }
    }

    char key = keypad_i2c_poll_key();
    if (key != '\0') {
        handle_keypad_char(key);
    }

    // Wznowienie ciągłego dźwięku syreny po upływie 1 s bezczynności na klawiaturze
    if (door_state == DOOR_ALARM && !alarm_siren_silenced &&
        siren_mute_until_ms != 0 && (int32_t)(now_ms - siren_mute_until_ms) >= 0) {
        siren_mute_until_ms = 0;
        signal_buzzer_set(SIG_BUZ_ALARM);
    }

    if (door_state == DOOR_COUNTDOWN && (now_ms - state_entered_ms) >= ENTRY_COUNTDOWN_DURATION_MS) {
        if (Serial) {
            Serial.printf("[%lu ms] [DOOR] Brak kodu PIN w 10 s -> ALARM\n", now_ms);
        }
        set_door_state(DOOR_ALARM);
    } else if (door_state == DOOR_ALARM && !alarm_siren_silenced &&
               (now_ms - state_entered_ms) >= ALARM_SIREN_MAX_DURATION_MS) {
        alarm_siren_silenced = true;
        siren_mute_until_ms  = 0;
        signal_buzzer_set(SIG_BUZ_OFF);
        signal_led_set(SIG_LED_RED);
        if (Serial) {
            Serial.printf("[%lu ms] [DOOR] Wyciszenie syreny po 5 min (oczekiwanie na PIN)\n", now_ms);
        }
    }

    if ((now_ms - last_heartbeat_ms) >= HEARTBEAT_INTERVAL_MS) {
        last_heartbeat_ms = now_ms;
        send_door_packet(CMD_HEARTBEAT);
    }

    delay(MAIN_LOOP_PERIOD_MS);
}