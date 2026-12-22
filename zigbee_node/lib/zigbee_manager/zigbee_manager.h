/**
 * @file zigbee_manager.h
 * @brief Publiczny interfejs koordynatora sieci Zigbee 3.0 (stos ZBOSS, klaster ZCL On/Off):
 *        zarządzanie oknem parowania Permit Join, dynamicznym podziałem czasu antenowego TDM,
 *        trwałą tablicą slotów w pamięci NVS oraz synchronizacją stanów z Hostem po ESP-NOW.
 */

#ifndef ZIGBEE_MANAGER_H
#define ZIGBEE_MANAGER_H

#include <Arduino.h>
#include "esp_now_protocol.h"

static const uint8_t ZIGBEE_PERMIT_JOIN_DEFAULT_SECONDS = 180U; ///< Domyślny czas otwarcia okna parowania Permit Join (s)
static const uint8_t ZIGBEE_IEEE_ADDRESS_LENGTH         = 8U;   ///< Długość fizycznego adresu IEEE EUI-64 w bajtach

/// Reprezentacja pojedynczego obwodu wykonawczego Zigbee utrwalana w pamięci nieulotnej NVS.
typedef struct {
    bool     is_used;                                  ///< Flaga zajęcia slotu w tablicy NVS
    bool     is_on;                                    ///< Aktualny stan obwodu ZCL On/Off
    uint8_t  endpoint_id;                              ///< Numer punktu końcowego (endpoint) urządzenia Zigbee
    uint16_t short_address;                            ///< 16-bitowy adres sieciowy NWK w sieci Zigbee
    uint8_t  ieee_address[ZIGBEE_IEEE_ADDRESS_LENGTH]; ///< 64-bitowy adres fizyczny IEEE EUI-64 urządzenia
    char     name[ZIGBEE_NAME_MAX_LENGTH];             ///< Krótka nazwa ASCII urządzenia (np. "ZB 1")
} ZigbeeSlot_t;

/**
 * @brief Wczytuje zapisaną tablicę slotów z pamięci NVS i uruchamia zadanie FreeRTOS stosu ZBOSS.
 */
void zigbee_manager_start();

/**
 * @brief Otwiera okno parowania Permit Join na zadaną liczbę sekund (1..180 s) w trybie podziału TDM.
 * @param duration_seconds Czas otwarcia sieci dla nowych urządzeń w sekundach.
 */
void zigbee_open_pairing(uint8_t duration_seconds = ZIGBEE_PERMIT_JOIN_DEFAULT_SECONDS);

/**
 * @brief Natychmiast zamyka aktywne okno parowania nowych urządzeń Zigbee i przywraca priorytet Wi-Fi.
 */
void zigbee_close_pairing();

/**
 * @brief Sprawdza, czy okno parowania sieci Zigbee jest aktualnie otwarte.
 * @return true podczas trwania procedury Permit Join.
 */
bool zigbee_is_pairing();

/**
 * @brief Nadzoruje wygaśnięcie okna parowania oraz okna podziału TDM dla rozkazów ZCL (wywoływać z loop()).
 */
void zigbee_update_pairing_timer();

/**
 * @brief Wysyła rozkaz ZCL On/Off (0x0006) do wybranego slotu (0..9) z krótkim oknem TDM i odracza wysyłkę potwierdzenia.
 * @param slot_id   Indeks docelowego slotu w tablicy urządzeń.
 * @param target_on Żądany stan logiczny obwodu (true = ON, false = OFF).
 * @return true jeśli slot jest zajęty i rozkaz został przekazany do kolejki stosu ZBOSS.
 */
bool zigbee_set_slot(uint8_t slot_id, bool target_on);

/**
 * @brief Wysyła zapytanie ZCL Read Attributes (0x0006) do wszystkich zarejestrowanych urządzeń.
 */
void zigbee_poll_all_states();

/**
 * @brief Wyznacza liczbę aktywnych slotów oraz maskę bitową stanów ON/OFF do pakietu Heartbeat.
 * @param out_active_slots Wskaźnik na zmienną wynikową liczby zajętych slotów.
 * @param out_state_mask   Wskaźnik na 16-bitową maskę stanów załączenia poszczególnych slotów.
 */
void zigbee_get_heartbeat_stats(uint8_t *out_active_slots, uint16_t *out_state_mask);

/**
 * @brief Oznacza wszystkie zajęte sloty do synchronizacji z Host Node.
 */
void zigbee_sync_all_slots_to_host();

/**
 * @brief Wysyła oczekujące aktualizacje zajętych slotów po ESP-NOW z zachowaniem priorytetu Wi-Fi (wywoływać z loop()).
 */
void zigbee_flush_pending_syncs();

/**
 * @brief Czyści pamięć NVS slotów, powiadamia Hosta o wyzerowaniu listy, resetuje stos Zigbee i restartuje układ.
 */
void zigbee_factory_reset();

#endif // ZIGBEE_MANAGER_H