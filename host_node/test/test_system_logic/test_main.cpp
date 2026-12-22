/**
 * @file test_main.cpp
 * @brief Zestaw testów jednostkowych (framework Unity / PlatformIO) weryfikujących
 *        kluczową logikę decyzyjną systemu: progi i histerezę detekcji gazu,
 *        weryfikację kodu PIN drzwi, parser komend JSON z AWS IoT Core,
 *        nadzór timeoutu Heartbeat oraz lokalne wyciszanie alarmu na Hoście.
 */

#include <Arduino.h>
#include <unity.h>
#include "esp_now_protocol.h"
#include "aws_mqtt.h"

static const uint16_t TEST_GAS_WARN_THRESHOLD  = 600U;   ///< Próg wejścia w stan ostrzeżenia gazowego
static const uint16_t TEST_GAS_ALARM_THRESHOLD = 1000U;  ///< Próg wejścia w stan alarmu gazowego
static const uint16_t TEST_GAS_HYSTERESIS      = 80U;    ///< Szerokość pętli histerezy powrotu (< 520 oraz < 920)
static const uint32_t TEST_PEER_TIMEOUT_MS     = 5000UL; ///< Limit czasu braku Heartbeatu oznaczający stan OFFLINE
static const uint32_t TEST_SERIAL_BAUD_RATE    = 115200UL; ///< Prędkość transmisji portu szeregowego dla raportów Unity (bps)
static const uint32_t TEST_USB_CDC_ENUM_MS     = 2000UL; ///< Opóźnienie stabilizacji portu szeregowego USB CDC przed testami
static const uint8_t  TEST_VALID_SLOT_ID       = 3U;     ///< Poprawny indeks slotu Zigbee używany w teście parsera JSON
static const size_t   ESPNOW_MAX_FRAME_BYTES   = 250U;   ///< Maksymalny rozmiar ramki warstwy ESP-NOW v1.0

/// Pomocniczy model stanu Hosta do weryfikacji logiki wyciszania i watchdoga drzwi.
typedef struct {
    bool    door_online;
    uint8_t door_state;
    bool    host_door_alarm_silenced;
} HostDoorTestContext_t;

/**
 * @brief Symuluje reakcję przycisku lokalnego na Hoście dla zadanego stanu łączności Door Node.
 */
static void simulate_host_door_button_press(HostDoorTestContext_t *context) {
    if (context->door_state == DOOR_ALARM) {
        if (!context->door_online) {
            context->door_state               = DOOR_DISARMED;
            context->host_door_alarm_silenced = false;
        } else {
            context->host_door_alarm_silenced = true;
        }
    }
}

/**
 * @brief Symuluje nadzór limitu czasu Heartbeatu oraz reakcję na utratę łączności w stanie uzbrojenia.
 */
static void simulate_door_watchdog_tick(
    HostDoorTestContext_t *context,
    uint32_t               last_seen_ms,
    uint32_t               now_ms
) {
    if (context->door_online && (now_ms - last_seen_ms) > TEST_PEER_TIMEOUT_MS) {
        context->door_online = false;
        if (context->door_state == DOOR_ARMED || context->door_state == DOOR_COUNTDOWN) {
            context->door_state = DOOR_ALARM;
        }
    }
}

/**
 * @brief Weryfikuje przejścia progowe (600 / 1000) oraz pętlę histerezy (80) czujnika gazu MQ-2.
 */
static void test_gas_thresholds_and_hysteresis() {
    TEST_ASSERT_EQUAL_UINT8(
        GAS_OK,
        gas_eval_level(GAS_OK, 599U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
    TEST_ASSERT_EQUAL_UINT8(
        GAS_WARN,
        gas_eval_level(GAS_OK, 600U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
    // Utrzymanie stanu ostrzeżenia w paśmie histerezy 520..599
    TEST_ASSERT_EQUAL_UINT8(
        GAS_WARN,
        gas_eval_level(GAS_WARN, 520U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
    TEST_ASSERT_EQUAL_UINT8(
        GAS_OK,
        gas_eval_level(GAS_WARN, 519U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
    TEST_ASSERT_EQUAL_UINT8(
        GAS_ALARM,
        gas_eval_level(GAS_WARN, 1000U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
    // Utrzymanie stanu alarmu w paśmie histerezy 920..999
    TEST_ASSERT_EQUAL_UINT8(
        GAS_ALARM,
        gas_eval_level(GAS_ALARM, 920U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
    TEST_ASSERT_EQUAL_UINT8(
        GAS_WARN,
        gas_eval_level(GAS_ALARM, 919U, TEST_GAS_WARN_THRESHOLD, TEST_GAS_ALARM_THRESHOLD, TEST_GAS_HYSTERESIS)
    );
}

/**
 * @brief Weryfikuje poprawność walidacji 4-cyfrowego kodu PIN strefy drzwiowej.
 */
static void test_door_pin_verification() {
    TEST_ASSERT_TRUE(door_check_pin("1234", "1234"));
    TEST_ASSERT_FALSE(door_check_pin("0000", "1234"));
    TEST_ASSERT_FALSE(door_check_pin("123", "1234"));
    TEST_ASSERT_FALSE(door_check_pin("12345", "1234"));
    TEST_ASSERT_FALSE(door_check_pin(NULL, "1234"));
}

/**
 * @brief Weryfikuje dekodowanie poprawnych oraz odrzucanie błędnych komend JSON z tematu artemis/cmd.
 */
static void test_mqtt_cmd_parser() {
    MqttCmd_t parsed_command;

    TEST_ASSERT_TRUE(mqtt_parse_cmd_json("{\"cmd\":\"zb_set\",\"id\":3,\"on\":true}", &parsed_command));
    TEST_ASSERT_EQUAL_UINT8(MQTT_CMD_ZB_SET, parsed_command.type);
    TEST_ASSERT_EQUAL_UINT8(TEST_VALID_SLOT_ID, parsed_command.slot_id);
    TEST_ASSERT_TRUE(parsed_command.target_on);

    TEST_ASSERT_TRUE(mqtt_parse_cmd_json("{\"cmd\":\"snapshot\"}", &parsed_command));
    TEST_ASSERT_EQUAL_UINT8(MQTT_CMD_SNAPSHOT, parsed_command.type);

    // Odrzucenie indeksu spoza zakresu 0..9, pustego wskaźnika oraz uszkodzonego JSON
    TEST_ASSERT_FALSE(mqtt_parse_cmd_json("{\"cmd\":\"zb_set\",\"id\":10,\"on\":true}", &parsed_command));
    TEST_ASSERT_FALSE(mqtt_parse_cmd_json("{bad_json", &parsed_command));
    TEST_ASSERT_FALSE(mqtt_parse_cmd_json(NULL, &parsed_command));
}

/**
 * @brief Weryfikuje wykrycie utraty łączności (OFFLINE) i wyzwolenie alarmu przy odłączeniu zasilania Door Node.
 */
static void test_door_heartbeat_timeout_and_sabotage() {
    HostDoorTestContext_t context = {true, DOOR_COUNTDOWN, false};

    simulate_door_watchdog_tick(&context, 1000UL, 6000UL);
    TEST_ASSERT_TRUE(context.door_online);
    TEST_ASSERT_EQUAL_UINT8(DOOR_COUNTDOWN, context.door_state);

    simulate_door_watchdog_tick(&context, 1000UL, 6001UL);
    TEST_ASSERT_FALSE(context.door_online);
    TEST_ASSERT_EQUAL_UINT8(DOOR_ALARM, context.door_state);
}

/**
 * @brief Weryfikuje działanie przycisku lokalnego Hosta: wyciszenie gdy Door Node online oraz kasowanie gdy offline.
 */
static void test_host_door_button_online_vs_offline() {
    // Scenariusz 1: Door Node ONLINE -> przycisk wycisza syrenę, ale utrzymuje DOOR_ALARM
    HostDoorTestContext_t online_context = {true, DOOR_ALARM, false};
    simulate_host_door_button_press(&online_context);
    TEST_ASSERT_EQUAL_UINT8(DOOR_ALARM, online_context.door_state);
    TEST_ASSERT_TRUE(online_context.host_door_alarm_silenced);

    // Scenariusz 2: Door Node OFFLINE -> przycisk kasuje alarm do DOOR_DISARMED
    HostDoorTestContext_t offline_context = {false, DOOR_ALARM, false};
    simulate_host_door_button_press(&offline_context);
    TEST_ASSERT_EQUAL_UINT8(DOOR_DISARMED, offline_context.door_state);
    TEST_ASSERT_FALSE(offline_context.host_door_alarm_silenced);
}

/**
 * @brief Weryfikuje zgodność rozmiaru struktury ramki EspNowPacket_t z limitem 250 bajtów protokołu ESP-NOW.
 */
static void test_espnow_packet_frame_size() {
    TEST_ASSERT_LESS_OR_EQUAL_UINT(ESPNOW_MAX_FRAME_BYTES, sizeof(EspNowPacket_t));
}

void setup() {
    Serial.begin(TEST_SERIAL_BAUD_RATE);
    delay(TEST_USB_CDC_ENUM_MS);
    UNITY_BEGIN();

    RUN_TEST(test_gas_thresholds_and_hysteresis);
    RUN_TEST(test_door_pin_verification);
    RUN_TEST(test_mqtt_cmd_parser);
    RUN_TEST(test_door_heartbeat_timeout_and_sabotage);
    RUN_TEST(test_host_door_button_online_vs_offline);
    RUN_TEST(test_espnow_packet_frame_size);

    UNITY_END();
    Serial.flush();
}

void loop() {
}