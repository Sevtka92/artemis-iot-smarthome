/**
 * @file host_state.h
 * @brief Definicja współdzielonej struktury stanu jednostki centralnej (g_host),
 *        kolejki komend z chmury AWS IoT oraz funkcji dostępu chronionego mutexem FreeRTOS.
 */

#ifndef HOST_STATE_H
#define HOST_STATE_H

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>
#include "esp_now_protocol.h"

static const uint32_t HOST_STATE_LOCK_TIMEOUT_MS = 100UL; ///< Maksymalny czas oczekiwania na przejęcie mutexa stanu (ms)
static const uint8_t  HOST_NOTICE_TEXT_LENGTH    = 24U;   ///< Maksymalna długość bufora komunikatów statusu i błędów

/// Reprezentacja pojedynczego obwodu wykonawczego Zigbee w pamięci RAM Hosta.
typedef struct {
    bool is_used;                       ///< Flaga zajętości slotu w tablicy urządzeń
    bool is_on;                         ///< Aktualny stan załączenia przekaźnika (ON/OFF)
    char name[ZIGBEE_NAME_MAX_LENGTH];  ///< Nazwa ASCII urządzenia odebrana z koordynatora Zigbee
} HostZigbeeSlot_t;

/// Globalny obraz stanu całego klastra Artemis przechowywany na jednostce centralnej.
typedef struct {
    bool             wifi_connected;                    ///< Status połączenia z routerem Wi-Fi
    bool             mqtt_connected;                    ///< Status szyfrowanej sesji mTLS z AWS IoT Core

    bool             sht40_sensor_ok;                   ///< Flaga poprawności ostatniego odczytu czujnika SHT40
    float            temperature_celsius;               ///< Zmierzona temperatura otoczenia (°C)
    float            humidity_percent;                  ///< Zmierzona wilgotność względna powietrza (% RH)

    bool             gas_online;                        ///< Status łączności Heartbeat z satelitą gazu
    bool             door_online;                       ///< Status łączności Heartbeat z satelitą drzwi
    bool             zigbee_online;                     ///< Status łączności Heartbeat z koordynatorem Zigbee
    int8_t           gas_rssi_dbm;                      ///< Ostatni poziom mocy sygnału odebranego z Gas Node (dBm)
    int8_t           door_rssi_dbm;                     ///< Ostatni poziom mocy sygnału odebranego z Door Node (dBm)
    int8_t           zigbee_rssi_dbm;                   ///< Ostatni poziom mocy sygnału odebranego z Zigbee Node (dBm)
    uint32_t         gas_last_seen_ms;                  ///< Znacznik czasu (millis) ostatniej ramki z Gas Node
    uint32_t         door_last_seen_ms;                 ///< Znacznik czasu (millis) ostatniej ramki z Door Node
    uint32_t         zigbee_last_seen_ms;               ///< Znacznik czasu (millis) ostatniej ramki z Zigbee Node

    uint16_t         gas_raw_adc;                       ///< Bieżący surowy odczyt ADC czujnika MQ-2 (0..4095)
    uint8_t          gas_level;                         ///< Bieżący stan czujnika gazu (GasLevel_t: 0..3)

    uint8_t          door_state;                        ///< Bieżący stan maszyny bezpieczeństwa drzwi (DoorState_t: 0..3)
    bool             door_reed_open;                    ///< Stan kontaktronu drzwi (true = otwarte)

    bool             zigbee_pairing_active;             ///< Flaga otwartego okna parowania na koordynatorze Zigbee
    HostZigbeeSlot_t zigbee_slots[ZIGBEE_MAX_SLOTS];    ///< Tablica 10 slotów wykonawczych Zigbee

    char             zigbee_notice[HOST_NOTICE_TEXT_LENGTH]; ///< Tymczasowy komunikat informacyjny Zigbee dla ekranu TFT
    uint32_t         zigbee_notice_until_ms;                 ///< Znacznik czasu (millis) wygaśnięcia komunikatu zigbee_notice
    char             command_error[HOST_NOTICE_TEXT_LENGTH]; ///< Ostatni komunikat błędu wykonania komendy z chmury
    uint32_t         command_error_until_ms;                 ///< Znacznik czasu (millis) wygaśnięcia komunikatu command_error
} HostState_t;

/// Typy komend odbieranych z tematu MQTT artemis/cmd.
typedef enum : uint8_t {
    MQTT_CMD_NONE = 0, ///< Brak aktywnej komendy
    MQTT_CMD_ZB_SET,   ///< Rozkaz przełączenia wybranego slotu Zigbee
    MQTT_CMD_SNAPSHOT  ///< Żądanie publikacji pełnego obrazu stanu systemu
} MqttCmdType_t;

/// Zdekodowana komenda sterująca przekazywana kolejką FIFO między zadaniami FreeRTOS.
typedef struct {
    MqttCmdType_t type;      ///< Rodzaj odebranej komendy MQTT
    uint8_t       slot_id;   ///< Indeks docelowego slotu Zigbee (0..9)
    bool          target_on; ///< Żądany stan logiczny ON/OFF
} MqttCmd_t;

extern HostState_t       g_host;       ///< Globalna instancja stanu systemu
extern SemaphoreHandle_t g_host_mutex; ///< Mutex chroniący dostęp do g_host między rdzeniami CPU

/**
 * @brief Zeruje strukturę g_host i alokuje mutex synchronizujący wątki FreeRTOS.
 */
static inline void host_state_init() {
    memset(&g_host, 0, sizeof(g_host));
    if (g_host_mutex == NULL) g_host_mutex = xSemaphoreCreateMutex();
}

/**
 * @brief Przejmuje wyłączny dostęp do struktury g_host z limitem oczekiwania HOST_STATE_LOCK_TIMEOUT_MS.
 * @return true po uzyskaniu blokady, false w przypadku przekroczenia czasu.
 */
static inline bool host_state_lock() {
    return (g_host_mutex != NULL && xSemaphoreTake(g_host_mutex, pdMS_TO_TICKS(HOST_STATE_LOCK_TIMEOUT_MS)) == pdTRUE);
}

/**
 * @brief Zwalnia blokadę mutexa struktury g_host.
 */
static inline void host_state_unlock() {
    if (g_host_mutex != NULL) xSemaphoreGive(g_host_mutex);
}

/**
 * @brief Zamienia numeryczny kod stanu drzwi na łańcuch tekstowy zgodny ze schematem JSON AWS IoT.
 */
static inline const char* door_state_to_str(uint8_t state_code) {
    switch (state_code) {
        case DOOR_ARMED:     return "ARMED";
        case DOOR_COUNTDOWN: return "COUNTDOWN";
        case DOOR_ALARM:     return "ALARM";
        default:             return "DISARMED";
    }
}

#endif // HOST_STATE_H