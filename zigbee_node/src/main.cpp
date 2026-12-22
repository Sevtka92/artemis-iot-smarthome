/**
 * @file main.cpp
 * @brief Program główny węzła koordynatora Zigbee (ESP32-C6): obsługa 3-strefowego przycisku
 *        wielofunkcyjnego (parowanie / ręczne OTA / Factory Reset), cykliczne odpytywanie ZCL,
 *        filtr duplikatów sequence_number oraz automatyczna synchronizacja kanału ESP-NOW.
 */

#include <Arduino.h>
#include <WiFi.h>
#include "esp_coexist.h"
#include "esp_wifi.h"
#include "board_config.h"
#include "wifi_mqtt_config.h"
#include "ota_manager.h"
#include "signal_io.h"
#include "esp_now_protocol.h"
#include "radio_espnow.h"
#include "zigbee_manager.h"

static const uint32_t SERIAL_BAUD_RATE             = 115200UL; ///< Prędkość transmisji portu szeregowego UART (bps)
static const uint32_t BOOT_SERIAL_DELAY_MS         = 300UL;    ///< Opóźnienie stabilizacji konsoli szeregowej po starcie (ms)
static const uint32_t WIFI_BOOT_CONNECT_TIMEOUT_MS = 6000UL;   ///< Limit czasu oczekiwania na skojarzenie Wi-Fi STA przy starcie (ms)
static const uint32_t WIFI_POLL_INTERVAL_MS        = 200UL;    ///< Okres sprawdzania statusu Wi-Fi w pętli startowej (ms)
static const uint32_t WIFI_DISCONNECT_SETTLE_MS    = 100UL;    ///< Czas stabilizacji sterownika po zatrzymaniu próby łączenia STA (ms)
static const uint32_t WIFI_RECONNECT_INTERVAL_MS   = 20000UL;  ///< Odstęp między okresowymi próbami wznowienia połączenia Wi-Fi STA (ms)
static const uint32_t BUTTON_DEBOUNCE_MS           = 40UL;     ///< Czas eliminacji drgań styków przycisku fizycznego (ms)
static const uint32_t BUTTON_OTA_MIN_HOLD_MS       = 2000UL;   ///< Dolny próg strefy ręcznego trybu OTA (2 s, dioda zielona)
static const uint32_t BUTTON_RESET_MIN_HOLD_MS     = 4000UL;   ///< Dolny próg strefy Factory Reset (4 s, dioda czerwona)
static const uint32_t BUTTON_CANCEL_MIN_HOLD_MS    = 6000UL;   ///< Próg bezpiecznego anulowania operacji przy długim trzymaniu przycisku (6 s, dioda wyłączona)
static const uint16_t BUTTON_ZONE_FEEDBACK_BEEP_MS = 80U;      ///< Czas krótkiego sygnału dźwiękowego przy zmianie strefy przycisku (ms)
static const uint16_t OTA_TOGGLE_BEEP_MS           = 200U;     ///< Czas sygnału dźwiękowego przełączenia trybu serwisowego OTA (ms)
static const uint32_t HEARTBEAT_INTERVAL_MS        = 1000UL;   ///< Interwał wysyłki pakietu obecności CMD_HEARTBEAT (ms)
static const uint32_t ZIGBEE_POLL_INTERVAL_MS       = 3000UL;   ///< Interwał zapasowego odpytywania atrybutów ZCL On/Off (ms)
static const uint8_t  HEARTBEAT_MAX_RETRIES         = 2U;       ///< Maksymalna liczba prób transmisji pojedynczego Heartbeatu
static const uint8_t  WIFI_ZOMBIE_HB_FAIL_THRESHOLD = 10U;      ///< Liczba kolejnych błędów HB wymuszająca rozłączenie martwej sesji STA
static const uint32_t MAIN_LOOP_PERIOD_MS           = 10UL;     ///< Okres pojedynczego obiegu pętli głównej Arduino loop() (ms)

/// Strefy czasowe przytrzymania przycisku wielofunkcyjnego.
typedef enum : uint8_t {
    BUTTON_ZONE_NONE = 0,      ///< Krótkie wciśnięcie (poniżej 2 s): otwarcie/zamknięcie okna parowania Zigbee
    BUTTON_ZONE_OTA_MODE,      ///< Strefa 2..4 s: przełączenie trybu serwisowego OTA (dioda zielona)
    BUTTON_ZONE_FACTORY_RESET, ///< Strefa 4..6 s: przywrócenie ustawień fabrycznych (dioda czerwona)
    BUTTON_ZONE_CANCELLED      ///< Strefa powyżej 6 s: bezpieczne anulowanie operacji
} ButtonHoldZone_t;

static uint32_t         tx_packet_sequence      = 0;                ///< Monotoniczny licznik wysłanych ramek Heartbeat
static uint32_t         last_heartbeat_ms       = 0;                ///< Znacznik czasu (millis) ostatniego Heartbeatu
static uint32_t         last_host_rx_sequence   = 0;                ///< Numer sekwencyjny ostatnio przetworzonego rozkazu z Hosta
static bool             has_host_rx_sequence    = false;            ///< Flaga odebrania co najmniej jednej ramki rozkazu od Hosta
static uint32_t         last_zigbee_poll_ms     = 0;                ///< Znacznik czasu (millis) ostatniego odpytania ZCL
static uint32_t         last_wifi_reconnect_ms  = 0;                ///< Znacznik czasu (millis) ostatniego stanu połączenia lub próby wznowienia Wi-Fi
static uint8_t          hb_fail_streak          = 0U;               ///< Licznik kolejnych błędów Heartbeatu podczas aktywnego statusu WL_CONNECTED
static bool             ota_server_initialized  = false;            ///< Flaga uruchomionego serwera ArduinoOTA w bieżącej sesji
static bool             ota_service_mode_active = false;            ///< Flaga aktywnego ręcznego trybu serwisowego OTA
static wl_status_t      last_ota_wifi_status    = WL_IDLE_STATUS;   ///< Ostatni status sterownika Wi-Fi podczas łączenia w trybie OTA
static bool             button_is_pressed       = false;            ///< Flaga aktualnie wciśniętego przycisku fizycznego
static ButtonHoldZone_t button_active_zone      = BUTTON_ZONE_NONE; ///< Ostatnio zasygnalizowana strefa przytrzymania przycisku
static uint32_t         button_pressed_since_ms = 0;                ///< Znacznik czasu (millis) wykrycia wciśnięcia przycisku

/**
 * @brief Przywraca sygnalizację LED odpowiadającą bieżącemu trybowi pracy węzła z zachowaniem priorytetu OTA.
 */
static void restore_idle_led() {
    if (ota_service_mode_active)  signal_led_set(SIG_LED_GREEN);
    else if (zigbee_is_pairing()) signal_led_set(SIG_LED_BLINK_BLUE);
    else                          signal_led_set(SIG_LED_OFF);
}

/**
 * @brief Przełącza ręczny tryb serwisowy OTA przy zachowaniu skojarzenia Wi-Fi STA dla arbitra koegzystencji.
 */
static void toggle_ota_mode() {
    ota_service_mode_active = !ota_service_mode_active;
    if (ota_service_mode_active) {
        if (zigbee_is_pairing()) zigbee_close_pairing();
#if defined(CONFIG_ESP_COEX_SW_COEXIST_ENABLE) || defined(CONFIG_SW_COEXIST_ENABLE)
        esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
#endif
        last_ota_wifi_status = WL_IDLE_STATUS;
        if (WiFi.status() != WL_CONNECTED) {
            WiFi.reconnect();
        }
        signal_led_set(SIG_LED_GREEN);
        signal_beep_high(OTA_TOGGLE_BEEP_MS);
        if (Serial) {
            Serial.printf("[%lu ms] [OTA] OTA WLACZONA\n", millis());
        }
    } else {
        esp_wifi_set_ps(WIFI_PS_NONE);
        signal_led_set(SIG_LED_OFF);
        signal_beep_low(OTA_TOGGLE_BEEP_MS);
        if (Serial) {
            Serial.printf("[%lu ms] [OTA] OTA WYLACZONA\n", millis());
        }
    }
}

/**
 * @brief Obsługuje 3 strefy przytrzymania przycisku: poniżej 2 s parowanie, 2..4 s OTA, 4..6 s Factory Reset.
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
            signal_led_set(SIG_LED_OFF);
        } else if (held_duration_ms >= BUTTON_RESET_MIN_HOLD_MS &&
                   held_duration_ms < BUTTON_CANCEL_MIN_HOLD_MS &&
                   button_active_zone != BUTTON_ZONE_FACTORY_RESET) {
            button_active_zone = BUTTON_ZONE_FACTORY_RESET;
            signal_led_set(SIG_LED_RED);
            signal_beep_low(BUTTON_ZONE_FEEDBACK_BEEP_MS);
        } else if (held_duration_ms >= BUTTON_OTA_MIN_HOLD_MS &&
                   held_duration_ms < BUTTON_RESET_MIN_HOLD_MS &&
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
        } else if (held_duration_ms < BUTTON_OTA_MIN_HOLD_MS) {
            if (!ota_service_mode_active) {
                if (zigbee_is_pairing()) zigbee_close_pairing();
                else                     zigbee_open_pairing(ZIGBEE_PERMIT_JOIN_DEFAULT_SECONDS);
            } else {
                restore_idle_led();
            }
        } else if (held_duration_ms < BUTTON_RESET_MIN_HOLD_MS) {
            toggle_ota_mode();
        } else if (held_duration_ms < BUTTON_CANCEL_MIN_HOLD_MS) {
            zigbee_factory_reset();
        } else {
            restore_idle_led();
            if (Serial) {
                Serial.printf("[%lu ms] [BTN] Akcja anulowana (powyzej 6 s)\n", millis());
            }
        }
    }
}

/**
 * @brief Przetwarza kolejkowane rozkazy sterujące (CMD_ZB_SET, CMD_ZB_REQ_ALL) odebrane od Hosta.
 */
static void process_incoming_espnow_commands() {
    RadioRxMessage_t rx_message;
    while (radio_rx_queue != NULL && xQueueReceive(radio_rx_queue, &rx_message, 0) == pdPASS) {
        if (rx_message.packet.source_type != TYPE_HOST) continue;

        // Odrzucenie zduplikowanych retransmisji warstwy łącza o tym samym numerze sekwencyjnym
        if (has_host_rx_sequence && rx_message.packet.sequence_number == last_host_rx_sequence) {
            continue;
        }
        last_host_rx_sequence = rx_message.packet.sequence_number;
        has_host_rx_sequence  = true;

        if (rx_message.packet.command == CMD_ZB_SET) {
            zigbee_set_slot(
                rx_message.packet.payload.zigbee_command.slot_id,
                rx_message.packet.payload.zigbee_command.target_on != 0
            );
        } else if (rx_message.packet.command == CMD_ZB_REQ_ALL) {
            if (Serial) {
                Serial.printf("[%lu ms] [ZB] Host zazadal odswiezenia i pelnej listy slotow\n", millis());
            }
            zigbee_poll_all_states();
            zigbee_sync_all_slots_to_host();
        }
    }
}

/**
 * @brief Wysyła cykliczny pakiet obecności CMD_HEARTBEAT do Hosta i deleguje kontrolę kanału do radio_espnow_track_heartbeat().
 */
static void send_periodic_heartbeat(uint32_t now_ms) {
    if ((now_ms - last_heartbeat_ms) < HEARTBEAT_INTERVAL_MS) return;
    last_heartbeat_ms = now_ms;

    uint8_t  active_slots_count = 0;
    uint16_t state_bitmask      = 0;
    zigbee_get_heartbeat_stats(&active_slots_count, &state_bitmask);

    EspNowPacket_t heartbeat_packet = {};
    heartbeat_packet.source_type                        = TYPE_ZIGBEE_RELAY;
    heartbeat_packet.command                            = CMD_HEARTBEAT;
    heartbeat_packet.sequence_number                    = ++tx_packet_sequence;
    heartbeat_packet.payload.zigbee_heartbeat.active_slots   = active_slots_count;
    heartbeat_packet.payload.zigbee_heartbeat.pairing_active = zigbee_is_pairing() ? 1U : 0U;
    heartbeat_packet.payload.zigbee_heartbeat.state_mask     = state_bitmask;

    bool tx_success = radio_espnow_send_reliable(MAC_HOST, &heartbeat_packet, HEARTBEAT_MAX_RETRIES);
    if (tx_success) {
        hb_fail_streak = 0U;
        // if (Serial) Serial.printf("[%lu ms] [T1-TX] HB OK seq=%lu CH=%d\n", millis(), (unsigned long)heartbeat_packet.sequence_number, WiFi.channel());
    } else {
        if (Serial) {
            Serial.printf("[%lu ms] [ERR] ESP-NOW HB TX fail (CH=%d)\n", millis(), WiFi.channel());
        }
        // Wymuszenie zrzucenia martwej sesji STA (zombie association), aby odblokować skanowanie kanałów 1..13
        if (WiFi.status() == WL_CONNECTED && ++hb_fail_streak >= WIFI_ZOMBIE_HB_FAIL_THRESHOLD) {
            hb_fail_streak = 0U;
            WiFi.disconnect(false);
            if (Serial) {
                Serial.printf("[%lu ms] [WIFI] Wykryto martwa sesje STA - rozlaczanie\n", millis());
            }
        }
    }
    radio_espnow_track_heartbeat(&tx_packet_sequence, tx_success, !ota_service_mode_active && !zigbee_is_pairing());
}

void setup() {
    Serial.begin(SERIAL_BAUD_RATE);
#if ARDUINO_USB_CDC_ON_BOOT && ARDUINO_USB_MODE
    // Wyłączenie blokującego timeoutu TX w sterowniku HWCDC przy zamkniętym monitorze USB
    Serial.setTxTimeoutMs(0);
#endif
    delay(BOOT_SERIAL_DELAY_MS);
    if (Serial) {
        Serial.printf("[%lu ms] [BOOT] Zigbee Node start\n", millis());
    }

    pinMode(PIN_BUTTON, INPUT_PULLUP);
    signal_io_init();

    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setHostname("zigbee_node");
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    uint32_t wifi_wait_start_ms = millis();
    // Pętla startowa oczekująca na skojarzenie STA w celu ustabilizowania okien arbitra koegzystencji 2.4 GHz
    while (WiFi.status() != WL_CONNECTED && (millis() - wifi_wait_start_ms) < WIFI_BOOT_CONNECT_TIMEOUT_MS) {
        delay(WIFI_POLL_INTERVAL_MS);
    }

    if (WiFi.status() == WL_CONNECTED) {
        esp_wifi_set_ps(WIFI_PS_NONE);
        if (Serial) {
            Serial.printf("[%lu ms] [BOOT] WiFi OK IP=%s CH=%d\n",
                          millis(), WiFi.localIP().toString().c_str(), WiFi.channel());
        }
    } else {
        WiFi.disconnect(false);
        delay(WIFI_DISCONNECT_SETTLE_MS);
        if (Serial) {
            Serial.printf("[%lu ms] [BOOT] WiFi timeout - tryb ESP-NOW\n", millis());
        }
    }
    last_wifi_reconnect_ms = millis();

    if (radio_espnow_init() && radio_espnow_add_peer(MAC_HOST)) {
        radio_espnow_sync_channel(&tx_packet_sequence);
        if (Serial) {
            Serial.printf("[%lu ms] [ESPNOW] AES-128 Unicast gotowy CH=%d MAC=%s\n",
                          millis(), WiFi.channel(), WiFi.macAddress().c_str());
        }
    }

    zigbee_manager_start();
}

void loop() {
    process_incoming_espnow_commands();
    signal_io_tick();
    handle_button();

    uint32_t    now_ms              = millis();
    wl_status_t current_wifi_status = WiFi.status();
    bool        wifi_connected      = (current_wifi_status == WL_CONNECTED);

    if (wifi_connected) {
        last_wifi_reconnect_ms = now_ms;
    } else if (!zigbee_is_pairing() && (now_ms - last_wifi_reconnect_ms) >= WIFI_RECONNECT_INTERVAL_MS) {
        // Warunek wznawia skojarzenie STA co 20 s bez zakłócania okna parowania Permit Join
        last_wifi_reconnect_ms = now_ms;
        WiFi.reconnect();
        if (Serial) {
            Serial.printf("[%lu ms] [WIFI] Ponawianie polaczenia z AP...\n", now_ms);
        }
    }

    if (ota_service_mode_active) {
        if (!ota_server_initialized && wifi_connected) {
            ota_init("zigbee_node");
            ota_server_initialized = true;
            if (Serial) {
                Serial.printf("[%lu ms] [OTA] Gotowe do wgrywania (IP=%s, CH=%d)\n",
                              now_ms, WiFi.localIP().toString().c_str(), WiFi.channel());
            }
        } else if (!ota_server_initialized && current_wifi_status != last_ota_wifi_status) {
            last_ota_wifi_status = current_wifi_status;
            if (current_wifi_status == WL_CONNECT_FAILED || current_wifi_status == WL_NO_SSID_AVAIL) {
                if (Serial) {
                    Serial.printf("[%lu ms] [OTA-ERR] Blad polaczenia Wi-Fi (status=%d)\n",
                                  now_ms, (int)current_wifi_status);
                }
            }
        }
        if (ota_server_initialized && wifi_connected) ota_handle();
    }

    zigbee_update_pairing_timer();
    zigbee_flush_pending_syncs();

    if (!ota_service_mode_active && !zigbee_is_pairing() &&
        (now_ms - last_zigbee_poll_ms) >= ZIGBEE_POLL_INTERVAL_MS) {
        last_zigbee_poll_ms = now_ms;
        zigbee_poll_all_states();
    }

    if (!ota_service_mode_active) {
        send_periodic_heartbeat(now_ms);
    }

    delay(MAIN_LOOP_PERIOD_MS);
}