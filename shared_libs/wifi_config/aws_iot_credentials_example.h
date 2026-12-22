/**
 * @file aws_iot_credentials.h
 * @brief Parametry brokera AWS IoT Core (eu-central-1, port 8883 mTLS), nazwy tematów MQTT
 *        oraz poświadczenia kryptograficzne X.509 dla jednostki centralnej Artemis_Host_1.
 */

#ifndef AWS_IOT_CREDENTIALS_H
#define AWS_IOT_CREDENTIALS_H

#include <stdint.h>

static const char     AWS_IOT_ENDPOINT[]    = "your-iot-endpoint.amazonaws.com"; ///< Adres brokera AWS IoT Core (iot:Data-ATS)
static const uint16_t AWS_IOT_PORT          = 8883U;                                               ///< Port szyfrowanej sesji MQTT over mTLS
static const char     AWS_HOST1_CLIENT_ID[] = "Artemis_Host_1";                                    ///< Identyfikator sesji MQTT zgodny z polityką IAM

static const char     MQTT_TOPIC_STATE[]    = "artemis/state"; ///< Temat publikacji pełnego stanu systemu (QoS 1, Retain = 1)
static const char     MQTT_TOPIC_CMD[]      = "artemis/cmd";   ///< Temat subskrypcji rozkazów sterujących z aplikacji (QoS 1)

/// Certyfikat urzędu certyfikacji Amazon Root CA 1 (RSA-2048).
static const char AWS_ROOT_CA1_PEM[] = R"EOF(
-----BEGIN CERTIFICATE-----

-----END CERTIFICATE-----
)EOF";

/// Certyfikat urządzenia X.509 dla jednostki centralnej Artemis_Host_1 (MAC: 44:B1:76:AE:9E:70).
static const char AWS_HOST1_CERT_PEM[] = R"EOF(
-----BEGIN CERTIFICATE-----

-----END CERTIFICATE-----
)EOF";

/// Klucz prywatny RSA-2048 powiązany z certyfikatem urządzenia Artemis_Host_1.
static const char AWS_HOST1_PRIVATE_KEY_PEM[] = R"EOF(
-----BEGIN RSA PRIVATE KEY-----

-----END RSA PRIVATE KEY-----
)EOF";

#endif // AWS_IOT_CREDENTIALS_H