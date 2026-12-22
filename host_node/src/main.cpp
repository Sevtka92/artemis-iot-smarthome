/**
 * @file main.cpp
 * @brief Program główny jednostki centralnej Host Node (ESP32-S3): harmonogramowanie zadań
 *        FreeRTOS na dwóch rdzeniach (Core 0: Wi-Fi + AWS IoT mTLS, Core 1: logika ESP-NOW + UI TFT),
 *        nadzór watchdogów satelitarnych, awaryjne kasowanie alarmu drzwi przyciskiem lokalnym
 *        oraz routing zdarzeń do chmury.
 */

#include <Arduino.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "board_config.h"
#include "wifi_mqtt_config.h"
#include "ota_manager.h"
#include "peripherals_hw.h"
#include "signal_io.h"
#include "esp_now_protocol.h"
#include "radio_espnow.h"
#include "host_state.h"
#include "aws_mqtt.h"
#include "ui_tft.h"

static const uint32_t SERIAL_BAUD_RATE            = 115200UL; ///< Prędkość transmisji portu szeregowego UART (bps)
static const uint32_t BOOT_SERIAL_DELAY_MS        = 300UL;    ///< Opóźnienie stabilizacji konsoli szeregowej po starcie (ms)
static const uint32_t WIFI_RECONNECT_INTERVAL_MS  = 20000UL;  ///< Odstęp między wymuszonymi próbami ponownego połączenia Wi-Fi STA (ms)
static const uint32_t PEER_OFFLINE_TIMEOUT_MS     = 8000UL;   ///< Czas braku Heartbeatu oznaczający stan OFFLINE satelity (ms)
static const uint32_t DOOR_WATCHDOG_TIMEOUT_MS    = 12000UL;  ///< Watchdog sabotażowy drzwi (10 s na PIN + 2 s marginesu)
static const uint32_t ZIGBEE_CMD_RETRY_MS         = 1500UL;   ///< Czas do nieblokującej ponownej wysyłki rozkazu Zigbee (ms)
static const uint32_t ZIGBEE_CMD_TIMEOUT_MS       = 3000UL;   ///< Limit oczekiwania na potwierdzenie ZCL od Zigbee (ms)
static const uint32_t ZIGBEE_SYNC_COOLDOWN_MS     = 2000UL;   ///< Minimalny odstęp między żądaniami pełnej listy Zigbee (ms)
static const uint32_t ZIGBEE_NOTICE_DURATION_MS     = 4000UL;   ///< Czas wyświetlania powiadomienia o nowym urządzeniu Zigbee (ms)
static const uint32_t CMD_ERROR_DURATION_MS         = 3000UL;   ///< Czas wyświetlania komunikatu błędu komendy na TFT (ms)
static const uint32_t PERIODIC_SNAPSHOT_INTERVAL_MS = 900000UL; ///< Okres wymuszonej publikacji pełnego stanu systemu do chmury (15 min)
static const uint32_t SHT40_SAMPLE_INTERVAL_MS      = 2000UL;   ///< Interwał pomiaru temperatury i wilgotności z czujnika SHT40 (ms)
static const uint32_t TFT_REFRESH_INTERVAL_MS       = 200UL;    ///< Okres odświeżania wyświetlacza ST7789 (5 FPS)
static const uint32_t HOST_BUTTON_DEBOUNCE_MS     = 40UL;     ///< Czas eliminacji drgań styków przycisku lokalnego Hosta (ms)
static const uint16_t SIGNAL_BEEP_CONFIRM_MS      = 150U;     ///< Czas sygnału dźwiękowego potwierdzenia akcji na Hoście (ms)
static const uint8_t  ZIGBEE_CMD_MAX_RETRIES      = 2U;       ///< Liczba synchronicznych prób nadania pojedynczego rozkazu CMD_ZB_SET
static const uint8_t  ZIGBEE_SYNC_MAX_RETRIES     = 4U;       ///< Liczba prób wysłania żądania synchronizacji slotów Zigbee

static const uint32_t TASK_LOGIC_STACK_BYTES      = 4096UL;   ///< Rozmiar stosu zadania logiki ESP-NOW i watchdogów
static const uint32_t TASK_MQTT_STACK_BYTES       = 8192UL;   ///< Rozmiar stosu zadania sieciowego Wi-Fi i TLS/MQTT
static const uint32_t TASK_UI_STACK_BYTES         = 6144UL;   ///< Rozmiar stosu zadania obsługi wyświetlacza TFT i SHT40
static const uint8_t  TASK_LOGIC_PRIORITY         = 5U;       ///< Priorytet zadania logiki ESP-NOW (wyższy od MQTT i UI)
static const uint8_t  TASK_MQTT_PRIORITY          = 3U;       ///< Priorytet zadania sieciowego Wi-Fi oraz TLS/MQTT
static const uint8_t  TASK_UI_PRIORITY            = 2U;       ///< Priorytet zadania obsługi TFT i czujnika SHT40
static const uint32_t TASK_LOGIC_PERIOD_MS        = 20UL;     ///< Okres pętli zadania logiki (ms)
static const uint32_t TASK_NETWORK_PERIOD_MS      = 50UL;     ///< Okres pętli zadania sieciowego MQTT (ms)
static const uint32_t TASK_UI_PERIOD_MS           = 20UL;     ///< Okres pętli zadania odświeżania UI (ms)
static const uint32_t TASK_IDLE_LOOP_PERIOD_MS    = 1000UL;   ///< Okres uśpienia głównej pętli Arduino loop() (ms)

HostState_t       g_host;                                     ///< Globalna struktura stanu systemu
SemaphoreHandle_t g_host_mutex                 = NULL;        ///< Mutex chroniący dostęp do struktury g_host

static uint32_t tx_packet_sequence             = 0;           ///< Monotoniczny licznik wysłanych ramek ESP-NOW
static bool     door_watchdog_active           = false;       ///< Flaga uzbrojonego watchdoga sabotażowego śluzy drzwiowej
static uint32_t door_watchdog_start_ms         = 0;           ///< Znacznik czasu rozpoczęcia odliczania watchdoga drzwi
static bool     zigbee_pending_ack             = false;       ///< Flaga oczekiwania na zwrotne potwierdzenie CMD_ZB_SLOT_SYNC
static bool     zigbee_retry_sent              = false;       ///< Flaga wysłania ponownej próby rozkazu CMD_ZB_SET
static uint8_t  zigbee_pending_slot_index      = 0;           ///< Indeks slotu objętego oczekującym rozkazem
static bool     zigbee_pending_target_on       = false;       ///< Docelowy stan logiczny oczekującego rozkazu Zigbee
static uint32_t zigbee_pending_since_ms        = 0;           ///< Czas wysłania rozkazu do Zigbee Node
static uint32_t last_zigbee_request_all_ms     = 0;           ///< Czas ostatniego wysłania CMD_ZB_REQ_ALL
static bool     host_button_last_raw_pressed   = false;       ///< Poprzedni surowy odczyt pinu przycisku Hosta
static bool     host_button_stable_pressed     = false;       ///< Odfiltrowany stan przycisku lokalnego Hosta
static uint32_t host_button_change_ms          = 0;           ///< Znacznik czasu ostatniej zmiany stanu pinu przycisku
static bool     host_door_alarm_silenced       = false;       ///< Flaga lokalnego wyciszenia syreny drzwi na Hoście
static uint32_t last_periodic_snapshot_ms      = 0;           ///< Znacznik czasu (millis) ostatniej okresowej publikacji stanu

/**
 * @brief Steruje lokalną diodą RGB i buzzerem Hosta przy ostrzeżeniu/alarmie gazowym
 *        oraz aktywnym alarmie włamaniowym drzwi.
 */
static void update_host_signals() {
    uint8_t current_gas_level  = GAS_OK;
    uint8_t current_door_state = DOOR_DISARMED;
    if (host_state_lock()) {
        current_gas_level  = g_host.gas_level;
        current_door_state = g_host.door_state;
        host_state_unlock();
    }

    bool door_alarm_sound_active = (current_door_state == DOOR_ALARM && !host_door_alarm_silenced);

    if (current_gas_level == GAS_ALARM || door_alarm_sound_active) {
        signal_led_set(SIG_LED_ALARM_RB);
        signal_buzzer_set(SIG_BUZ_ALARM);
    } else if (current_door_state == DOOR_ALARM) {
        signal_buzzer_set(SIG_BUZ_OFF);
        signal_led_set(SIG_LED_ALARM_RB);
    } else if (current_gas_level == GAS_WARN) {
        signal_buzzer_set(SIG_BUZ_OFF);
        signal_led_set(SIG_LED_YELLOW);
    } else {
        signal_buzzer_set(SIG_BUZ_OFF);
        signal_led_set(SIG_LED_OFF);
    }
}

/**
 * @brief Wycisza lokalny buzzer alarmu drzwi na Hoście bez zmiany stanu logicznego DOOR_ALARM.
 */
static void silence_host_door_alarm() {
    host_door_alarm_silenced = true;
    update_host_signals();
}

/**
 * @brief Zeruje lokalną blokadę dźwięku syreny drzwi po ustąpieniu stanu DOOR_ALARM.
 */
static void reset_host_door_alarm_silence() {
    host_door_alarm_silenced = false;
}

/**
 * @brief Wysyła żądanie pełnego odświeżenia i zrzutu 10 slotów Zigbee z zachowaniem odstępu ochronnego.
 */
static void request_zigbee_full_sync(uint32_t now_ms) {
    if ((now_ms - last_zigbee_request_all_ms) < ZIGBEE_SYNC_COOLDOWN_MS) return;

    last_zigbee_request_all_ms = now_ms;
    EspNowPacket_t request_packet = {};
    request_packet.source_type     = TYPE_HOST;
    request_packet.command         = CMD_ZB_REQ_ALL;
    request_packet.sequence_number = ++tx_packet_sequence;
    radio_espnow_send_reliable(MAC_ZIGBEE, &request_packet, ZIGBEE_SYNC_MAX_RETRIES);
}

/**
 * @brief Obsługuje lokalny przycisk na płycie głównej (PIN_BUTTON):
 *        gdy Door Node jest offline kasuje zatrzaśnięty alarm, gdy online — wycisza lokalny buzzer.
 */
static void poll_host_button() {
    bool     raw_pressed = (digitalRead(PIN_BUTTON) == LOW);
    uint32_t now_ms      = millis();

    if (raw_pressed != host_button_last_raw_pressed) {
        host_button_last_raw_pressed = raw_pressed;
        host_button_change_ms        = now_ms;
    }

    if ((now_ms - host_button_change_ms) >= HOST_BUTTON_DEBOUNCE_MS &&
        raw_pressed != host_button_stable_pressed) {
        host_button_stable_pressed = raw_pressed;

        if (host_button_stable_pressed) {
            bool alarm_cleared  = false;
            bool alarm_silenced = false;

            if (host_state_lock()) {
                if (g_host.door_state == DOOR_ALARM) {
                    if (!g_host.door_online) {
                        g_host.door_state    = DOOR_DISARMED;
                        door_watchdog_active = false;
                        alarm_cleared        = true;
                    } else {
                        alarm_silenced       = true;
                    }
                }
                host_state_unlock();
            }

            if (alarm_cleared) {
                if (Serial) {
                    Serial.printf("[%lu ms] [DOOR] Door Node offline: alarm skasowany przyciskiem Hosta -> DISARMED\n", now_ms);
                }
                reset_host_door_alarm_silence();
                update_host_signals();
                signal_beep_high(SIGNAL_BEEP_CONFIRM_MS);
                aws_mqtt_request_publish();
            } else if (alarm_silenced) {
                if (Serial) {
                    Serial.printf("[%lu ms] [DOOR] Door Node online: lokalne wyciszenie syreny na Hoscie\n", now_ms);
                }
                silence_host_door_alarm();
                signal_beep_high(SIGNAL_BEEP_CONFIRM_MS);
            }
        }
    }
}

/**
 * @brief Aktualizuje stan satelity gazu w g_host na podstawie odebranej ramki ESP-NOW.
 * @return true jeśli wystąpiła zmiana wymagająca publikacji stanu do AWS IoT Core.
 */
static bool handle_gas_packet(const RadioRxMessage_t &rx_message, uint32_t now_ms) {
    bool publish_required = false;
    if (host_state_lock()) {
        if (!g_host.gas_online) {
            publish_required = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Gas Node ONLINE (RSSI=%d dBm)\n", now_ms, (int)rx_message.rssi_dbm);
            }
        }
        g_host.gas_online       = true;
        g_host.gas_rssi_dbm     = rx_message.rssi_dbm;
        g_host.gas_last_seen_ms = now_ms;
        g_host.gas_raw_adc      = rx_message.packet.payload.gas.raw_adc;

        if (g_host.gas_level != rx_message.packet.payload.gas.level) {
            if (Serial) {
                Serial.printf("[%lu ms] [GAS] Poziom: %u -> %u (ADC=%u)\n",
                              now_ms, (unsigned)g_host.gas_level, (unsigned)rx_message.packet.payload.gas.level,
                              (unsigned)rx_message.packet.payload.gas.raw_adc);
            }
            g_host.gas_level = rx_message.packet.payload.gas.level;
            publish_required = true;
        }
        host_state_unlock();
    }
    // if (Serial && rx_message.packet.command == CMD_HEARTBEAT) Serial.printf("[%lu ms] [T1-GAS] seq=%lu RSSI=%d dBm\n", now_ms, (unsigned long)rx_message.packet.sequence_number, (int)rx_message.rssi_dbm); // Log diagnostyczny ramek CMD_HEARTBEAT (test T1: PDR i RSSI)
    return publish_required;
}

/**
 * @brief Aktualizuje stan śluzy drzwiowej w g_host na podstawie odebranej ramki ESP-NOW.
 * @return true jeśli wystąpiła zmiana wymagająca publikacji stanu do AWS IoT Core.
 */
static bool handle_door_packet(const RadioRxMessage_t &rx_message, uint32_t now_ms) {
    bool publish_required = false;
    if (host_state_lock()) {
        if (!g_host.door_online) {
            publish_required = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Door Node ONLINE (RSSI=%d dBm)\n", now_ms, (int)rx_message.rssi_dbm);
            }
        }
        g_host.door_online       = true;
        g_host.door_rssi_dbm     = rx_message.rssi_dbm;
        g_host.door_last_seen_ms = now_ms;
        g_host.door_reed_open    = (rx_message.packet.payload.door.reed_open != 0);

        if (g_host.door_state != rx_message.packet.payload.door.state) {
            if (Serial) {
                Serial.printf("[%lu ms] [DOOR] Stan: %s -> %s\n",
                              now_ms, door_state_to_str(g_host.door_state),
                              door_state_to_str(rx_message.packet.payload.door.state));
            }
            g_host.door_state    = rx_message.packet.payload.door.state;
            publish_required     = true;
            door_watchdog_active = (g_host.door_state == DOOR_COUNTDOWN);
            if (door_watchdog_active) door_watchdog_start_ms = now_ms;
            if (g_host.door_state != DOOR_ALARM) {
                reset_host_door_alarm_silence();
            }
        }
        host_state_unlock();
    }
    //if (Serial && rx_message.packet.command == CMD_HEARTBEAT) Serial.printf("[%lu ms] [T1-DOOR] seq=%lu RSSI=%d dBm\n", now_ms, (unsigned long)rx_message.packet.sequence_number, (int)rx_message.rssi_dbm); // Log diagnostyczny ramek CMD_HEARTBEAT (test T1: PDR i RSSI)
return publish_required;
}

/**
 * @brief Aktualizuje stan koordynatora oraz 10 slotów Zigbee w g_host.
 * @param out_sync_required Ustawiane na true przy wykryciu rozbieżności liczby aktywnych slotów.
 * @return true jeśli wystąpiła zmiana wymagająca publikacji stanu do AWS IoT Core.
 */
static bool handle_zigbee_packet(const RadioRxMessage_t &rx_message, uint32_t now_ms, bool *out_sync_required) {
    bool publish_required        = false;
    const EspNowPacket_t &packet = rx_message.packet;

    if (host_state_lock()) {
        if (!g_host.zigbee_online) {
            publish_required = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Zigbee Node ONLINE (RSSI=%d dBm)\n", now_ms, (int)rx_message.rssi_dbm);
            }
        }
        g_host.zigbee_online       = true;
        g_host.zigbee_rssi_dbm     = rx_message.rssi_dbm;
        g_host.zigbee_last_seen_ms = now_ms;

        if (packet.command == CMD_HEARTBEAT) {
            bool pairing_active = (packet.payload.zigbee_heartbeat.pairing_active != 0);
            if (g_host.zigbee_pairing_active != pairing_active && Serial) {
                Serial.printf("[%lu ms] [ZB] Tryb parowania: %s\n", now_ms, pairing_active ? "AKTYWNY" : "ZAKONCZONY");
            }
            g_host.zigbee_pairing_active = pairing_active;

            uint8_t local_used_count = 0;
            for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
                if (!g_host.zigbee_slots[slot_index].is_used) continue;
                local_used_count++;
                bool heartbeat_slot_on = ((packet.payload.zigbee_heartbeat.state_mask & (1U << slot_index)) != 0);
                if (g_host.zigbee_slots[slot_index].is_on != heartbeat_slot_on) {
                    g_host.zigbee_slots[slot_index].is_on = heartbeat_slot_on;
                    publish_required                      = true;
                }
            }

            if (packet.payload.zigbee_heartbeat.active_slots == 0 && local_used_count > 0) {
                memset(g_host.zigbee_slots, 0, sizeof(g_host.zigbee_slots));
                publish_required = true;
                if (Serial) {
                    Serial.printf("[%lu ms] [ZB] Wyczyszczono tablice slotow na Hoscie (0 urzadzen)\n", now_ms);
                }
            } else if (packet.payload.zigbee_heartbeat.active_slots != local_used_count) {
                *out_sync_required = true;
            }
        } else if (packet.command == CMD_ZB_SLOT_SYNC && packet.payload.zigbee_slot.slot_id < ZIGBEE_MAX_SLOTS) {
            uint8_t slot_index = packet.payload.zigbee_slot.slot_id;
            bool    was_used   = g_host.zigbee_slots[slot_index].is_used;
            bool    now_used   = (packet.payload.zigbee_slot.is_used != 0);

            g_host.zigbee_slots[slot_index].is_used = now_used;
            g_host.zigbee_slots[slot_index].is_on   = (packet.payload.zigbee_slot.is_on != 0);
            strncpy(g_host.zigbee_slots[slot_index].name, packet.payload.zigbee_slot.name,
                    sizeof(g_host.zigbee_slots[slot_index].name) - 1);
            g_host.zigbee_slots[slot_index].name[sizeof(g_host.zigbee_slots[slot_index].name) - 1] = '\0';

            if (g_host.zigbee_pairing_active && !was_used && now_used) {
                snprintf(g_host.zigbee_notice, sizeof(g_host.zigbee_notice),
                         "ZB: DODANO %s", g_host.zigbee_slots[slot_index].name);
                g_host.zigbee_notice_until_ms = now_ms + ZIGBEE_NOTICE_DURATION_MS;
            }

            if (zigbee_pending_ack && zigbee_pending_slot_index == slot_index) {
                zigbee_pending_ack            = false;
                zigbee_retry_sent             = false;
                g_host.command_error[0]       = '\0';
                g_host.command_error_until_ms = 0;
                if (Serial) {
                    Serial.printf("[%lu ms] [ZB] Potwierdzono slot %u=%s w %lu ms\n",
                                  now_ms, (unsigned)slot_index, g_host.zigbee_slots[slot_index].is_on ? "ON" : "OFF",
                                  (unsigned long)(now_ms - zigbee_pending_since_ms));
                }
            }
            publish_required = true;
        }
        host_state_unlock();
    }
    // if (Serial && packet.command == CMD_HEARTBEAT) Serial.printf("[%lu ms] [T1-ZB] seq=%lu RSSI=%d dBm\n", now_ms, (unsigned long)packet.sequence_number, (int)rx_message.rssi_dbm); // Log diagnostyczny ramek CMD_HEARTBEAT (test T1: PDR i RSSI)
    return publish_required;
}

/**
 * @brief Rozdziela przychodzącą ramkę ESP-NOW do odpowiedniego modułu obsługi satelity.
 */
static void process_espnow_packet(const RadioRxMessage_t &rx_message) {
    if (rx_message.packet.command == CMD_CHANNEL_REQ) {
        uint8_t            primary_channel   = 0;                     ///< Aktualny główny kanał radiowy interfejsu Wi-Fi Hosta
        wifi_second_chan_t secondary_channel = WIFI_SECOND_CHAN_NONE; ///< Szerokość kanału pomocniczego (nieużywana)
        esp_wifi_get_channel(&primary_channel, &secondary_channel);

        EspNowPacket_t ack_packet = {};
        ack_packet.source_type                         = TYPE_HOST;
        ack_packet.command                             = CMD_CHANNEL_ACK;
        ack_packet.sequence_number                     = ++tx_packet_sequence;
        ack_packet.payload.channel_sync.active_channel = primary_channel;
        radio_espnow_send_reliable(rx_message.source_mac, &ack_packet, 2U);
        return;
    }

    uint32_t now_ms             = millis();
    bool     publish_required   = false;
    bool     zigbee_sync_needed = false;

    if (rx_message.packet.source_type == TYPE_GAS) {
        publish_required = handle_gas_packet(rx_message, now_ms);
    } else if (rx_message.packet.source_type == TYPE_DOOR) {
        publish_required = handle_door_packet(rx_message, now_ms);
    } else if (rx_message.packet.source_type == TYPE_ZIGBEE_RELAY) {
        publish_required = handle_zigbee_packet(rx_message, now_ms, &zigbee_sync_needed);
    }

    if (zigbee_sync_needed) {
        request_zigbee_full_sync(now_ms);
    }

    if (publish_required) {
        update_host_signals();
        aws_mqtt_request_publish();
    }
}

/**
 * @brief Wykonuje pojedynczą komendę sterującą odebraną z chmury AWS IoT (temat artemis/cmd).
 */
static void handle_mqtt_command(const MqttCmd_t &mqtt_command) {
    uint32_t now_ms = millis();

    if (mqtt_command.type == MQTT_CMD_SNAPSHOT) {
        if (host_state_lock()) {
            g_host.command_error[0]       = '\0';
            g_host.command_error_until_ms = 0;
            host_state_unlock();
        }
        aws_mqtt_request_publish();
        return;
    }

    if (mqtt_command.type == MQTT_CMD_ZB_SET) {
        bool slot_exists = false;
        if (host_state_lock()) {
            slot_exists = (mqtt_command.slot_id < ZIGBEE_MAX_SLOTS &&
                           g_host.zigbee_slots[mqtt_command.slot_id].is_used);
            if (!slot_exists) {
                strncpy(g_host.command_error, "SLOT_NOT_FOUND", sizeof(g_host.command_error) - 1);
                g_host.command_error_until_ms = now_ms + CMD_ERROR_DURATION_MS;
            }
            host_state_unlock();
        }
        if (!slot_exists) {
            aws_mqtt_request_publish();
            return;
        }

        EspNowPacket_t command_packet = {};
        command_packet.source_type                     = TYPE_HOST;
        command_packet.command                         = CMD_ZB_SET;
        command_packet.sequence_number                 = ++tx_packet_sequence;
        command_packet.payload.zigbee_command.slot_id   = mqtt_command.slot_id;
        command_packet.payload.zigbee_command.target_on = mqtt_command.target_on ? 1 : 0;

        if (Serial) {
            Serial.printf("[%lu ms] [MQTT->ZB] Wysylka slot %u -> %s\n",
                          now_ms, (unsigned)mqtt_command.slot_id, mqtt_command.target_on ? "ON" : "OFF");
        }
        radio_espnow_send_reliable(MAC_ZIGBEE, &command_packet, ZIGBEE_CMD_MAX_RETRIES);
        zigbee_pending_ack        = true;
        zigbee_retry_sent         = false;
        zigbee_pending_slot_index = mqtt_command.slot_id;
        zigbee_pending_target_on  = mqtt_command.target_on;
        zigbee_pending_since_ms   = now_ms;
    }
}

/**
 * @brief Kontroluje limity czasowe Heartbeatów satelitów, sabotaż zasilania drzwi oraz potwierdzenia ZCL.
 */
static void check_system_watchdogs(uint32_t now_ms) {
    bool    state_changed        = false;
    bool    signal_update_needed = false;
    bool    retry_zigbee_cmd     = false;
    uint8_t retry_slot           = 0;
    bool    retry_target_on      = false;

    if (host_state_lock()) {
        if (g_host.gas_online && (now_ms - g_host.gas_last_seen_ms) > PEER_OFFLINE_TIMEOUT_MS) {
            g_host.gas_online = false;
            state_changed     = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Gas Node OFFLINE\n", now_ms);
            }
        }

        if (g_host.door_online && (now_ms - g_host.door_last_seen_ms) > PEER_OFFLINE_TIMEOUT_MS) {
            g_host.door_online = false;
            state_changed      = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Door Node OFFLINE\n", now_ms);
            }

            if (g_host.door_state == DOOR_ARMED || g_host.door_state == DOOR_COUNTDOWN) {
                door_watchdog_active = false;
                g_host.door_state    = DOOR_ALARM;
                signal_update_needed = true;
                if (Serial) {
                    Serial.printf("[%lu ms] [DOOR] Sabotaz/utrata zasilania w stanie uzbrojenia -> ALARM!\n", now_ms);
                }
            }
        }

        if (g_host.zigbee_online && (now_ms - g_host.zigbee_last_seen_ms) > PEER_OFFLINE_TIMEOUT_MS) {
            g_host.zigbee_online         = false;
            g_host.zigbee_pairing_active = false;
            state_changed                = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Zigbee Node OFFLINE\n", now_ms);
            }
        }

        if (door_watchdog_active && (now_ms - door_watchdog_start_ms) >= DOOR_WATCHDOG_TIMEOUT_MS) {
            door_watchdog_active = false;
            g_host.door_state    = DOOR_ALARM;
            state_changed        = true;
            signal_update_needed = true;
            if (Serial) {
                Serial.printf("[%lu ms] [DOOR] Watchdog 12 s -> ALARM!\n", now_ms);
            }
        }

        if (zigbee_pending_ack && !zigbee_retry_sent &&
            (now_ms - zigbee_pending_since_ms) >= ZIGBEE_CMD_RETRY_MS) {
            zigbee_retry_sent = true;
            retry_zigbee_cmd  = true;
            retry_slot        = zigbee_pending_slot_index;
            retry_target_on   = zigbee_pending_target_on;
        }

        if (zigbee_pending_ack && (now_ms - zigbee_pending_since_ms) >= ZIGBEE_CMD_TIMEOUT_MS) {
            zigbee_pending_ack            = false;
            zigbee_retry_sent             = false;
            strncpy(g_host.command_error, "ZIGBEE_TIMEOUT", sizeof(g_host.command_error) - 1);
            g_host.command_error_until_ms = now_ms + CMD_ERROR_DURATION_MS;
            state_changed                 = true;
            if (Serial) {
                Serial.printf("[%lu ms] [ERR] Brak odpowiedzi Zigbee (slot %u) po 3 s\n",
                              now_ms, (unsigned)zigbee_pending_slot_index);
            }
        }

        if (g_host.command_error[0] != '\0') {
            if (g_host.command_error_until_ms == 0) {
                g_host.command_error_until_ms = now_ms + CMD_ERROR_DURATION_MS;
            } else if ((int32_t)(now_ms - g_host.command_error_until_ms) >= 0) {
                g_host.command_error[0]       = '\0';
                g_host.command_error_until_ms = 0;
            }
        }

        if (g_host.zigbee_notice[0] != '\0' && (int32_t)(now_ms - g_host.zigbee_notice_until_ms) >= 0) {
            g_host.zigbee_notice[0] = '\0';
        }
        host_state_unlock();
    }

    if (retry_zigbee_cmd) {
        EspNowPacket_t retry_packet = {};
        retry_packet.source_type                     = TYPE_HOST;
        retry_packet.command                         = CMD_ZB_SET;
        retry_packet.sequence_number                 = ++tx_packet_sequence;
        retry_packet.payload.zigbee_command.slot_id   = retry_slot;
        retry_packet.payload.zigbee_command.target_on = retry_target_on ? 1 : 0;
        radio_espnow_send_reliable(MAC_ZIGBEE, &retry_packet, ZIGBEE_CMD_MAX_RETRIES);
        if (Serial) {
            Serial.printf("[%lu ms] [MQTT->ZB] Ponowienie slot %u -> %s\n",
                          now_ms, (unsigned)retry_slot, retry_target_on ? "ON" : "OFF");
        }
    }

    // Okresowe wymuszenie publikacji pełnego obrazu g_host (snapshot) w celu rejestracji telemetrii SHT40 w DynamoDB
    if ((now_ms - last_periodic_snapshot_ms) >= PERIODIC_SNAPSHOT_INTERVAL_MS) {
        last_periodic_snapshot_ms = now_ms;
        state_changed             = true;
    }

    if (signal_update_needed) update_host_signals();
    if (state_changed)        aws_mqtt_request_publish();
}

/**
 * @brief Zadanie FreeRTOS (Core 1) obsługujące kolejki ESP-NOW, komendy z AWS IoT,
 *        przycisk lokalny Hosta oraz watchdogi czasowe.
 */
static void vTask_EspNow_Logic(void *pvParameters) {
    (void)pvParameters;
    RadioRxMessage_t rx_message;
    MqttCmd_t        mqtt_command;

    for (;;) {
        poll_host_button();

        while (radio_rx_queue != NULL && xQueueReceive(radio_rx_queue, &rx_message, 0) == pdPASS) {
            process_espnow_packet(rx_message);
        }

        while (mqtt_cmd_queue != NULL && xQueueReceive(mqtt_cmd_queue, &mqtt_command, 0) == pdPASS) {
            handle_mqtt_command(mqtt_command);
        }

        check_system_watchdogs(millis());
        vTaskDelay(pdMS_TO_TICKS(TASK_LOGIC_PERIOD_MS));
    }
}

/**
 * @brief Zadanie FreeRTOS (Core 0) zarządzające połączeniem Wi-Fi, serwerem OTA oraz sesją AWS IoT Core mTLS.
 */
static void vTask_Network_Mqtt(void *pvParameters) {
    (void)pvParameters;
    bool     ota_started            = false;
    uint32_t last_wifi_reconnect_ms = 0; ///< Znacznik czasu (millis) ostatniego aktywnego połączenia lub próby wznowienia Wi-Fi

    for (;;) {
        bool     wifi_connected = (WiFi.status() == WL_CONNECTED);
        uint32_t now_ms         = millis();
        if (host_state_lock()) {
            g_host.wifi_connected = wifi_connected;
            host_state_unlock();
        }

        if (wifi_connected) {
            last_wifi_reconnect_ms = now_ms;
            if (!ota_started) {
                ota_init("host_node");
                ota_started = true;
                if (Serial) {
                    Serial.printf("[%lu ms] [BOOT] WiFi OK IP=%s CH=%d\n",
                                  now_ms, WiFi.localIP().toString().c_str(), WiFi.channel());
                }
            }
        } else if ((now_ms - last_wifi_reconnect_ms) >= WIFI_RECONNECT_INTERVAL_MS) {
            // Okresowa próba skojarzenia z AP bez ciągłego skanowania pasma w tle
            last_wifi_reconnect_ms = now_ms;
            WiFi.reconnect();
            if (Serial) {
                Serial.printf("[%lu ms] [WIFI] Ponawianie polaczenia z AP...\n", now_ms);
            }
        }

        if (ota_started) ota_handle();
        aws_mqtt_manage(wifi_connected);
        aws_mqtt_loop();

        vTaskDelay(pdMS_TO_TICKS(TASK_NETWORK_PERIOD_MS));
    }
}

/**
 * @brief Zadanie FreeRTOS (Core 1) realizujące odczyt czujnika SHT40, obsługę bufora LED/buzzer oraz odświeżanie TFT.
 */
static void vTask_Hardware_UI(void *pvParameters) {
    (void)pvParameters;
    ui_tft_init();

    uint32_t last_sht40_sample_ms = 0;
    uint32_t last_tft_refresh_ms  = 0;

    for (;;) {
        signal_io_tick();
        uint32_t now_ms = millis();

        if ((now_ms - last_sht40_sample_ms) >= SHT40_SAMPLE_INTERVAL_MS || last_sht40_sample_ms == 0) {
            last_sht40_sample_ms = now_ms;
            float temperature_celsius = 0.0f;
            float humidity_percent    = 0.0f;
            bool  sensor_read_ok      = sht40_read_measurements(&temperature_celsius, &humidity_percent);
            if (host_state_lock()) {
                g_host.sht40_sensor_ok = sensor_read_ok;
                if (sensor_read_ok) {
                    g_host.temperature_celsius = temperature_celsius;
                    g_host.humidity_percent    = humidity_percent;
                }
                host_state_unlock();
            }
        }

        if ((now_ms - last_tft_refresh_ms) >= TFT_REFRESH_INTERVAL_MS) {
            last_tft_refresh_ms = now_ms;
            ui_tft_update();
        }

        vTaskDelay(pdMS_TO_TICKS(TASK_UI_PERIOD_MS));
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
        Serial.printf("[%lu ms] [BOOT] Host Node start\n", millis());
    }

    pinMode(PIN_BUTTON, INPUT_PULLUP);
    host_state_init();
    peripherals_init();
    signal_io_init();
    aws_mqtt_init();

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    WiFi.setHostname("host_node");
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    if (radio_espnow_init()) {
        radio_espnow_add_peer(MAC_GAS);
        radio_espnow_add_peer(MAC_DOOR);
        radio_espnow_add_peer(MAC_ZIGBEE);
        if (Serial) {
            Serial.printf("[%lu ms] [ESPNOW] AES-128 Unicast gotowy (3 peery) MAC=%s\n",
                          millis(), WiFi.macAddress().c_str());
        }
    }

    xTaskCreatePinnedToCore(vTask_EspNow_Logic, "Task_Logic", TASK_LOGIC_STACK_BYTES, NULL, TASK_LOGIC_PRIORITY, NULL, 1);
    xTaskCreatePinnedToCore(vTask_Network_Mqtt, "Task_MQTT",  TASK_MQTT_STACK_BYTES,  NULL, TASK_MQTT_PRIORITY,  NULL, 0);
    xTaskCreatePinnedToCore(vTask_Hardware_UI,  "Task_UI",    TASK_UI_STACK_BYTES,    NULL, TASK_UI_PRIORITY,    NULL, 1);
}

void loop() {
    vTaskDelay(pdMS_TO_TICKS(TASK_IDLE_LOOP_PERIOD_MS));
}