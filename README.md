# Projekt i implementacja inteligentnego systemu monitorowania i zdalnego sterowania urządzeniami domowymi z wykorzystaniem IoT i aplikacji mobilnej

Inteligentny system klasy IoT (System Artemis) umożliwiający lokalne oraz zdalne monitorowanie parametrów środowiskowych, kontrolę dostępu i sterowanie urządzeniami wykonawczymi w środowisku domowym. Warstwa sprzętowa opiera się na wielowęzłowej architekturze mikrokontrolerów **ESP32-S3** oraz **ESP32-C6** komunikujących się lokalnie przez szyfrowany protokół **ESP-NOW** (AES-128-CCMP) oraz sieć **Zigbee 3.0** (stos ZBOSS). Integrację z aplikacją mobilną Flutter zapewnia bezserwerowa chmura **AWS** (IoT Core, Lambda, DynamoDB, API Gateway, Cognito) oraz powiadomienia **FCM**.

- **Autor:** Seweryn Tkaczyk
- **Uczelnia:** Uniwersytet DSW Ideis, Wydział Studiów Stosowanych we Wrocławiu
- **Promotor:** dr inż. Arkadiusz Bukowiec
- **Rok akademicki:** 2026/2027

---

## Architektura systemu

```text
+-------------------------------------------------------------------------+
|                     Aplikacja mobilna (artemis_app)                     |
|         Zdalny podgląd telemetrii, wykresy, alarmy i sterowanie         |
+------------------------------------+------------------------------------+
                                     | MQTT WSS (SigV4) / REST (JWT) / FCM
+------------------------------------v------------------------------------+
|                      Chmura AWS (eu-central-1)                          |
|      AWS IoT Core (mTLS X.509) · Rules · DynamoDB · Lambda · Cognito    |
+------------------------------------+------------------------------------+
                                     | Wi-Fi STA (MQTT over mTLS, port 8883)
+------------------------------------v------------------------------------+
|                     Host Node (XIAO ESP32-S3 Plus)                      |
|  - Wyświetlacz TFT ST7789 (240x240 HSPI)                                |
|  - Czujnik temperatury i wilgotności Sensirion SHT40 (I2C + CRC-8)      |
|  - Brama lokalna SSOT: ESP-NOW <-> AWS IoT Core (JSON)                  |
+------+-----------------------------+-----------------------------+------+
       | ESP-NOW (AES-128)           | ESP-NOW (AES-128)           | ESP-NOW (AES-128)
+------v--------------+     +--------v------------+     +----------v----------+
|    Zigbee Node      |     |      Door Node      |     |      Gas Node       |
|   (XIAO ESP32-C6)   |     |   (XIAO ESP32-C6)   |     |   (XIAO ESP32-C6)   |
| - Koordynator ZBOSS |     | - Kontaktron        |     | - Czujnik MQ-2      |
| - Do 10 slotów NVS  |     | - Klawiatura I2C    |     | - ADC1 12-bit (8x)  |
| - Arbiter PTA/TDM   |     | - Maszyna stanów    |     | - Histereza 2-prog. |
+------+--------------+     +---------------------+     +---------------------+
       | IEEE 802.15.4 (Zigbee 3.0 / ZCL On/Off 0x0006)
+------v------------------------------------------------------------------+
|                  Urządzenia wykonawcze Zigbee 3.0                       |
+-------------------------------------------------------------------------+
```

Szczegółowy opis architektury, schematy elektryczne, konfiguracja chmury AWS oraz wyniki testów znajdują się w dokumentacji pracy projektowej (PDF).

---

## Organizacja katalogów

- `host_node/` — oprogramowanie bramy głównej (`XIAO ESP32-S3 Plus`, FreeRTOS, mTLS MQTT, TFT ST7789, SHT40) oraz testy jednostkowe Unity (`test/`).
- `zigbee_node/` — koordynator Zigbee 3.0 (`XIAO ESP32-C6`, stos ZBOSS, arbitraż koegzystencji 2,4 GHz, tabela partycji `partitions_zigbee.csv`).
- `door_node/` — węzeł kontroli dostępu (`XIAO ESP32-C6`, kontaktron, klawiatura pojemnościowa I2C).
- `gas_node/` — węzeł detekcji gazu (`XIAO ESP32-C6`, czujnik MQ-2 z dwuprogową histerezą).
- `shared_libs/` — biblioteki współdzielone przez wszystkie węzły (protokół binarny ESP-NOW, warstwa radiowa, sygnalizacja LED/PWM, OTA, szablony konfiguracji).
- `artemis_app/` — aplikacja mobilna Flutter dla systemu Android wraz z testami jednostkowymi i widżetów (`test/`).

---

## Szybki start

### 1. Wymagania
- **Firmware:** VS Code + PlatformIO IDE (lub PlatformIO Core CLI).
- **Aplikacja mobilna:** Flutter SDK (Dart 3, Android API >= 24).

### 2. Konfiguracja poświadczeń
Pliki z kluczami, certyfikatami i hasłami są wykluczone w `.gitignore`. Przed kompilacją należy skopiować przygotowane szablony, usunąć sufiks `_example` / `.example` z ich nazw i uzupełnić własnymi danymi:
- `shared_libs/wifi_config/wifi_mqtt_config_example.h` → `wifi_mqtt_config.h`
- `shared_libs/wifi_config/aws_iot_credentials_example.h` → `aws_iot_credentials.h`
- `artemis_app/lib/config/aws_config.example.dart` → `aws_config.dart`

### 3. Kompilacja i testy

```bash
# Kompilacja i wgranie wybranego węzła ESP32 (analogicznie dla pozostałych)
cd host_node
pio run --target upload

# Testy jednostkowe firmware na docelowym układzie ESP32-S3 (Unity)
pio test -v

# Testy jednostkowe i widżetów aplikacji Flutter
cd ../artemis_app
flutter test -r expanded
```

---

## Licencja

Projekt udostępniany na licencji **MIT** (szczegóły w pliku `LICENSE`).