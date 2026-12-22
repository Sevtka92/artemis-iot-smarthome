/**
 * @file aws_mqtt.h
 * @brief Publiczny interfejs klienta AWS IoT Core (MQTT over mTLS, port 8883)
 *        oraz parsera komend JSON z tematu artemis/cmd.
 */

#ifndef AWS_MQTT_H
#define AWS_MQTT_H

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include "host_state.h"

extern QueueHandle_t mqtt_cmd_queue; ///< Kolejka FIFO zdekodowanych rozkazów z tematu artemis/cmd

/**
 * @brief Parsuje surowy ładunek JSON komendy sterującej z AWS IoT (testowalna jednostkowo w Unity).
 * @param json_payload Surowy łańcuch znaków JSON odebrany z tematu artemis/cmd.
 * @param out_command  Struktura wynikowa wypełniana po pozytywnej walidacji.
 * @return true jeśli komunikat ma poprawną składnię i mieści się w zakresie parametrów.
 */
bool mqtt_parse_cmd_json(const char *json_payload, MqttCmd_t *out_command);

/**
 * @brief Alokuje kolejkę komend MQTT w pamięci FreeRTOS.
 */
void aws_mqtt_init();

/**
 * @brief Zarządza sesją mTLS z AWS IoT Core (uruchamia przy aktywnym Wi-Fi, zatrzymuje przy rozłączeniu).
 * @param wifi_connected Aktualny status połączenia z routerem Wi-Fi.
 */
void aws_mqtt_manage(bool wifi_connected);

/**
 * @brief Zleca asynchroniczną publikację bieżącego stanu na temat artemis/state (QoS 1, Retain = 1).
 */
void aws_mqtt_request_publish();

/**
 * @brief Wykonuje oczekującą publikację stanu do chmury AWS IoT (wywoływać cyklicznie w zadaniu sieciowym).
 */
void aws_mqtt_loop();

#endif // AWS_MQTT_H