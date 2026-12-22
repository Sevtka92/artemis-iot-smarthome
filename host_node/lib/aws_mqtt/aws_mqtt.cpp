/**
 * @file aws_mqtt.cpp
 * @brief Implementacja dwukierunkowej komunikacji z AWS IoT Core (MQTT over mTLS):
 *        serializacja stanu systemu do JSON (artemis/state) oraz dekodowanie rozkazów (artemis/cmd).
 */

#include "aws_mqtt.h"
#include "aws_iot_credentials.h"
#include <mqtt_client.h>
#include <esp_idf_version.h>
#include <ArduinoJson.h>
#include <string.h>

static const uint8_t  COMMAND_QUEUE_CAPACITY  = 8U;    ///< Pojemność kolejki rozkazów z aplikacji
static const uint16_t MQTT_BUFFER_SIZE_BYTES  = 2048U; ///< Rozmiar bufora TX/RX dla dokumentu JSON stanu
static const uint16_t RX_PAYLOAD_MAX_BYTES    = 256U;  ///< Maksymalna długość odbieranego rozkazu JSON
static const int      MQTT_QOS_AT_LEAST_ONCE  = 1;     ///< Poziom jakości usług MQTT QoS 1
static const int      MQTT_RETAIN_ENABLED     = 0;     ///< Flaga zachowania ostatniego stanu na brokerze (Retain = 0)
static const uint8_t  JSON_FLOAT_DECIMALS     = 1U;    ///< Liczba miejsc po przecinku dla pomiarów SHT40 w JSON

QueueHandle_t mqtt_cmd_queue = NULL; ///< Kolejka FIFO przekazująca zdekodowane rozkazy do zadania logiki

static esp_mqtt_client_handle_t mqtt_client       = NULL;  ///< Uchwyt klienta ESP-IDF MQTT
static bool                     mqtt_started      = false; ///< Flaga uruchomienia wątku klienta MQTT
static volatile bool            publish_requested = false; ///< Flaga żądania publikacji artemis/state

/**
 * @brief Waliduje i dekoduje strukturę JSON komendy sterującej odebranej z tematu artemis/cmd.
 */
bool mqtt_parse_cmd_json(const char *json_payload, MqttCmd_t *out_command) {
    if (json_payload == NULL || out_command == NULL) return false;
    memset(out_command, 0, sizeof(MqttCmd_t));

    JsonDocument json_document;
    if (deserializeJson(json_document, json_payload) != DeserializationError::Ok) return false;

    const char *command_name = json_document["cmd"].as<const char *>();
    if (command_name == NULL) return false;

    if (strcmp(command_name, "snapshot") == 0) {
        out_command->type = MQTT_CMD_SNAPSHOT;
        return true;
    }

    if (strcmp(command_name, "zb_set") == 0) {
        if (!json_document["id"].is<int>() || !json_document["on"].is<bool>()) return false;
        int slot_index = json_document["id"].as<int>();
        if (slot_index < 0 || slot_index >= (int)ZIGBEE_MAX_SLOTS) return false;

        out_command->type      = MQTT_CMD_ZB_SET;
        out_command->slot_id   = (uint8_t)slot_index;
        out_command->target_on = json_document["on"].as<bool>();
        return true;
    }

    return false;
}

/**
 * @brief Obsługuje zdarzenia stosu ESP-IDF MQTT (połączenie mTLS, rozłączenie, odbiór danych z artemis/cmd).
 */
static void mqtt_event_handler(void *handler_args, esp_event_base_t event_base, int32_t event_id, void *event_data) {
    (void)handler_args;
    (void)event_base;
    esp_mqtt_event_handle_t mqtt_event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            if (host_state_lock()) {
                g_host.mqtt_connected = true;
                host_state_unlock();
            }
            esp_mqtt_client_subscribe(mqtt_client, MQTT_TOPIC_CMD, MQTT_QOS_AT_LEAST_ONCE);
            publish_requested = true;
            if (Serial) {
                Serial.printf("[%lu ms] [MQTT] Polaczono z AWS IoT Core (mTLS)\n", millis());
            }
            break;

        case MQTT_EVENT_DISCONNECTED:
            if (host_state_lock()) {
                g_host.mqtt_connected = false;
                host_state_unlock();
            }
            if (Serial) {
                Serial.printf("[%lu ms] [MQTT] Rozlaczono z AWS IoT Core\n", millis());
            }
            break;

        case MQTT_EVENT_DATA:
            if (mqtt_event->data != NULL && mqtt_event->data_len > 0 && mqtt_event->data_len < (int)RX_PAYLOAD_MAX_BYTES) {
                char payload_buffer[RX_PAYLOAD_MAX_BYTES];
                memcpy(payload_buffer, mqtt_event->data, (size_t)mqtt_event->data_len);
                payload_buffer[mqtt_event->data_len] = '\0';

                MqttCmd_t parsed_command;
                if (mqtt_parse_cmd_json(payload_buffer, &parsed_command)) {
                    if (mqtt_cmd_queue != NULL) xQueueSend(mqtt_cmd_queue, &parsed_command, 0);
                } else {
                    if (Serial) {
                        Serial.printf("[%lu ms] [ERR] Niepoprawna komenda MQTT: %s\n", millis(), payload_buffer);
                    }
                    if (host_state_lock()) {
                        strncpy(g_host.command_error, "INVALID_CMD", sizeof(g_host.command_error) - 1);
                        host_state_unlock();
                    }
                    publish_requested = true;
                }
            }
            break;

        default:
            break;
    }
}

/**
 * @brief Serializuje bieżącą migawkę stanu g_host do formatu JSON i publikuje na temat artemis/state.
 */
static void publish_state_json() {
    if (mqtt_client == NULL) return;

    HostState_t current_snapshot;
    if (!host_state_lock()) return;
    publish_requested = false;
    current_snapshot  = g_host;
    host_state_unlock();

    JsonDocument json_document;
    if (current_snapshot.sht40_sensor_ok) {
        json_document["temp_c"] = serialized(String(current_snapshot.temperature_celsius, (unsigned int)JSON_FLOAT_DECIMALS));
        json_document["hum_rh"] = serialized(String(current_snapshot.humidity_percent, (unsigned int)JSON_FLOAT_DECIMALS));
    } else {
        json_document["temp_c"] = nullptr;
        json_document["hum_rh"] = nullptr;
    }

    JsonObject online_object = json_document["online"].to<JsonObject>();
    online_object["gas"]     = current_snapshot.gas_online;
    online_object["door"]    = current_snapshot.door_online;
    online_object["zigbee"]  = current_snapshot.zigbee_online;

    json_document["gas_level"]  = current_snapshot.gas_level;
    json_document["door_state"] = door_state_to_str(current_snapshot.door_state);

    JsonArray zigbee_array = json_document["zigbee"].to<JsonArray>();
    for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
        if (!current_snapshot.zigbee_slots[slot_index].is_used) continue;
        JsonObject zigbee_item = zigbee_array.add<JsonObject>();
        zigbee_item["id"]      = slot_index;
        zigbee_item["name"]    = current_snapshot.zigbee_slots[slot_index].name;
        zigbee_item["on"]      = current_snapshot.zigbee_slots[slot_index].is_on;
    }

    if (current_snapshot.command_error[0] != '\0') {
        json_document["cmd_error"] = current_snapshot.command_error;
    } else {
        json_document["cmd_error"] = nullptr;
    }

    String serialized_payload;
    serializeJson(json_document, serialized_payload);
    int message_id = esp_mqtt_client_publish(
        mqtt_client,
        MQTT_TOPIC_STATE,
        serialized_payload.c_str(),
        (int)serialized_payload.length(),
        MQTT_QOS_AT_LEAST_ONCE,
        MQTT_RETAIN_ENABLED
    );
    if (Serial) {
        Serial.printf("[%lu ms] [MQTT] PUB %s (%u B, id=%d)\n",
                      millis(), MQTT_TOPIC_STATE, (unsigned)serialized_payload.length(), message_id);
    }
}

void aws_mqtt_init() {
    if (mqtt_cmd_queue == NULL) {
        mqtt_cmd_queue = xQueueCreate(COMMAND_QUEUE_CAPACITY, sizeof(MqttCmd_t));
    }
}

void aws_mqtt_manage(bool wifi_connected) {
    if (wifi_connected) {
        if (mqtt_client == NULL) {
            esp_mqtt_client_config_t mqtt_config = {};
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
            mqtt_config.broker.address.hostname                = AWS_IOT_ENDPOINT;
            mqtt_config.broker.address.port                    = AWS_IOT_PORT;
            mqtt_config.broker.address.transport               = MQTT_TRANSPORT_OVER_SSL;
            mqtt_config.broker.verification.certificate        = AWS_ROOT_CA1_PEM;
            mqtt_config.credentials.client_id                  = AWS_HOST1_CLIENT_ID;
            mqtt_config.credentials.authentication.certificate = AWS_HOST1_CERT_PEM;
            mqtt_config.credentials.authentication.key         = AWS_HOST1_PRIVATE_KEY_PEM;
            mqtt_config.buffer.size                            = MQTT_BUFFER_SIZE_BYTES;
            mqtt_config.buffer.out_size                        = MQTT_BUFFER_SIZE_BYTES;
#else
            mqtt_config.host                                   = AWS_IOT_ENDPOINT;
            mqtt_config.port                                   = AWS_IOT_PORT;
            mqtt_config.transport                              = MQTT_TRANSPORT_OVER_SSL;
            mqtt_config.cert_pem                               = AWS_ROOT_CA1_PEM;
            mqtt_config.client_id                              = AWS_HOST1_CLIENT_ID;
            mqtt_config.client_cert_pem                        = AWS_HOST1_CERT_PEM;
            mqtt_config.client_key_pem                         = AWS_HOST1_PRIVATE_KEY_PEM;
            mqtt_config.buffer_size                            = MQTT_BUFFER_SIZE_BYTES;
            mqtt_config.out_buffer_size                        = MQTT_BUFFER_SIZE_BYTES;
#endif
            mqtt_client = esp_mqtt_client_init(&mqtt_config);
            if (mqtt_client != NULL) {
                esp_mqtt_client_register_event(mqtt_client, (esp_mqtt_event_id_t)ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
            }
        }
        if (mqtt_client != NULL && !mqtt_started) {
            esp_mqtt_client_start(mqtt_client);
            mqtt_started = true;
        }
    } else if (mqtt_client != NULL && mqtt_started) {
        esp_mqtt_client_stop(mqtt_client);
        mqtt_started = false;
        if (host_state_lock()) {
            g_host.mqtt_connected = false;
            host_state_unlock();
        }
    }
}

void aws_mqtt_request_publish() {
    publish_requested = true;
}

void aws_mqtt_loop() {
    bool is_connected = false;
    if (host_state_lock()) {
        is_connected = g_host.mqtt_connected;
        host_state_unlock();
    }
    if (is_connected && publish_requested) {
        publish_state_json();
    }
}