 *  Executing task in folder host_node: C:\Users\Seweryn\.platformio\penv\Scripts\platformio.exe device monitor --environment seeed_xiao_esp32_s3_plus --port COM3 

--- forcing DTR inactive
--- forcing RTS inactive
--- Terminal on COM3 | 115200 8-N-1
--- Available filters and text transformations: debug, default, direct, esp32_exception_decoder, hexlify, log2file, nocontrol, printable, send_on_enter, time
--- More details at https://bit.ly/pio-monitor-filters
--- Quit: Ctrl+C | Menu: Ctrl+T | Help: Ctrl+T followed by Ctrl+H
[9127 ms] [DOOR] Stan: DISARMED -> ARMED
[15547 ms] [DOOR] Stan: ARMED -> COUNTDOWN
[18193 ms] [MQTT] Polaczono z AWS IoT Core (mTLS)
[18214 ms] [MQTT] PUB artemis/state (146 B, id=60494)
[25538 ms] [DOOR] Stan: COUNTDOWN -> ALARM
[25566 ms] [MQTT] PUB artemis/state (142 B, id=15466)
[29619 ms] [DOOR] Stan: ALARM -> DISARMED
[29668 ms] [MQTT] PUB artemis/state (145 B, id=8197)
[34040 ms] [DOOR] Stan: DISARMED -> ARMED
[34071 ms] [MQTT] PUB artemis/state (142 B, id=58639)
[42700 ms] [DOOR] Stan: ARMED -> COUNTDOWN
[42723 ms] [MQTT] PUB artemis/state (146 B, id=46799)
[52700 ms] [DOOR] Stan: COUNTDOWN -> ALARM
[52725 ms] [MQTT] PUB artemis/state (142 B, id=52058)
[56421 ms] [DOOR] Stan: ALARM -> DISARMED
[56427 ms] [MQTT] PUB artemis/state (145 B, id=281)
[61782 ms] [DOOR] Stan: DISARMED -> ARMED
[61829 ms] [MQTT] PUB artemis/state (142 B, id=52010)
[63062 ms] [DOOR] Stan: ARMED -> COUNTDOWN
[63081 ms] [MQTT] PUB artemis/state (146 B, id=3868)
[73062 ms] [DOOR] Stan: COUNTDOWN -> ALARM
[73083 ms] [MQTT] PUB artemis/state (142 B, id=22169)
[77503 ms] [DOOR] Stan: ALARM -> DISARMED
[77535 ms] [MQTT] PUB artemis/state (145 B, id=32795)


Czas reakcji (stoper) MQTT 1,2,3: poniżej 0,5s