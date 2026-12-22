/**
 * @file radio_espnow.cpp
 * @brief Implementacja warstwy transportowej ESP-NOW z kolejkowaniem odbiorczym FreeRTOS,
 *        sprzętowym szyfrowaniem AES-128-CCMP oraz mechanizmem retransmisji z narastającym opóźnieniem.
 */

#include "radio_espnow.h"
#include <WiFi.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_now.h>
#include <esp_idf_version.h>
#include <freertos/semphr.h>
#include <string.h>

static const uint8_t  RX_QUEUE_CAPACITY            = 16U;         ///< Pojemność kolejki odbiorczej FIFO (liczba ramek)
static const uint32_t TX_ACK_TIMEOUT_MS      = 40UL; ///< Czas oczekiwania na callback sprzętowego potwierdzenia ACK (ms)
static const uint32_t TX_MUTEX_TIMEOUT_MS    = 200UL;///< Maksymalny czas oczekiwania na zwolnienie mutexa nadawczego (ms)
static const uint16_t TX_BACKOFF_DELAYS_MS[] = {30, 80, 150, 220, 300, 300}; ///< Narastające opóźnienia retransmisji do 300 ms
static const uint8_t  TX_BACKOFF_STEPS_COUNT = (uint8_t)(sizeof(TX_BACKOFF_DELAYS_MS) / sizeof(TX_BACKOFF_DELAYS_MS[0])); ///< Liczba kroków backoff
static const uint8_t  CHANNEL_MIN                  = 1U;          ///< Pierwszy skanowany kanał radiowy pasma 2.4 GHz
static const uint8_t  CHANNEL_MAX                  = 13U;         ///< Ostatni skanowany kanał radiowy pasma 2.4 GHz
static const uint8_t  CHANNEL_PROBE_MAX_RETRIES    = 1U;          ///< Liczba prób transmisji ramki sondy CMD_CHANNEL_REQ
static const uint32_t CHANNEL_PROBE_ACK_WAIT_MS    = 45UL;        ///< Maksymalny czas oczekiwania na ramkę CMD_CHANNEL_ACK (ms)
static const uint32_t CHANNEL_PROBE_POLL_DELAY_MS  = 2UL;         ///< Interwał sprawdzania kolejki odbiorczej podczas sondowania (ms)
static const uint8_t  CHANNEL_PROBE_DEFER_CAPACITY = 16U;         ///< Maksymalna liczba ramek odkładanych na czas sondowania kanału
static const uint8_t  HEARTBEAT_FAIL_SYNC_THRESHOLD  = 15U;         ///< Liczba kolejnych błędów Heartbeatu wyzwalająca ponowne szukanie kanału
static const char    *NVS_NAMESPACE_RADIO          = "radio_cfg"; ///< Przestrzeń nazw NVS dla zapisanego kanału ESP-NOW
static const char    *NVS_KEY_WIFI_CHANNEL         = "wifi_ch";   ///< Klucz NVS ostatniego zweryfikowanego kanału Hosta

QueueHandle_t radio_rx_queue = NULL; ///< Globalna kolejka FreeRTOS przekazująca odebrane ramki do zadania logiki

static SemaphoreHandle_t tx_mutex              = NULL;      ///< Mutex serializujący jednoczesne wywołania transmisji z różnych zadań
static SemaphoreHandle_t tx_done_semaphore     = NULL;      ///< Semafor binarny sygnalizujący zakończenie transmisji przez sterownik Wi-Fi
static volatile bool     tx_last_ack_success   = false;     ///< Wynik ostatniego sprzętowego potwierdzenia 802.11 MAC ACK
static DeviceType        local_device_type     = TYPE_HOST; ///< Kategoria lokalnego węzła rozpoznana po fizycznym adresie MAC
static uint8_t           heartbeat_fail_streak = 0U;        ///< Licznik kolejnych nieudanych transmisji pakietu CMD_HEARTBEAT

/**
 * @brief Waliduje długość odebranej ramki ESP-NOW i umieszcza ją wraz z RSSI w kolejce odbiorczej.
 */
static void handle_rx_common(const uint8_t *source_mac, int8_t rssi_dbm, const uint8_t *payload_data, int payload_length) {
    if (radio_rx_queue == NULL || source_mac == NULL || payload_data == NULL) return;
    if (payload_length != (int)sizeof(EspNowPacket_t)) return;

    RadioRxMessage_t message;
    memcpy(message.source_mac, source_mac, MAC_ADDRESS_LENGTH);
    message.rssi_dbm = rssi_dbm;
    memcpy(&message.packet, payload_data, sizeof(EspNowPacket_t));
    xQueueSend(radio_rx_queue, &message, 0);
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
/**
 * @brief Callback odbiorczy ESP-NOW dla ESP-IDF 5.x odczytujący RSSI z metadanych warstwy fizycznej.
 */
static void on_espnow_receive(const esp_now_recv_info_t *receive_info, const uint8_t *payload_data, int payload_length) {
    int8_t rssi_dbm = (receive_info != NULL && receive_info->rx_ctrl != NULL) ? (int8_t)receive_info->rx_ctrl->rssi : 0;
    handle_rx_common(receive_info != NULL ? receive_info->src_addr : NULL, rssi_dbm, payload_data, payload_length);
}
#else
/**
 * @brief Callback odbiorczy ESP-NOW dla starszych wersji ESP-IDF 4.x.
 */
static void on_espnow_receive(const uint8_t *mac_address, const uint8_t *payload_data, int payload_length) {
    handle_rx_common(mac_address, 0, payload_data, payload_length);
}
#endif

/**
 * @brief Zapisuje status sprzętowego potwierdzenia MAC ACK i odblokowuje zadanie oczekujące na wysyłkę.
 */
static void handle_tx_common(esp_now_send_status_t send_status) {
    tx_last_ack_success = (send_status == ESP_NOW_SEND_SUCCESS);
    if (tx_done_semaphore != NULL) {
        xSemaphoreGive(tx_done_semaphore);
    }
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
/**
 * @brief Callback zakończenia transmisji ESP-NOW dla ESP-IDF 5.5+.
 */
static void on_espnow_sent(const wifi_tx_info_t *tx_info, esp_now_send_status_t send_status) {
    (void)tx_info;
    handle_tx_common(send_status);
}
#else
/**
 * @brief Callback zakończenia transmisji ESP-NOW dla ESP-IDF < 5.5.
 */
static void on_espnow_sent(const uint8_t *mac_address, esp_now_send_status_t send_status) {
    (void)mac_address;
    handle_tx_common(send_status);
}
#endif

/**
 * @brief Alokuje zasoby FreeRTOS, uruchamia stos ESP-NOW, ustawia klucz PMK i rejestruje callbacki.
 */
bool radio_espnow_init() {
    if (radio_rx_queue == NULL) {
        radio_rx_queue = xQueueCreate(RX_QUEUE_CAPACITY, sizeof(RadioRxMessage_t));
    }
    if (tx_mutex == NULL) {
        tx_mutex = xSemaphoreCreateMutex();
    }
    if (tx_done_semaphore == NULL) {
        tx_done_semaphore = xSemaphoreCreateBinary();
    }

    if (esp_now_init() != ESP_OK) {
        if (Serial) {
            Serial.println("[ERR] esp_now_init failed");
        }
        return false;
    }

    if (esp_now_set_pmk(ESPNOW_PMK) != ESP_OK) {
        if (Serial) {
            Serial.println("[ERR] esp_now_set_pmk failed");
        }
        return false;
    }

    esp_now_register_recv_cb(on_espnow_receive);
    esp_now_register_send_cb(on_espnow_sent);

    uint8_t local_mac[MAC_ADDRESS_LENGTH] = {0};
    esp_wifi_get_mac(WIFI_IF_STA, local_mac);

    if (memcmp(local_mac, MAC_HOST, MAC_ADDRESS_LENGTH) == 0) {
        local_device_type = TYPE_HOST;
        radio_espnow_add_peer(MAC_GAS);
        radio_espnow_add_peer(MAC_DOOR);
        radio_espnow_add_peer(MAC_ZIGBEE);
    } else {
        if (memcmp(local_mac, MAC_GAS, MAC_ADDRESS_LENGTH) == 0) {
            local_device_type = TYPE_GAS;
        } else if (memcmp(local_mac, MAC_DOOR, MAC_ADDRESS_LENGTH) == 0) {
            local_device_type = TYPE_DOOR;
        } else if (memcmp(local_mac, MAC_ZIGBEE, MAC_ADDRESS_LENGTH) == 0) {
            local_device_type = TYPE_ZIGBEE_RELAY;
        }
        radio_espnow_add_peer(MAC_HOST);
    }

    return true;
}

/**
 * @brief Rejestruje węzeł docelowy (peer) ze sprzętowym szyfrowaniem AES-128-CCMP na bieżącym kanale STA.
 */
bool radio_espnow_add_peer(const uint8_t *peer_mac) {
    if (peer_mac == NULL) return false;
    if (esp_now_is_peer_exist(peer_mac)) return true;

    esp_now_peer_info_t peer_info = {};
    memcpy(peer_info.peer_addr, peer_mac, MAC_ADDRESS_LENGTH);
    peer_info.channel = 0; // 0 oznacza dynamiczne użycie bieżącego kanału interfejsu Wi-Fi STA
    peer_info.ifidx   = WIFI_IF_STA;
    peer_info.encrypt = true;
    memcpy(peer_info.lmk, ESPNOW_LMK, ESPNOW_KEY_LENGTH);

    esp_err_t result = esp_now_add_peer(&peer_info);
    if (result != ESP_OK) {
        if (Serial) {
            Serial.printf("[ERR] esp_now_add_peer failed (0x%X)\n", (unsigned)result);
        }
        return false;
    }
    return true;
}

/**
 * @brief Wysyła pakiet Unicast z oczekiwaniem na sprzętowy MAC ACK oraz narastającym opóźnieniem między próbami.
 */
bool radio_espnow_send_reliable(const uint8_t *destination_mac, const EspNowPacket_t *packet, uint8_t max_retries) {
    if (destination_mac == NULL || packet == NULL || tx_mutex == NULL || tx_done_semaphore == NULL) return false;
    if (max_retries == 0) max_retries = 1;

    if (xSemaphoreTake(tx_mutex, pdMS_TO_TICKS(TX_MUTEX_TIMEOUT_MS)) != pdTRUE) {
        return false;
    }

    bool packet_delivered = false;
    // Pętla retransmisji przerywa się natychmiast po odebraniu potwierdzenia MAC ACK
    for (uint8_t attempt = 0; attempt < max_retries; attempt++) {
        xSemaphoreTake(tx_done_semaphore, 0); // Wyzerowanie ewentualnego zaległego semafora przed próbą nadania
        tx_last_ack_success = false;

        if (esp_now_send(destination_mac, (const uint8_t *)packet, sizeof(EspNowPacket_t)) == ESP_OK) {
            if (xSemaphoreTake(tx_done_semaphore, pdMS_TO_TICKS(TX_ACK_TIMEOUT_MS)) == pdTRUE && tx_last_ack_success) {
                packet_delivered = true;
                break;
            }
        }

        if ((attempt + 1U) < max_retries) {
            uint8_t backoff_index = (attempt < TX_BACKOFF_STEPS_COUNT) ? attempt : (TX_BACKOFF_STEPS_COUNT - 1U);
            vTaskDelay(pdMS_TO_TICKS(TX_BACKOFF_DELAYS_MS[backoff_index]));
        }
    }

    xSemaphoreGive(tx_mutex);
    return packet_delivered;
}

/**
 * @brief Odczytuje z pamięci nieulotnej NVS ostatnio zweryfikowany kanał radiowy Hosta.
 * @return Numer kanału z zakresu 1..13 lub CHANNEL_MIN przy braku wpisu.
 */
static uint8_t load_saved_wifi_channel() {
    Preferences radio_preferences;
    radio_preferences.begin(NVS_NAMESPACE_RADIO, true);
    uint8_t saved_channel = radio_preferences.getUChar(NVS_KEY_WIFI_CHANNEL, CHANNEL_MIN);
    radio_preferences.end();

    if (saved_channel < CHANNEL_MIN || saved_channel > CHANNEL_MAX) {
        return CHANNEL_MIN;
    }
    return saved_channel;
}

/**
 * @brief Zapisuje w pamięci nieulotnej NVS zweryfikowany numer kanału radiowego Hosta.
 * @param channel Numer kanału z zakresu 1..13.
 */
static void save_verified_wifi_channel(uint8_t channel) {
    Preferences radio_preferences;
    radio_preferences.begin(NVS_NAMESPACE_RADIO, false);
    radio_preferences.putUChar(NVS_KEY_WIFI_CHANNEL, channel);
    radio_preferences.end();
}

/**
 * @brief Wysyła żądanie CMD_CHANNEL_REQ na zadanym kanale i weryfikuje odpowiedź CMD_CHANNEL_ACK od Hosta,
 *        zwracając niezwiązane ramki na początek kolejki odbiorczej FIFO.
 * @param sequence_counter     Wskaźnik na monotoniczny licznik sekwencji pakietów węzła.
 * @param candidate_channel    Numer testowanego kanału radiowego (1..13).
 * @param allow_channel_switch Flaga zezwalająca na przełączenie kanału interfejsu Wi-Fi STA.
 * @return true wyłącznie wtedy, gdy Host potwierdzi zgodność swojego aktywnego kanału z candidate_channel.
 */
static bool probe_host_on_channel(uint32_t *sequence_counter, uint8_t candidate_channel, bool allow_channel_switch) {
    if (allow_channel_switch) {
        if (esp_wifi_set_channel(candidate_channel, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
            esp_wifi_scan_stop();
            if (esp_wifi_set_channel(candidate_channel, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
                return false;
            }
        }
    }

    EspNowPacket_t request_packet = {};
    request_packet.source_type     = (uint8_t)local_device_type;
    request_packet.command         = CMD_CHANNEL_REQ;
    request_packet.sequence_number = ++(*sequence_counter);

    if (!radio_espnow_send_reliable(MAC_HOST, &request_packet, CHANNEL_PROBE_MAX_RETRIES)) {
        return false;
    }

    RadioRxMessage_t deferred_messages[CHANNEL_PROBE_DEFER_CAPACITY]; ///< Bufor ramek innych niż CMD_CHANNEL_ACK odebranych podczas sondowania
    uint8_t          deferred_count    = 0U;                          ///< Liczba odłożonych ramek do zwrotu na początek kolejki
    bool             channel_confirmed = false;                       ///< Flaga odebrania zgodnego potwierdzenia CMD_CHANNEL_ACK

    uint32_t wait_start_ms = millis();
    RadioRxMessage_t rx_message;
    while ((millis() - wait_start_ms) < CHANNEL_PROBE_ACK_WAIT_MS && !channel_confirmed) {
        while (radio_rx_queue != NULL && xQueueReceive(radio_rx_queue, &rx_message, 0) == pdPASS) {
            if (rx_message.packet.source_type == TYPE_HOST &&
                rx_message.packet.command == CMD_CHANNEL_ACK &&
                rx_message.packet.payload.channel_sync.active_channel == candidate_channel) {
                channel_confirmed = true;
                break;
            }
            if (deferred_count < CHANNEL_PROBE_DEFER_CAPACITY) {
                deferred_messages[deferred_count++] = rx_message;
            }
        }
        if (!channel_confirmed) {
            delay(CHANNEL_PROBE_POLL_DELAY_MS);
        }
    }

    // Zwrot odłożonych ramek na początek kolejki FIFO z zachowaniem ich pierwotnej kolejności
    while (deferred_count > 0U && radio_rx_queue != NULL) {
        xQueueSendToFront(radio_rx_queue, &deferred_messages[--deferred_count], 0);
    }

    return channel_confirmed;
}

bool radio_espnow_sync_channel(uint32_t *sequence_counter) {
    if (sequence_counter == NULL || local_device_type == TYPE_HOST) return false;

    bool    wifi_sta_connected = (WiFi.status() == WL_CONNECTED);
    uint8_t start_channel      = wifi_sta_connected ? (uint8_t)WiFi.channel() : load_saved_wifi_channel();
    if (start_channel < CHANNEL_MIN || start_channel > CHANNEL_MAX) {
        start_channel = CHANNEL_MIN;
    }

    uint8_t channels_to_scan = wifi_sta_connected ? 1U : CHANNEL_MAX;
    for (uint8_t offset = 0U; offset < channels_to_scan; offset++) {
        uint8_t candidate_channel = (uint8_t)(((start_channel - CHANNEL_MIN + offset) % CHANNEL_MAX) + CHANNEL_MIN);
        if (probe_host_on_channel(sequence_counter, candidate_channel, !wifi_sta_connected)) {
            heartbeat_fail_streak = 0U;
            save_verified_wifi_channel(candidate_channel);
            if (Serial) {
                Serial.printf("[%lu ms] [ESPNOW] Zsynchronizowano kanal z Hostem CH=%u\n",
                              millis(), (unsigned)candidate_channel);
            }
            return true;
        }
    }

    if (!wifi_sta_connected) {
        esp_wifi_set_channel(start_channel, WIFI_SECOND_CHAN_NONE);
    }
    return false;
}

void radio_espnow_track_heartbeat(uint32_t *sequence_counter, bool tx_success, bool allow_channel_sync) {
    if (tx_success) {
        heartbeat_fail_streak = 0U;
        return;
    }

    if (++heartbeat_fail_streak >= HEARTBEAT_FAIL_SYNC_THRESHOLD) {
        heartbeat_fail_streak = 0U;
        if (allow_channel_sync) {
            radio_espnow_sync_channel(sequence_counter);
        }
    }
}