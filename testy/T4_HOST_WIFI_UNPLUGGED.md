 *  Executing task in folder host_node: C:\Users\Seweryn\.platformio\penv\Scripts\platformio.exe device monitor --environment seeed_xiao_esp32_s3_plus --port COM3 

--- forcing DTR inactive
--- forcing RTS inactive
--- Terminal on COM3 | 115200 8-N-1
--- Available filters and text transformations: debug, default, direct, esp32_exception_decoder, hexlify, log2file, nocontrol, printable, send_on_enter, time
--- More details at https://bit.ly/pio-monitor-filters
--- Quit: Ctrl+C | Menu: Ctrl+T | Help: Ctrl+T followed by Ctrl+H
[938728 ms] [MQTT] PUB artemis/state (174 B, id=8926)
[940730 ms] [MQTT] PUB artemis/state (174 B, id=39090)
[940781 ms] [MQTT] PUB artemis/state (174 B, id=33316)
[940833 ms] [MQTT] PUB artemis/state (174 B, id=38556)
[940884 ms] [MQTT] PUB artemis/state (174 B, id=22141)
[940985 ms] [MQTT] PUB artemis/state (174 B, id=43149)
[941086 ms] [MQTT] PUB artemis/state (174 B, id=23515)
[941187 ms] [MQTT] PUB artemis/state (174 B, id=47194)
[941289 ms] [MQTT] PUB artemis/state (173 B, id=27021)
E (955918) esp-tls-mbedtls: read error :-0x004C
E (955918) transport_base: esp_tls_conn_read error, errno=Software caused connection abort
E (955919) mqtt_client: esp_mqtt_handle_transport_read_error: transport_read() error: errno=113
E (955928) mqtt_client: mqtt_process_receive: mqtt_message_receive() returned -2
[955938 ms] [MQTT] Rozlaczono z AWS IoT Core
[958223 ms] [GAS] Poziom: 0 -> 1 (ADC=868)
[958423 ms] [GAS] Poziom: 1 -> 2 (ADC=1242)
[959444 ms] [GAS] Poziom: 2 -> 1 (ADC=764)
[959845 ms] [GAS] Poziom: 1 -> 0 (ADC=501)
[963425 ms] [DOOR] Stan: ARMED -> COUNTDOWN
[966385 ms] [DOOR] Stan: COUNTDOWN -> DISARMED
[968985 ms] [DOOR] Stan: DISARMED -> ARMED
[970005 ms] [DOOR] Stan: ARMED -> COUNTDOWN
[975937 ms] [WIFI] Ponawianie polaczenia z AP...
[980005 ms] [DOOR] Stan: COUNTDOWN -> ALARM
[982386 ms] [DOOR] Door Node online: lokalne wyciszenie syreny na Hoscie
[985907 ms] [DOOR] Stan: ALARM -> DISARMED
[995938 ms] [WIFI] Ponawianie polaczenia z AP...
[1015939 ms] [WIFI] Ponawianie polaczenia z AP...
[1035939 ms] [WIFI] Ponawianie polaczenia z AP...
[1038467 ms] [MQTT] Polaczono z AWS IoT Core (mTLS)
[1038493 ms] [MQTT] PUB artemis/state (176 B, id=50651)
[1044944 ms] [MQTT] PUB artemis/state (176 B, id=45495)
[1045446 ms] [MQTT] PUB artemis/state (176 B, id=38786)
[1046267 ms] [MQTT->ZB] Wysylka slot 0 -> OFF
[1047770 ms] [MQTT->ZB] Ponowienie slot 0 -> OFF
[1047812 ms] [MQTT->ZB] Wysylka slot 0 -> ON
[1049007 ms] [MQTT->ZB] Wysylka slot 0 -> OFF
[1050512 ms] [MQTT->ZB] Ponowienie slot 0 -> OFF