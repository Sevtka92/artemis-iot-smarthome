/**
 * @file zigbee_manager.cpp
 * @brief Implementacja koordynatora Zigbee 3.0 (stos ZBOSS) z dynamicznym sterowaniem
 *        arbitrem koegzystencji 2.4 GHz (priorytet Wi-Fi/ESP-NOW w spoczynku, symetryczny
 *        podział czasu TDM podczas parowania oraz wykonywania rozkazów sterujących ZCL).
 */

#include "zigbee_manager.h"
#include "radio_espnow.h"
#include "signal_io.h"
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

#include "esp_zigbee_core.h"
#include "zcl/esp_zigbee_zcl_common.h"
#include "zcl/esp_zigbee_zcl_on_off.h"
#include "esp_coexist.h"
#include "esp_wifi.h"

static const uint8_t  ZIGBEE_COORDINATOR_ENDPOINT_ID   = 1U;       ///< Lokalny punkt końcowy (endpoint) koordynatora
static const uint8_t  ZIGBEE_GREEN_POWER_ENDPOINT_ID   = 242U;     ///< Wirtualny endpoint Green Power (0xF2 - pomijany)
static const uint32_t ZIGBEE_COMMAND_BOOST_DURATION_MS = 60UL;     ///< Czas podziału pasma TDM dla rozkazu ZCL (ms)
static const uint32_t ZIGBEE_SYNC_DEFER_MS             = 65UL;     ///< Odroczenie wysyłki CMD_ZB_SLOT_SYNC do zakończenia okna TDM (ms)
static const uint32_t ZIGBEE_MUTEX_LOCK_TIMEOUT_MS     = 100UL;    ///< Maksymalny czas oczekiwania na przejęcie mutexa slotów (ms)
static const uint8_t  ZIGBEE_MAX_CHILDREN_COUNT        = 16U;      ///< Maksymalna liczba bezpośrednich węzłów potomnych w sieci PAN
static const uint32_t ZIGBEE_STACK_TASK_BYTES          = 8192UL;   ///< Rozmiar stosu zadania FreeRTOS obsługującego stos ZBOSS
static const uint8_t  ZIGBEE_STACK_TASK_PRIORITY       = 2U;       ///< Priorytet zadania stosu ZBOSS
static const BaseType_t ZIGBEE_STACK_TASK_CORE         = 0;        ///< Numer rdzenia CPU przypisanego do zadania ZBOSS
static const uint32_t MILLISECONDS_PER_SECOND          = 1000UL;   ///< Przelicznik sekund na milisekundy

static const uint16_t PAIRING_OPEN_BEEP_MS             = 150U;     ///< Czas sygnału dźwiękowego otwarcia okna parowania (ms)
static const uint16_t PAIRING_CLOSE_BEEP_MS            = 120U;     ///< Czas sygnału dźwiękowego zamknięcia okna parowania (ms)
static const uint16_t PAIRING_SUCCESS_BEEP_MS          = 400U;     ///< Czas sygnału dźwiękowego sparowania nowego urządzenia (ms)
static const uint32_t PAIRING_SUCCESS_LED_HOLD_MS      = 600UL;    ///< Czas ciągłego świecenia niebieskiej diody po sparowaniu (ms)
static const uint32_t SLOT_SYNC_INTER_PACKET_DELAY_MS  = 15UL;     ///< Odstęp między kolejnymi ramkami synchronizacji slotów (ms)
static const uint8_t  SLOT_SYNC_MAX_RETRIES            = 2U;       ///< Maksymalna liczba prób transmisji pojedynczej ramki CMD_ZB_SLOT_SYNC
static const uint32_t SLOT_SYNC_OFFLINE_BACKOFF_MS     = 2000UL;   ///< Czas odroczenia ponownej synchronizacji slotów przy braku MAC ACK (ms)
static const uint16_t FACTORY_RESET_BEEP_MS            = 350U;     ///< Czas sygnału dźwiękowego potwierdzającego Factory Reset (ms)
static const uint32_t FACTORY_RESET_NOTIFY_DELAY_MS    = 200UL;    ///< Czas na dostarczenie ramki czyszczącej przed restartem (ms)
static const uint8_t  PAIRING_HEARTBEAT_RETRIES        = 3U;       ///< Liczba prób wysłania Heartbeatu przed przełączeniem radia
static const uint8_t  FACTORY_RESET_HEARTBEAT_RETRIES  = 4U;       ///< Liczba prób wysłania pustego stanu przed resetem fabrycznym

static const char    *NVS_NAMESPACE_ZIGBEE             = "zb_mvp"; ///< Przestrzeń nazw pamięci NVS dla tablicy urządzeń Zigbee
static const char    *NVS_KEY_SLOTS                    = "slots";  ///< Klucz binarny tablicy ZigbeeSlot_t[ZIGBEE_MAX_SLOTS]

/// Dane urządzenia potrzebne do odkrywania jego punktów końcowych ZDO.
typedef struct {
    uint16_t short_address;                            ///< 16-bitowy adres sieciowy NWK odpytywanego węzła
    uint8_t  ieee_address[ZIGBEE_IEEE_ADDRESS_LENGTH]; ///< 64-bitowy adres fizyczny IEEE EUI-64 odpytywanego węzła
} ZdoDiscoveryContext_t;

static Preferences       zigbee_preferences;                 ///< Sterownik pamięci nieulotnej NVS
static SemaphoreHandle_t zigbee_slots_mutex         = NULL;  ///< Mutex chroniący dostęp do tablicy zigbee_slots[]
static ZigbeeSlot_t      zigbee_slots[ZIGBEE_MAX_SLOTS];     ///< Tablica 10 slotów wykonawczych ZCL On/Off
static volatile bool     zigbee_stack_ready         = false; ///< Flaga gotowości uformowanej sieci PAN
static volatile bool     zigbee_pairing_active      = false; ///< Flaga otwartego okna parowania Permit Join
static uint32_t          zigbee_pairing_deadline_ms = 0;     ///< Znacznik czasu (millis) zamknięcia okna parowania
static uint32_t          zigbee_boost_until_ms      = 0;     ///< Znacznik czasu końca okna TDM dla rozkazu ZCL
static volatile uint16_t pending_sync_slot_mask     = 0;     ///< Maska bitowa slotów oczekujących na wysyłkę ESP-NOW
static uint32_t          pending_sync_not_before_ms = 0;     ///< Najwcześniejszy czas (millis) wysyłki potwierdzenia po oknie TDM
static volatile bool     pending_pairing_flash      = false; ///< Flaga sygnalizacji nowo sparowanego urządzenia
static uint32_t          zigbee_tx_sequence         = 0;     ///< Monotoniczny licznik wysłanych ramek CMD_ZB_SLOT_SYNC

/**
 * @brief Przejmuje wyłączny dostęp do tablicy slotów Zigbee z limitem oczekiwania ZIGBEE_MUTEX_LOCK_TIMEOUT_MS.
 */
static bool zigbee_lock() {
    return (zigbee_slots_mutex != NULL &&
            xSemaphoreTake(zigbee_slots_mutex, pdMS_TO_TICKS(ZIGBEE_MUTEX_LOCK_TIMEOUT_MS)) == pdTRUE);
}

/**
 * @brief Zwalnia blokadę mutexa tablicy slotów Zigbee.
 */
static void zigbee_unlock() {
    if (zigbee_slots_mutex != NULL) xSemaphoreGive(zigbee_slots_mutex);
}

/**
 * @brief Przełącza preferencję arbitra koegzystencji 2.4 GHz między Wi-Fi/ESP-NOW a podziałem TDM.
 * @param prefer_zigbee true = podział TDM (Wi-Fi + 802.15.4), false = priorytet Wi-Fi/ESP-NOW.
 */
static void set_radio_coexistence_priority(bool prefer_zigbee) {
#if defined(CONFIG_ESP_COEX_SW_COEXIST_ENABLE) || defined(CONFIG_SW_COEXIST_ENABLE)
    if (!prefer_zigbee) {
        esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
    } else if (zigbee_pairing_active) {
        esp_coex_preference_set(ESP_COEX_PREFER_BT);
    } else {
        esp_coex_preference_set(ESP_COEX_PREFER_BALANCE);
    }
#else
    (void)prefer_zigbee;
#endif
}

/**
 * @brief Wczytuje zapisaną tablicę slotów Zigbee z pamięci nieulotnej NVS.
 */
static void load_slots_from_nvs() {
    memset(zigbee_slots, 0, sizeof(zigbee_slots));
    zigbee_preferences.begin(NVS_NAMESPACE_ZIGBEE, false);
    if (zigbee_preferences.isKey(NVS_KEY_SLOTS) &&
        zigbee_preferences.getBytesLength(NVS_KEY_SLOTS) == sizeof(zigbee_slots)) {
        zigbee_preferences.getBytes(NVS_KEY_SLOTS, zigbee_slots, sizeof(zigbee_slots));
    }
}

/**
 * @brief Zapisuje bieżącą tablicę slotów do NVS (wymaga wcześniejszego zajęcia zigbee_slots_mutex).
 */
static void save_slots_to_nvs_locked() {
    zigbee_preferences.putBytes(NVS_KEY_SLOTS, zigbee_slots, sizeof(zigbee_slots));
}

/**
 * @brief Rejestruje nowy endpoint ZCL On/Off w pierwszym wolnym slocie lub aktualizuje jego adres NWK.
 * @return Indeks przydzielonego slotu (0..9) lub -1 przy braku wolnych miejsc.
 */
static int8_t register_or_update_slot(
    const uint8_t *ieee_address,
    uint16_t       short_address,
    uint8_t        endpoint_id,
    bool          *out_is_new_device
) {
    int8_t existing_slot_index = -1;
    int8_t first_free_index    = -1;
    if (out_is_new_device != NULL) *out_is_new_device = false;

    if (!zigbee_lock()) return -1;

    for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
        if (zigbee_slots[slot_index].is_used &&
            zigbee_slots[slot_index].endpoint_id == endpoint_id &&
            memcmp(zigbee_slots[slot_index].ieee_address, ieee_address, ZIGBEE_IEEE_ADDRESS_LENGTH) == 0) {
            existing_slot_index = (int8_t)slot_index;
            break;
        }
        if (!zigbee_slots[slot_index].is_used && first_free_index < 0) {
            first_free_index = (int8_t)slot_index;
        }
    }

    if (existing_slot_index >= 0) {
        if (zigbee_slots[existing_slot_index].short_address != short_address) {
            zigbee_slots[existing_slot_index].short_address = short_address;
            save_slots_to_nvs_locked();
        }
        pending_sync_slot_mask |= (uint16_t)(1U << existing_slot_index);
        zigbee_unlock();
        return existing_slot_index;
    }

    if (first_free_index >= 0) {
        ZigbeeSlot_t *new_slot = &zigbee_slots[first_free_index];
        memset(new_slot, 0, sizeof(ZigbeeSlot_t));
        new_slot->is_used       = true;
        new_slot->is_on         = false;
        new_slot->endpoint_id   = endpoint_id;
        new_slot->short_address = short_address;
        memcpy(new_slot->ieee_address, ieee_address, ZIGBEE_IEEE_ADDRESS_LENGTH);
        snprintf(new_slot->name, sizeof(new_slot->name), "ZB %u", (unsigned)(first_free_index + 1U));
        save_slots_to_nvs_locked();
        pending_sync_slot_mask |= (uint16_t)(1U << first_free_index);
        if (out_is_new_device != NULL) *out_is_new_device = true;
        zigbee_unlock();
        return first_free_index;
    }

    zigbee_unlock();
    return -1;
}

/**
 * @brief Wysyła zapytanie ZCL Read Attributes dla atrybutu On/Off (0x0000) klastra 0x0006.
 */
static void send_zcl_read_on_off(uint16_t short_address, uint8_t destination_endpoint) {
    uint16_t attribute_id = ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID;
    esp_zb_zcl_read_attr_cmd_t read_request = {};
    read_request.zcl_basic_cmd.dst_addr_u.addr_short = short_address;
    read_request.zcl_basic_cmd.dst_endpoint          = destination_endpoint;
    read_request.zcl_basic_cmd.src_endpoint          = ZIGBEE_COORDINATOR_ENDPOINT_ID;
    read_request.address_mode                        = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT;
    read_request.clusterID                           = ESP_ZB_ZCL_CLUSTER_ID_ON_OFF;
    read_request.attr_number                         = 1;
    read_request.attr_field                          = &attribute_id;
    esp_zb_zcl_read_attr_cmd_req(&read_request);
}

/**
 * @brief Tworzy wiązanie ZDO Bind klastra On/Off urządzenia wykonawczego z koordynatorem.
 */
static void send_zdo_bind_on_off(const uint8_t *ieee_address, uint16_t short_address, uint8_t source_endpoint) {
    esp_zb_zdo_bind_req_param_t bind_request = {};
    memcpy(bind_request.src_address, ieee_address, ZIGBEE_IEEE_ADDRESS_LENGTH);
    bind_request.src_endp      = source_endpoint;
    bind_request.cluster_id    = ESP_ZB_ZCL_CLUSTER_ID_ON_OFF;
    bind_request.dst_addr_mode = ESP_ZB_ZDO_BIND_DST_ADDR_MODE_64_BIT_EXTENDED;
    esp_zb_get_long_address(bind_request.dst_address_u.addr_long);
    bind_request.dst_endp      = ZIGBEE_COORDINATOR_ENDPOINT_ID;
    bind_request.req_dst_addr  = short_address;
    esp_zb_zdo_device_bind_req(&bind_request, NULL, NULL);
}

/**
 * @brief Callback odpowiedzi ZDO Simple Descriptor rejestrujący punkty końcowe obsługujące klaster On/Off.
 */
static void zigbee_simple_descriptor_cb(
    esp_zb_zdp_status_t          zdp_status,
    esp_zb_af_simple_desc_1_1_t *simple_descriptor,
    void                        *user_context
) {
    ZdoDiscoveryContext_t *discovery_context = (ZdoDiscoveryContext_t *)user_context;
    if (discovery_context == NULL) return;

    if (zdp_status == ESP_ZB_ZDP_STATUS_SUCCESS && simple_descriptor != NULL) {
        bool supports_on_off_cluster = false;
        for (uint8_t cluster_index = 0; cluster_index < simple_descriptor->app_input_cluster_count; cluster_index++) {
            if (simple_descriptor->app_cluster_list[cluster_index] == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF) {
                supports_on_off_cluster = true;
                break;
            }
        }
        if (supports_on_off_cluster) {
            bool   is_new_device = false;
            int8_t slot_index    = register_or_update_slot(
                discovery_context->ieee_address,
                discovery_context->short_address,
                simple_descriptor->endpoint,
                &is_new_device
            );
            if (slot_index >= 0) {
                send_zdo_bind_on_off(discovery_context->ieee_address, discovery_context->short_address, simple_descriptor->endpoint);
                send_zcl_read_on_off(discovery_context->short_address, simple_descriptor->endpoint);
                if (is_new_device) {
                    pending_pairing_flash = true;
                    if (Serial) {
                        Serial.printf("[%lu ms] [ZB] ZNALEZIONO: ZB %d (slot %d, ep=%u, nwk=0x%04X)\n",
                                      millis(), (int)slot_index + 1, (int)slot_index,
                                      (unsigned)simple_descriptor->endpoint, (unsigned)discovery_context->short_address);
                    }
                }
            } else if (Serial) {
                Serial.printf("[%lu ms] [ERR] Brak wolnych slotow Zigbee (limit %u)\n",
                              millis(), (unsigned)ZIGBEE_MAX_SLOTS);
            }
        }
    }
    free(discovery_context);
}

/**
 * @brief Callback odpowiedzi ZDO Active Endpoints inicjujący odczyt deskryptora każdego aktywnego endpointu.
 */
static void zigbee_active_endpoints_cb(
    esp_zb_zdp_status_t zdp_status,
    uint8_t             endpoint_count,
    uint8_t            *endpoint_list,
    void               *user_context
) {
    ZdoDiscoveryContext_t *base_context = (ZdoDiscoveryContext_t *)user_context;
    if (base_context == NULL) return;

    if (zdp_status == ESP_ZB_ZDP_STATUS_SUCCESS && endpoint_list != NULL) {
        for (uint8_t index = 0; index < endpoint_count; index++) {
            if (endpoint_list[index] == ZIGBEE_GREEN_POWER_ENDPOINT_ID) continue;
            ZdoDiscoveryContext_t *endpoint_context = (ZdoDiscoveryContext_t *)malloc(sizeof(ZdoDiscoveryContext_t));
            if (endpoint_context != NULL) {
                *endpoint_context = *base_context;
                esp_zb_zdo_simple_desc_req_param_t simple_desc_request = {};
                simple_desc_request.addr_of_interest = base_context->short_address;
                simple_desc_request.endpoint         = endpoint_list[index];
                esp_zb_zdo_simple_desc_req(&simple_desc_request, zigbee_simple_descriptor_cb, endpoint_context);
            }
        }
    }
    free(base_context);
}

/**
 * @brief Aktualizuje stan logiczny slotu na podstawie raportu ZCL Report Attributes lub Read Attributes Response.
 */
static void update_slot_state_from_zcl(uint16_t short_address, uint8_t source_endpoint, bool is_on) {
    if (!zigbee_lock()) return;
    for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
        if (zigbee_slots[slot_index].is_used &&
            zigbee_slots[slot_index].short_address == short_address &&
            zigbee_slots[slot_index].endpoint_id == source_endpoint) {
            if (zigbee_slots[slot_index].is_on != is_on) {
                zigbee_slots[slot_index].is_on = is_on;
                pending_sync_slot_mask        |= (uint16_t)(1U << slot_index);
                if (Serial) {
                    Serial.printf("[%lu ms] [ZB] Raport ZCL: %s (slot %u) -> %s\n",
                                  millis(), zigbee_slots[slot_index].name, (unsigned)slot_index, is_on ? "ON" : "OFF");
                }
            }
            break;
        }
    }
    zigbee_unlock();
}

/**
 * @brief Główny dyspozytor zdarzeń warstwy aplikacji ZCL stosu ESP-Zigbee.
 */
static esp_err_t zigbee_action_handler(esp_zb_core_action_callback_id_t callback_id, const void *message) {
    if (message == NULL) return ESP_OK;

    if (callback_id == ESP_ZB_CORE_REPORT_ATTR_CB_ID) {
        const esp_zb_zcl_report_attr_message_t *report = (const esp_zb_zcl_report_attr_message_t *)message;
        if (report->cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
            report->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID &&
            report->attribute.data.value != NULL) {
            update_slot_state_from_zcl(
                report->src_address.u.short_addr,
                report->src_endpoint,
                (*(uint8_t *)report->attribute.data.value) != 0
            );
        }
    } else if (callback_id == ESP_ZB_CORE_CMD_READ_ATTR_RESP_CB_ID) {
        const esp_zb_zcl_cmd_read_attr_resp_message_t *response =
            (const esp_zb_zcl_cmd_read_attr_resp_message_t *)message;
        for (esp_zb_zcl_read_attr_resp_variable_t *variable = response->variables;
             variable != NULL;
             variable = variable->next) {
            if (variable->status == ESP_ZB_ZCL_STATUS_SUCCESS &&
                variable->attribute.data.value != NULL &&
                response->info.cluster == ESP_ZB_ZCL_CLUSTER_ID_ON_OFF &&
                variable->attribute.id == ESP_ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID) {
                update_slot_state_from_zcl(
                    response->info.src_address.u.short_addr,
                    response->info.src_endpoint,
                    (*(uint8_t *)variable->attribute.data.value) != 0
                );
            }
        }
    }
    return ESP_OK;
}

/**
 * @brief Systemowy handler sygnałów stosu ZBOSS (formowanie sieci PAN, rozruch oraz ogłaszanie nowych urządzeń).
 */
extern "C" void esp_zb_app_signal_handler(esp_zb_app_signal_t *signal_struct) {
    uint32_t                *signal_pointer = signal_struct->p_app_signal;
    esp_err_t                error_status   = signal_struct->esp_err_status;
    esp_zb_app_signal_type_t signal_type    = (esp_zb_app_signal_type_t)*signal_pointer;

    switch (signal_type) {
        case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP:
            esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION);
            break;

        case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START:
        case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:
            if (error_status == ESP_OK) {
                if (esp_zb_bdb_is_factory_new()) {
                    esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_FORMATION);
                } else {
                    zigbee_stack_ready = true;
                    if (Serial) {
                        Serial.printf("[%lu ms] [ZB] Koordynator gotowy (siec odtworzona)\n", millis());
                    }
                    zigbee_sync_all_slots_to_host();
                }
            }
            break;

        case ESP_ZB_BDB_SIGNAL_FORMATION:
            if (error_status == ESP_OK) {
                zigbee_stack_ready = true;
                if (Serial) {
                    Serial.printf("[%lu ms] [ZB] Uformowano nowa siec PAN (CH=%u)\n",
                                  millis(), (unsigned)esp_zb_get_current_channel());
                }
            } else {
                esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_FORMATION);
            }
            break;

        case ESP_ZB_ZDO_SIGNAL_DEVICE_ANNCE: {
            esp_zb_zdo_signal_device_annce_params_t *announce_params =
                (esp_zb_zdo_signal_device_annce_params_t *)esp_zb_app_signal_get_params(signal_pointer);

            if (Serial) {
                Serial.printf("[%lu ms] [ZB] Wykryto urzadzenie (nwk=0x%04X), odpytuje endpointy...\n",
                              millis(), (unsigned)announce_params->device_short_addr);
            }

            ZdoDiscoveryContext_t *discovery_context = (ZdoDiscoveryContext_t *)malloc(sizeof(ZdoDiscoveryContext_t));
            if (discovery_context != NULL) {
                discovery_context->short_address = announce_params->device_short_addr;
                memcpy(discovery_context->ieee_address, announce_params->ieee_addr, ZIGBEE_IEEE_ADDRESS_LENGTH);
                esp_zb_zdo_active_ep_req_param_t active_ep_request = {};
                active_ep_request.addr_of_interest = announce_params->device_short_addr;
                esp_zb_zdo_active_ep_req(&active_ep_request, zigbee_active_endpoints_cb, discovery_context);
            }
            break;
        }

        default:
            break;
    }
}

void zigbee_open_pairing(uint8_t duration_seconds) {
    if (!zigbee_stack_ready || duration_seconds == 0) return;
    if (duration_seconds > ZIGBEE_PERMIT_JOIN_DEFAULT_SECONDS) {
        duration_seconds = ZIGBEE_PERMIT_JOIN_DEFAULT_SECONDS;
    }

    zigbee_pairing_active      = true;
    zigbee_pairing_deadline_ms = millis() + ((uint32_t)duration_seconds * MILLISECONDS_PER_SECOND);
    signal_led_set(SIG_LED_BLINK_BLUE);
    signal_beep_high(PAIRING_OPEN_BEEP_MS);

    // Wysłanie natychmiastowego Heartbeatu przed przełączeniem na podział TDM uprzedza Hosta o parowaniu
    uint8_t  active_slots_count = 0;
    uint16_t state_bitmask      = 0;
    zigbee_get_heartbeat_stats(&active_slots_count, &state_bitmask);

    EspNowPacket_t heartbeat_packet = {};
    heartbeat_packet.source_type                        = TYPE_ZIGBEE_RELAY;
    heartbeat_packet.command                            = CMD_HEARTBEAT;
    heartbeat_packet.sequence_number                    = ++zigbee_tx_sequence;
    heartbeat_packet.payload.zigbee_heartbeat.active_slots   = active_slots_count;
    heartbeat_packet.payload.zigbee_heartbeat.pairing_active = 1;
    heartbeat_packet.payload.zigbee_heartbeat.state_mask     = state_bitmask;
    radio_espnow_send_reliable(MAC_HOST, &heartbeat_packet, PAIRING_HEARTBEAT_RETRIES);

    set_radio_coexistence_priority(true);

    if (esp_zb_lock_acquire(portMAX_DELAY)) {
        esp_zb_bdb_open_network(duration_seconds);
        esp_zb_lock_release();
    }
    if (Serial) {
        Serial.printf("[%lu ms] [ZB] PAROWANIE WLACZONE (%u s)\n", millis(), (unsigned)duration_seconds);
    }
}

void zigbee_close_pairing() {
    if (!zigbee_pairing_active) return;
    zigbee_pairing_active = false;
    signal_led_set(SIG_LED_OFF);
    signal_beep_low(PAIRING_CLOSE_BEEP_MS);

    if (zigbee_stack_ready && esp_zb_lock_acquire(portMAX_DELAY)) {
        esp_zb_bdb_open_network(0);
        esp_zb_lock_release();
    }
    set_radio_coexistence_priority(false);
    if (Serial) {
        Serial.printf("[%lu ms] [ZB] PAROWANIE WYLACZONE\n", millis());
    }
}

bool zigbee_is_pairing() {
    return zigbee_pairing_active;
}

void zigbee_update_pairing_timer() {
    uint32_t now_ms = millis();
    if (zigbee_pairing_active && (int32_t)(now_ms - zigbee_pairing_deadline_ms) >= 0) {
        zigbee_close_pairing();
    }
    // Przywrócenie priorytetu Wi-Fi/ESP-NOW po zakończeniu krótkiego okna podziału TDM rozkazu ZCL
    if (!zigbee_pairing_active && zigbee_boost_until_ms != 0 && (int32_t)(now_ms - zigbee_boost_until_ms) >= 0) {
        zigbee_boost_until_ms = 0;
        set_radio_coexistence_priority(false);
    }
}

bool zigbee_set_slot(uint8_t slot_id, bool target_on) {
    if (!zigbee_stack_ready || slot_id >= ZIGBEE_MAX_SLOTS) return false;

    uint16_t short_address = 0;
    uint8_t  endpoint_id   = 0;
    bool     slot_is_valid = false;
    uint32_t now_ms        = millis();

    if (zigbee_lock()) {
        if (zigbee_slots[slot_id].is_used) {
            short_address              = zigbee_slots[slot_id].short_address;
            endpoint_id                = zigbee_slots[slot_id].endpoint_id;
            zigbee_slots[slot_id].is_on = target_on;
            pending_sync_slot_mask    |= (uint16_t)(1U << slot_id);
            pending_sync_not_before_ms = now_ms + ZIGBEE_SYNC_DEFER_MS;
            slot_is_valid              = true;
        }
        zigbee_unlock();
    }
    if (!slot_is_valid) return false;

    // Tymczasowe włączenie podziału TDM radia 2.4 GHz na czas wysłania rozkazu wykonawczego ZCL
    set_radio_coexistence_priority(true);
    zigbee_boost_until_ms = now_ms + ZIGBEE_COMMAND_BOOST_DURATION_MS;

    esp_zb_zcl_on_off_cmd_t on_off_command = {};
    on_off_command.zcl_basic_cmd.dst_addr_u.addr_short = short_address;
    on_off_command.zcl_basic_cmd.dst_endpoint          = endpoint_id;
    on_off_command.zcl_basic_cmd.src_endpoint          = ZIGBEE_COORDINATOR_ENDPOINT_ID;
    on_off_command.address_mode                        = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT;
    on_off_command.on_off_cmd_id                       = target_on ? ESP_ZB_ZCL_CMD_ON_OFF_ON_ID : ESP_ZB_ZCL_CMD_ON_OFF_OFF_ID;

    if (esp_zb_lock_acquire(portMAX_DELAY)) {
        esp_zb_zcl_on_off_cmd_req(&on_off_command);
        esp_zb_lock_release();
    }
    if (Serial) {
        Serial.printf("[%lu ms] [ZB] Rozkaz ZCL: slot %u -> %s\n",
                      millis(), (unsigned)slot_id, target_on ? "ON" : "OFF");
    }
    return true;
}

void zigbee_poll_all_states() {
    if (!zigbee_stack_ready) return;
    ZigbeeSlot_t slots_snapshot[ZIGBEE_MAX_SLOTS];
    if (!zigbee_lock()) return;
    memcpy(slots_snapshot, zigbee_slots, sizeof(slots_snapshot));
    zigbee_unlock();

    if (esp_zb_lock_acquire(portMAX_DELAY)) {
        for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
            if (slots_snapshot[slot_index].is_used) {
                send_zcl_read_on_off(slots_snapshot[slot_index].short_address, slots_snapshot[slot_index].endpoint_id);
            }
        }
        esp_zb_lock_release();
    }
}

void zigbee_get_heartbeat_stats(uint8_t *out_active_slots, uint16_t *out_state_mask) {
    uint8_t  active_count  = 0;
    uint16_t state_bitmask = 0;
    if (zigbee_lock()) {
        for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
            if (zigbee_slots[slot_index].is_used) {
                active_count++;
                if (zigbee_slots[slot_index].is_on) {
                    state_bitmask |= (uint16_t)(1U << slot_index);
                }
            }
        }
        zigbee_unlock();
    }
    if (out_active_slots != NULL) *out_active_slots = active_count;
    if (out_state_mask   != NULL) *out_state_mask   = state_bitmask;
}

void zigbee_sync_all_slots_to_host() {
    if (!zigbee_lock()) return;
    pending_sync_slot_mask = (uint16_t)((1U << ZIGBEE_MAX_SLOTS) - 1U);
    zigbee_unlock();
}

void zigbee_flush_pending_syncs() {
    if (pending_pairing_flash) {
        pending_pairing_flash = false;
        signal_beep_high(PAIRING_SUCCESS_BEEP_MS);
        signal_led_set(SIG_LED_BLUE);
        delay(PAIRING_SUCCESS_LED_HOLD_MS);
        signal_led_set(zigbee_pairing_active ? SIG_LED_BLINK_BLUE : SIG_LED_OFF);
    }

    uint16_t sync_mask = 0;
    if (zigbee_lock()) {
        // Warunek odracza wysyłkę potwierdzenia po ESP-NOW do zakończenia okna transmisji ZCL
        if (pending_sync_slot_mask != 0 && (int32_t)(millis() - pending_sync_not_before_ms) >= 0) {
            sync_mask              = pending_sync_slot_mask;
            pending_sync_slot_mask = 0;
        }
        zigbee_unlock();
    }
    if (sync_mask == 0) return;

    bool restore_zigbee_priority = (zigbee_pairing_active || zigbee_boost_until_ms != 0);
    if (restore_zigbee_priority) {
        set_radio_coexistence_priority(false);
    }

    uint16_t failed_sync_mask = 0; ///< Maska slotów, dla których transmisja ESP-NOW nie uzyskała MAC ACK
    for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
        if ((sync_mask & (1U << slot_index)) == 0) continue;

        EspNowPacket_t sync_packet = {};
        bool slot_copied = false;
        if (zigbee_lock()) {
            sync_packet.source_type                  = TYPE_ZIGBEE_RELAY;
            sync_packet.command                      = CMD_ZB_SLOT_SYNC;
            sync_packet.sequence_number              = ++zigbee_tx_sequence;
            sync_packet.payload.zigbee_slot.slot_id  = slot_index;
            sync_packet.payload.zigbee_slot.is_used  = zigbee_slots[slot_index].is_used ? 1 : 0;
            sync_packet.payload.zigbee_slot.is_on    = zigbee_slots[slot_index].is_on   ? 1 : 0;
            strncpy(sync_packet.payload.zigbee_slot.name, zigbee_slots[slot_index].name,
                    sizeof(sync_packet.payload.zigbee_slot.name) - 1);
            slot_copied = true;
            zigbee_unlock();
        }
        if (slot_copied) {
            if (radio_espnow_send_reliable(MAC_HOST, &sync_packet, SLOT_SYNC_MAX_RETRIES)) {
                if (sync_packet.payload.zigbee_slot.is_used && Serial) {
                    Serial.printf("[%lu ms] [ESPNOW] Wyslano do Hosta: %s (slot %u) stan=%s\n",
                                  millis(), sync_packet.payload.zigbee_slot.name, (unsigned)slot_index,
                                  sync_packet.payload.zigbee_slot.is_on ? "ON" : "OFF");
                }
            } else {
                // Zachowanie bieżącego i wszystkich pozostałych niewysłanych bitów z sync_mask oraz przerwanie pętli
                failed_sync_mask |= (uint16_t)(sync_mask & ~((1U << slot_index) - 1U));
                if (Serial) {
                    Serial.printf("[%lu ms] [ERR] ESP-NOW sync slot %u fail\n", millis(), (unsigned)slot_index);
                }
                break;
            }
            delay(SLOT_SYNC_INTER_PACKET_DELAY_MS);
        }
    }

    if (restore_zigbee_priority) {
        set_radio_coexistence_priority(true);
    }

    if (failed_sync_mask != 0 && zigbee_lock()) {
        pending_sync_slot_mask    |= failed_sync_mask;
        pending_sync_not_before_ms = millis() + SLOT_SYNC_OFFLINE_BACKOFF_MS;
        zigbee_unlock();
    }
}

void zigbee_factory_reset() {
    if (Serial) {
        Serial.printf("[%lu ms] [ZB] FACTORY RESET: czyszczenie NVS i zb_storage...\n", millis());
    }
    signal_led_set(SIG_LED_RED);
    signal_beep_low(FACTORY_RESET_BEEP_MS);

    if (zigbee_lock()) {
        memset(zigbee_slots, 0, sizeof(zigbee_slots));
        zigbee_preferences.clear();
        zigbee_unlock();
    }

    EspNowPacket_t empty_heartbeat = {};
    empty_heartbeat.source_type                        = TYPE_ZIGBEE_RELAY;
    empty_heartbeat.command                            = CMD_HEARTBEAT;
    empty_heartbeat.sequence_number                    = ++zigbee_tx_sequence;
    empty_heartbeat.payload.zigbee_heartbeat.active_slots   = 0;
    empty_heartbeat.payload.zigbee_heartbeat.pairing_active = 0;
    empty_heartbeat.payload.zigbee_heartbeat.state_mask     = 0;
    radio_espnow_send_reliable(MAC_HOST, &empty_heartbeat, FACTORY_RESET_HEARTBEAT_RETRIES);
    delay(FACTORY_RESET_NOTIFY_DELAY_MS);

    if (zigbee_stack_ready && esp_zb_lock_acquire(portMAX_DELAY)) {
        esp_zb_factory_reset();
        esp_zb_lock_release();
    }
    ESP.restart();
}

/**
 * @brief Zadanie FreeRTOS inicjujące i uruchamiające główną pętlę stosu Zigbee ZBOSS.
 */
static void vTask_Zigbee_Stack(void *pvParameters) {
    (void)pvParameters;
    esp_wifi_set_ps(WIFI_PS_NONE);

#if defined(CONFIG_ESP_COEX_SW_COEXIST_ENABLE) || defined(CONFIG_SW_COEXIST_ENABLE)
    esp_coex_wifi_i154_enable();
    esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
#endif

    esp_zb_platform_config_t platform_config = {};
    platform_config.radio_config.radio_mode          = ZB_RADIO_MODE_NATIVE;
    platform_config.host_config.host_connection_mode = ZB_HOST_CONNECTION_MODE_NONE;
    esp_zb_platform_config(&platform_config);

    esp_zb_cfg_t network_config = {};
    network_config.esp_zb_role                   = ESP_ZB_DEVICE_TYPE_COORDINATOR;
    network_config.install_code_policy           = false;
    network_config.nwk_cfg.zczr_cfg.max_children = ZIGBEE_MAX_CHILDREN_COUNT;
    esp_zb_init(&network_config);

    esp_zb_cluster_list_t   *cluster_list  = esp_zb_zcl_cluster_list_create();
    esp_zb_attribute_list_t *basic_cluster = esp_zb_basic_cluster_create(NULL);
    esp_zb_cluster_list_add_basic_cluster(cluster_list, basic_cluster, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE);

    esp_zb_attribute_list_t *on_off_client = esp_zb_zcl_attr_list_create(ESP_ZB_ZCL_CLUSTER_ID_ON_OFF);
    esp_zb_cluster_list_add_on_off_cluster(cluster_list, on_off_client, ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE);

    esp_zb_ep_list_t        *endpoint_list   = esp_zb_ep_list_create();
    esp_zb_endpoint_config_t endpoint_config = {
        .endpoint           = ZIGBEE_COORDINATOR_ENDPOINT_ID,
        .app_profile_id     = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id      = ESP_ZB_HA_ON_OFF_SWITCH_DEVICE_ID,
        .app_device_version = 0
    };
    esp_zb_ep_list_add_ep(endpoint_list, cluster_list, endpoint_config);
    esp_zb_device_register(endpoint_list);

    esp_zb_core_action_handler_register(zigbee_action_handler);
    esp_zb_set_primary_network_channel_set(ESP_ZB_TRANSCEIVER_ALL_CHANNELS_MASK);

    esp_zb_start(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    esp_zb_stack_main_loop();
}

void zigbee_manager_start() {
    if (zigbee_slots_mutex == NULL) {
        zigbee_slots_mutex = xSemaphoreCreateMutex();
    }
    load_slots_from_nvs();
    xTaskCreatePinnedToCore(
        vTask_Zigbee_Stack,
        "Task_Zigbee",
        ZIGBEE_STACK_TASK_BYTES,
        NULL,
        ZIGBEE_STACK_TASK_PRIORITY,
        NULL,
        ZIGBEE_STACK_TASK_CORE
    );
}