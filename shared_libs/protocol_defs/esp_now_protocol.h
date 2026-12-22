/**
 * @file esp_now_protocol.h
 * @brief Definicje binarnego protokołu komunikacyjnego ESP-NOW (AES-128-CCMP),
 *        adresów fizycznych MAC węzłów oraz współdzielonych funkcji logiki domenowej.
 */

#ifndef ESP_NOW_PROTOCOL_H
#define ESP_NOW_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

static const uint8_t MAC_ADDRESS_LENGTH        = 6U;  ///< Długość fizycznego adresu MAC w bajtach
static const uint8_t ESPNOW_KEY_LENGTH         = 16U; ///< Długość kluczy szyfrujących PMK/LMK AES-128 w bajtach
static const uint8_t ZIGBEE_MAX_SLOTS          = 10U; ///< Maksymalna liczba obsługiwanych obwodów Zigbee
static const uint8_t ZIGBEE_NAME_MAX_LENGTH    = 15U; ///< Maksymalna długość nazwy urządzenia Zigbee wraz ze znakiem '\0'
static const uint8_t ESPNOW_UNION_PAYLOAD_SIZE = 18U; ///< Stały rozmiar sekcji danych unii pakietu ESP-NOW w bajtach

/// Adres fizyczny MAC jednostki centralnej Host Node (ESP32-S3).
static const uint8_t MAC_HOST[MAC_ADDRESS_LENGTH]   = {0x44, 0xB1, 0x76, 0xAE, 0x9E, 0x70};

/// Adres fizyczny MAC satelity detekcji gazu Gas Node (ESP32-C6).
static const uint8_t MAC_GAS[MAC_ADDRESS_LENGTH]    = {0x98, 0xA3, 0x16, 0x8F, 0xB6, 0x38};

/// Adres fizyczny MAC satelity kontroli dostępu Door Node (ESP32-C6).
static const uint8_t MAC_DOOR[MAC_ADDRESS_LENGTH]   = {0x98, 0xA3, 0x16, 0x90, 0x28, 0x6C};

/// Adres fizyczny MAC koordynatora Zigbee 3.0 Zigbee Node (ESP32-C6).
static const uint8_t MAC_ZIGBEE[MAC_ADDRESS_LENGTH] = {0x98, 0xA3, 0x16, 0x90, 0x2C, 0x50};

/// Klucz główny (Primary Master Key) inicjalizujący warstwę szyfrowania ESP-NOW.
static const uint8_t ESPNOW_PMK[ESPNOW_KEY_LENGTH] = {
    0x41, 0x52, 0x54, 0x45, 0x4D, 0x49, 0x53, 0x5F,
    0x50, 0x4D, 0x4B, 0x5F, 0x32, 0x30, 0x32, 0x36
};

/// Klucz lokalny (Local Master Key) szyfrujący ramki Unicast algorytmem AES-128-CCMP.
static const uint8_t ESPNOW_LMK[ESPNOW_KEY_LENGTH] = {
    0x41, 0x52, 0x54, 0x45, 0x4D, 0x49, 0x53, 0x5F,
    0x4C, 0x4D, 0x4B, 0x5F, 0x32, 0x30, 0x32, 0x36
};

/// Identyfikatory kategorii węzłów w sieci ESP-NOW.
typedef enum : uint8_t {
    TYPE_HOST         = 1, ///< Satelita host
    TYPE_GAS          = 2, ///< Satelita gazu
    TYPE_DOOR         = 3, ///< Satelita drzwi
    TYPE_ZIGBEE_RELAY = 4  ///< Satelita zigbee
} DeviceType;

/// Kody rozkazów i komunikatów przesyłanych w nagłówku ramki ESP-NOW.
typedef enum : uint8_t {
    CMD_HEARTBEAT    = 0, ///< Cykliczny pakiet obecności i bieżącego stanu (co 1 s)
    CMD_GAS_EVENT    = 1, ///< Natychmiastowe zgłoszenie zmiany poziomu alarmu gazu
    CMD_DOOR_EVENT   = 2, ///< Natychmiastowe zgłoszenie zmiany stanu śluzy drzwiowej
    CMD_ZB_SLOT_SYNC = 3, ///< Zgłoszenie metadanych i stanu pojedynczego slotu Zigbee
    CMD_ZB_SET       = 4, ///< Rozkaz zmiany stanu ON/OFF wybranego slotu Zigbee
    CMD_ZB_REQ_ALL   = 5, ///< Żądanie odświeżenia i pełnego zrzutu wszystkich 10 slotów Zigbee
    CMD_CHANNEL_REQ  = 6, ///< Żądanie weryfikacji kanału radiowego ESP-NOW wysyłane przez satelitę
    CMD_CHANNEL_ACK  = 7  ///< Autorytatywne potwierdzenie aktualnego kanału Wi-Fi Hosta
} PacketCmd;

/// Stany logiczne czujnika gazu MQ-2.
typedef enum : uint8_t {
    GAS_OK     = 0, ///< Stężenie w normie (poniżej progu 1 z uwzględnieniem histerezy)
    GAS_WARN   = 1, ///< Poziom 1: ostrzeżenie o podwyższonym stężeniu gazu
    GAS_ALARM  = 2, ///< Poziom 2: krytyczny alarm gazowy
    GAS_WARMUP = 3  ///< Wstępne wygrzewanie elementu pomiarowego czujnika po starcie zasilania
} GasLevel_t;

/// Stany maszyny bezpieczeństwa kontroli dostępu drzwi.
typedef enum : uint8_t {
    DOOR_DISARMED  = 0, ///< System rozbrojony (stan spoczynkowy)
    DOOR_ARMED     = 1, ///< System uzbrojony (czuwanie na otwarcie kontaktronu)
    DOOR_COUNTDOWN = 2, ///< Drzwi otwarte w stanie uzbrojenia (odliczanie 10 s na kod PIN)
    DOOR_ALARM     = 3  ///< Przekroczony czas na kod PIN (aktywny alarm włamaniowy)
} DoorState_t;

/// Binarna struktura ramki ESP-NOW o stałym rozmiarze 24 bajtów.
typedef struct __attribute__((packed)) {
    uint8_t  source_type;     ///< Kategoria węzła nadającego (DeviceType)
    uint8_t  command;         ///< Typ komunikatu lub rozkazu (PacketCmd)
    uint32_t sequence_number; ///< Monotoniczny licznik wysłanych pakietów danego węzła
    union {
        struct __attribute__((packed)) {
            uint16_t raw_adc; ///< Uśredniony odczyt przetwornika ADC1 (0..4095)
            uint8_t  level;   ///< Aktualny poziom zagrożenia gazowego (GasLevel_t)
        } gas;

        struct __attribute__((packed)) {
            uint8_t state;     ///< Bieżący stan śluzy drzwiowej (DoorState_t)
            uint8_t reed_open; ///< Stan kontaktronu (1 = drzwi otwarte, 0 = zamknięte)
        } door;

        struct __attribute__((packed)) {
            uint8_t  active_slots;   ///< Liczba zarejestrowanych urządzeń Zigbee (0..10)
            uint8_t  pairing_active; ///< Flaga otwartego okna parowania Permit Join (0/1)
            uint16_t state_mask;     ///< Maska bitowa stanów ON/OFF dla slotów 0..9
        } zigbee_heartbeat;

        struct __attribute__((packed)) {
            uint8_t slot_id;                      ///< Indeks slotu wykonawczego (0..9)
            uint8_t is_used;                      ///< Flaga zajętości slotu (1 = sparowany, 0 = pusty)
            uint8_t is_on;                        ///< Bieżący stan obwodu ZCL On/Off (1 = ON, 0 = OFF)
            char    name[ZIGBEE_NAME_MAX_LENGTH]; ///< Nazwa ASCII urządzenia (np. "ZB 1")
        } zigbee_slot;

        struct __attribute__((packed)) {
            uint8_t slot_id;   ///< Indeks docelowego slotu (0..9)
            uint8_t target_on; ///< Żądany stan logiczny przekaźnika (1 = ON, 0 = OFF)
        } zigbee_command;

        struct __attribute__((packed)) {
            uint8_t active_channel; ///< Rzeczywisty kanał interfejsu Wi-Fi Hosta w odpowiedzi CMD_CHANNEL_ACK
        } channel_sync;

        uint8_t raw_bytes[ESPNOW_UNION_PAYLOAD_SIZE]; ///< Wyrównanie stałego rozmiaru unii do 18 bajtów
    } payload;
} EspNowPacket_t;

/**
 * @brief Wyznacza poziom alarmowy czujnika gazu z dwuprogową pętlą histerezy.
 * @param previous_level    Poprzedni stan alarmowy (GasLevel_t).
 * @param raw_adc           Bieżący pomiar z przetwornika ADC (0..4095).
 * @param warning_threshold Próg wejścia w stan ostrzeżenia (GAS_WARN).
 * @param alarm_threshold   Próg wejścia w stan alarmu krytycznego (GAS_ALARM).
 * @param hysteresis        Szerokość histerezy zapobiegającej oscylacjom przy opadaniu stężenia.
 * @return Nowy stan z wyliczenia GasLevel_t.
 */
static inline uint8_t gas_eval_level(
    uint8_t  previous_level,
    uint16_t raw_adc,
    uint16_t warning_threshold,
    uint16_t alarm_threshold,
    uint16_t hysteresis
) {
    if (raw_adc >= alarm_threshold) return GAS_ALARM;

    if (previous_level == GAS_ALARM) {
        if (raw_adc >= (uint16_t)(alarm_threshold - hysteresis)) return GAS_ALARM;
        if (raw_adc >= (uint16_t)(warning_threshold - hysteresis)) return GAS_WARN;
        return GAS_OK;
    }

    if (raw_adc >= warning_threshold) return GAS_WARN;

    if (previous_level == GAS_WARN) {
        if (raw_adc >= (uint16_t)(warning_threshold - hysteresis)) return GAS_WARN;
        return GAS_OK;
    }

    return GAS_OK;
}

/**
 * @brief Weryfikuje poprawność wprowadzonego kodu PIN względem wzorca.
 * @param entered_pin  Łańcuch znaków wpisany na klawiaturze.
 * @param expected_pin Oczekiwany kod PIN z konfiguracji systemu.
 * @return true przy pełnej zgodności obu łańcuchów, false w przeciwnym razie.
 */
static inline bool door_check_pin(const char *entered_pin, const char *expected_pin) {
    if (entered_pin == NULL || expected_pin == NULL) return false;
    return (strcmp(entered_pin, expected_pin) == 0);
}

#endif // ESP_NOW_PROTOCOL_H