/**
 * @file radio_espnow.h
 * @brief Publiczny interfejs szyfrowanej warstwy radiowej ESP-NOW (AES-128-CCMP)
 *        z kolejką odbiorczą FIFO oraz niezawodną transmisją Unicast (MAC ACK).
 */

#ifndef RADIO_ESPNOW_H
#define RADIO_ESPNOW_H

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include "esp_now_protocol.h"

static const uint8_t ESPNOW_DEFAULT_MAX_RETRIES = 7U; ///< Domyślna liczba prób transmisji pakietu Unicast

/// Struktura zdarzenia odbiorczego umieszczana w kolejce FreeRTOS.
typedef struct {
    uint8_t        source_mac[MAC_ADDRESS_LENGTH]; ///< Fizyczny adres MAC nadawcy pakietu
    int8_t         rssi_dbm;                       ///< Poziom mocy sygnału odebranego w dBm
    EspNowPacket_t packet;                         ///< Zdekodowana ramka binarna protokołu
} RadioRxMessage_t;

extern QueueHandle_t radio_rx_queue; ///< Globalna kolejka FIFO przechowująca odebrane pakiety ESP-NOW

/**
 * @brief Inicjalizuje stos ESP-NOW, ustawia klucz PMK, rejestruje callbacki TX/RX oraz tworzy kolejkę FIFO.
 * @return true po poprawnej inicjalizacji warstwy radiowej.
 */
bool radio_espnow_init();

/**
 * @brief Rejestruje węzeł docelowy z włączonym sprzętowym szyfrowaniem AES-128-CCMP (klucz LMK).
 * @param peer_mac 6-bajtowy adres fizyczny MAC rejestrowanego urządzenia.
 * @return true jeśli węzeł został zarejestrowany lub już istniał w tablicy peerów.
 */
bool radio_espnow_add_peer(const uint8_t *peer_mac);

/**
 * @brief Wysyła pakiet zaszyfrowanym Unicastem z oczekiwaniem na sprzętowy 802.11 MAC ACK i ponowieniami.
 * @param destination_mac 6-bajtowy adres MAC adresata (musi być wcześniej zarejestrowany).
 * @param packet          Wskaźnik na wysyłaną strukturę pakietu.
 * @param max_retries     Maksymalna liczba prób transmisji przy braku potwierdzenia ACK.
 * @return true po otrzymaniu potwierdzenia MAC ACK od adresata.
 */
bool radio_espnow_send_reliable(
    const uint8_t        *destination_mac,
    const EspNowPacket_t *packet,
    uint8_t               max_retries = ESPNOW_DEFAULT_MAX_RETRIES
);

/**
 * @brief Synchronizuje kanał radiowy ESP-NOW z Hostem za pomocą ramki CMD_CHANNEL_REQ / CMD_CHANNEL_ACK,
 *        rozpoczynając od kanału zapisanego w NVS (lub aktywnego kanału Wi-Fi STA) i zapisując wynik w NVS.
 * @param sequence_counter Wskaźnik na monotoniczny licznik sekwencji pakietów węzła.
 * @return true po uzyskaniu autorytatywnego potwierdzenia CMD_CHANNEL_ACK od Hosta.
 */
bool radio_espnow_sync_channel(uint32_t *sequence_counter);

/**
 * @brief Zlicza kolejne nieudane transmisje pakietu CMD_HEARTBEAT i uruchamia ponowną synchronizację
 *        kanału po przekroczeniu progu utraty łączności z Hostem.
 * @param sequence_counter   Wskaźnik na monotoniczny licznik sekwencji pakietów węzła.
 * @param tx_success         Wynik ostatniej próby transmisji pakietu Heartbeat.
 * @param allow_channel_sync Flaga zezwalająca na przełączanie kanałów (false podczas OTA lub parowania Zigbee).
 */
void radio_espnow_track_heartbeat(uint32_t *sequence_counter, bool tx_success, bool allow_channel_sync = true);

#endif // RADIO_ESPNOW_H