/**
 * @file ui_tft.cpp
 * @brief Sterownik interfejsu graficznego wyświetlacza ST7789 (240x240 px, RGB565)
 *        z selektywnym przerysowywaniem zmienionych stref ekranu (dirty-rectangle rendering).
 */

#include "ui_tft.h"
#include "host_state.h"
#include <TFT_eSPI.h>

static const uint16_t COLOR_BACKGROUND            = TFT_BLACK;  ///< Kolor tła interfejsu
static const uint16_t COLOR_BORDER                = 0x39E7;     ///< Ciemnoszary obrys ramek (#383C38)
static const uint16_t COLOR_MUTED                 = 0x7BEF;     ///< Szary tekst dla stanów nieaktywnych
static const uint16_t COLOR_OK                    = TFT_GREEN;  ///< Zielony wskaźnik stanu prawidłowego / ON
static const uint16_t COLOR_WARNING               = TFT_YELLOW; ///< Żółty wskaźnik ostrzeżenia
static const uint16_t COLOR_ALARM                 = TFT_RED;    ///< Czerwony wskaźnik alarmu krytycznego / OFF
static const uint16_t COLOR_INFO                  = TFT_CYAN;   ///< Cyjan dla aktywnej komunikacji AWS / parowania

static const uint8_t  DISPLAY_ROTATION_180        = 2U;         ///< Orientacja ekranu obrócona o 180 stopni
static const int16_t  DISPLAY_WIDTH_PX            = 240;        ///< Szerokość fizyczna matrycy ST7789 w pikselach
static const int16_t  HEADER_SECTION_HEIGHT_PX    = 44;         ///< Wysokość górnej sekcji nagłówkowej (px)
static const int16_t  LEFT_HEADER_WIDTH_PX        = 112;        ///< Szerokość lewej sekcji statusów i czujnika SHT40 (px)
static const int16_t  RIGHT_HEADER_X_PX           = 114;        ///< Pozycja pozioma prawej sekcji listy satelitów (px)
static const int16_t  RIGHT_HEADER_WIDTH_PX       = 126;        ///< Szerokość prawej sekcji listy satelitów (px)
static const uint8_t  SATELLITE_LIST_COUNT        = 3U;         ///< Liczba węzłów satelitarnych wyświetlanych w nagłówku

static const int16_t  BANNER_MARGIN_X_PX          = 4;          ///< Lewy margines poziomych ramek banerów (px)
static const int16_t  BANNER_WIDTH_PX             = 232;        ///< Szerokość poziomych ramek banerów (px)
static const int16_t  BANNER_HEIGHT_PX            = 22;         ///< Wysokość poziomych ramek banerów (px)
static const int16_t  PRIMARY_BANNER_Y_PX         = 46;         ///< Pozycja pionowa górnego banera zagrożeń (px)
static const int16_t  SECONDARY_BANNER_Y_PX       = 72;         ///< Pozycja pionowa dolnego banera komunikatów Zigbee (px)
static const int16_t  ADC_VALUE_CURSOR_X_PX       = 158;        ///< Pozycja pozioma odczytu ADC wewnątrz górnego banera (px)

static const int16_t  ZIGBEE_GRID_TOP_Y_PX        = 98;         ///< Pozycja pionowa siatki 10 slotów Zigbee (px)
static const uint8_t  ZIGBEE_GRID_ROWS_PER_COLUMN = 5U;         ///< Liczba wierszy slotów w pojedynczej kolumnie siatki
static const int16_t  ZIGBEE_LEFT_COLUMN_X_PX     = 4;          ///< Pozycja pozioma lewej kolumny slotów (0..4)
static const int16_t  ZIGBEE_RIGHT_COLUMN_X_PX    = 122;        ///< Pozycja pozioma prawej kolumny slotów (5..9)
static const int16_t  ZIGBEE_CELL_WIDTH_PX        = 114;        ///< Szerokość pojedynczej komórki slotu Zigbee (px)
static const int16_t  ZIGBEE_CELL_HEIGHT_PX       = 24;         ///< Wysokość pojedynczej komórki slotu Zigbee (px)
static const int16_t  ZIGBEE_CELL_STEP_Y_PX       = 28;         ///< Odstęp pionowy między kolejnymi wierszami slotów (px)

static const float    TEMPERATURE_DELTA_MIN_C     = 0.1f;       ///< Minimalna zmiana temperatury wyzwalająca przerysowanie (°C)
static const float    HUMIDITY_DELTA_MIN_PERCENT  = 1.0f;       ///< Minimalna zmiana wilgotności wyzwalająca przerysowanie (% RH)

static TFT_eSPI    display;                                     ///< Instancja sterownika magistrali SPI wyświetlacza
static HostState_t previous_snapshot;                           ///< Migawka stanu z poprzedniej klatki do detekcji zmian
static bool        is_first_frame = true;                       ///< Flaga wymuszająca pełne przerysowanie pierwszej klatki

/**
 * @brief Rysuje wektorową ikonę kłódki ilustrującą stan uzbrojenia strefy drzwi.
 */
static void draw_padlock_icon(int16_t origin_x, int16_t origin_y, bool is_locked, uint16_t icon_color) {
    display.fillRect(origin_x, origin_y, 11, 13, COLOR_BACKGROUND);
    if (is_locked) {
        display.drawRoundRect(origin_x + 2, origin_y, 7, 6, 3, icon_color);
    } else {
        display.drawRoundRect(origin_x + 4, origin_y, 7, 5, 3, icon_color);
        display.fillRect(origin_x + 4, origin_y + 3, 2, 2, COLOR_BACKGROUND);
    }
    display.fillRoundRect(origin_x + 1, origin_y + 5, 9, 7, 1, icon_color);
}

/**
 * @brief Rysuje wektorową ikonę termometru (biała fiolka z czerwonym słupkiem) dla odczytu SHT40.
 */
static void draw_thermometer_icon(int16_t origin_x, int16_t origin_y, bool sensor_active) {
    uint16_t glass_color   = sensor_active ? TFT_WHITE   : COLOR_MUTED;
    uint16_t mercury_color = sensor_active ? COLOR_ALARM : COLOR_MUTED;

    display.fillRect(origin_x, origin_y, 9, 12, COLOR_BACKGROUND);
    display.drawRoundRect(origin_x + 3, origin_y, 3, 7, 1, glass_color);
    display.fillCircle(origin_x + 4, origin_y + 8, 3, glass_color);
    display.fillCircle(origin_x + 4, origin_y + 8, 2, mercury_color);
    display.drawFastVLine(origin_x + 4, origin_y + 2, 5, mercury_color);
}

/**
 * @brief Rysuje wektorową ikonę kropli wody dla odczytu wilgotności względnej SHT40.
 */
static void draw_droplet_icon(int16_t origin_x, int16_t origin_y, uint16_t icon_color) {
    display.fillRect(origin_x, origin_y, 8, 11, COLOR_BACKGROUND);
    display.fillTriangle(origin_x + 4, origin_y, origin_x + 1, origin_y + 6, origin_x + 7, origin_y + 6, icon_color);
    display.fillCircle(origin_x + 4, origin_y + 7, 3, icon_color);
}

/**
 * @brief Rysuje lewą górną sekcję ekranu: status WIFI/AWS/drzwi oraz temperaturę i wilgotność.
 */
static void draw_left_header(const HostState_t &state) {
    display.fillRect(0, 0, LEFT_HEADER_WIDTH_PX, HEADER_SECTION_HEIGHT_PX, COLOR_BACKGROUND);
    display.setTextSize(1);

    display.setTextColor(state.wifi_connected ? COLOR_OK : COLOR_ALARM, COLOR_BACKGROUND);
    display.setCursor(2, 4);
    display.print("WIFI");

    display.setTextColor(state.mqtt_connected ? COLOR_INFO : COLOR_MUTED, COLOR_BACKGROUND);
    display.setCursor(32, 4);
    display.print("AWS");

    bool     is_locked  = (state.door_state != DOOR_DISARMED);
    uint16_t door_color = (state.door_state == DOOR_ALARM)     ? COLOR_ALARM   :
                          (state.door_state == DOOR_COUNTDOWN) ? COLOR_WARNING :
                          (state.door_state == DOOR_ARMED)     ? COLOR_INFO    : COLOR_MUTED;
    draw_padlock_icon(56, 2, is_locked, door_color);
    display.setTextColor(door_color, COLOR_BACKGROUND);
    display.setCursor(70, 4);
    display.print(state.door_state == DOOR_ALARM ? "ALR" :
                 (state.door_state == DOOR_COUNTDOWN ? "PIN" : (is_locked ? "UZB" : "ROZ")));

    draw_thermometer_icon(3, 16, state.sht40_sensor_ok);
    draw_droplet_icon(3, 30, state.sht40_sensor_ok ? COLOR_INFO : COLOR_MUTED);

    char temperature_text[16];
    char humidity_text[16];
    if (state.sht40_sensor_ok) {
        snprintf(temperature_text, sizeof(temperature_text), "%.1f C", state.temperature_celsius);
        snprintf(humidity_text, sizeof(humidity_text), "%.0f %%", state.humidity_percent);
    } else {
        snprintf(temperature_text, sizeof(temperature_text), "--.- C");
        snprintf(humidity_text, sizeof(humidity_text), "-- %%");
    }

    display.setTextColor(TFT_WHITE, COLOR_BACKGROUND);
    display.setCursor(16, 18);
    display.print(temperature_text);
    display.setCursor(16, 32);
    display.print(humidity_text);
}

/**
 * @brief Rysuje prawą górną sekcję ekranu: pionową listę 3 satelitów z wyrównanym RSSI (dBm) i statusem ON/OFF.
 */
static void draw_right_satellites(const HostState_t &state) {
    display.fillRect(RIGHT_HEADER_X_PX, 0, RIGHT_HEADER_WIDTH_PX, HEADER_SECTION_HEIGHT_PX, COLOR_BACKGROUND);
    display.setTextSize(1);

    const char   *satellite_names[SATELLITE_LIST_COUNT]  = {"GAZ", "DRZWI", "ZIGBEE"};
    const bool    satellite_online[SATELLITE_LIST_COUNT] = {state.gas_online, state.door_online, state.zigbee_online};
    const int8_t  satellite_rssi[SATELLITE_LIST_COUNT]   = {state.gas_rssi_dbm, state.door_rssi_dbm, state.zigbee_rssi_dbm};
    const int16_t row_y_positions[SATELLITE_LIST_COUNT]  = {4, 18, 32};

    for (uint8_t row_index = 0; row_index < SATELLITE_LIST_COUNT; row_index++) {
        display.setTextColor(TFT_WHITE, COLOR_BACKGROUND);
        display.setCursor(RIGHT_HEADER_X_PX, row_y_positions[row_index]);
        display.print(satellite_names[row_index]);

        // Format "%4d dBm" wyrównuje cyfry jedności i dziesiątek w stałej kolumnie
        char rssi_text[12];
        if (satellite_online[row_index] && satellite_rssi[row_index] != 0) {
            snprintf(rssi_text, sizeof(rssi_text), "%4d dBm", (int)satellite_rssi[row_index]);
        } else {
            snprintf(rssi_text, sizeof(rssi_text), " --- dBm");
        }
        display.setTextColor(satellite_online[row_index] ? COLOR_INFO : COLOR_MUTED, COLOR_BACKGROUND);
        display.setCursor(154, row_y_positions[row_index]);
        display.print(rssi_text);

        display.setTextColor(satellite_online[row_index] ? COLOR_OK : COLOR_ALARM, COLOR_BACKGROUND);
        display.setCursor(216, row_y_positions[row_index]);
        display.print(satellite_online[row_index] ? "ON" : "OFF");
    }
}

/**
 * @brief Rysuje główny baner zagrożeń (Gaz / Wygrzewanie MQ-2 / Alarm drzwi).
 */
static void draw_primary_banner(const HostState_t &state) {
    uint16_t    background_color = COLOR_BACKGROUND;
    uint16_t    foreground_color = COLOR_OK;
    const char *status_label     = "GAZ: OK";
    bool        show_adc_value   = false;

    if (state.gas_level == GAS_ALARM) {
        background_color = COLOR_ALARM;
        foreground_color = TFT_WHITE;
        status_label     = "GAZ POZ. 2";
        show_adc_value   = true;
    } else if (state.door_state == DOOR_ALARM) {
        background_color = COLOR_ALARM;
        foreground_color = TFT_WHITE;
        status_label     = "ALARM DRZWI!";
    } else if (state.gas_level == GAS_WARN) {
        background_color = COLOR_WARNING;
        foreground_color = TFT_BLACK;
        status_label     = "GAZ POZ. 1";
        show_adc_value   = true;
    } else if (state.door_state == DOOR_COUNTDOWN) {
        background_color = COLOR_WARNING;
        foreground_color = TFT_BLACK;
        status_label     = "DRZWI: WPISZ PIN!";
    } else if (state.gas_level == GAS_WARMUP) {
        background_color = COLOR_BACKGROUND;
        foreground_color = COLOR_WARNING;
        status_label     = "NAGRZEW...";
        show_adc_value   = true;
    } else {
        background_color = COLOR_BACKGROUND;
        foreground_color = state.gas_online ? COLOR_OK : COLOR_MUTED;
        status_label     = "GAZ: OK";
        show_adc_value   = true;
    }

    display.fillRect(BANNER_MARGIN_X_PX, PRIMARY_BANNER_Y_PX, BANNER_WIDTH_PX, BANNER_HEIGHT_PX, background_color);
    display.drawRect(BANNER_MARGIN_X_PX, PRIMARY_BANNER_Y_PX, BANNER_WIDTH_PX, BANNER_HEIGHT_PX,
                     (background_color == COLOR_BACKGROUND) ? COLOR_BORDER : background_color);
    display.setTextSize(2);
    display.setTextColor(foreground_color, background_color);
    display.setCursor(BANNER_MARGIN_X_PX + 4, PRIMARY_BANNER_Y_PX + 4);
    display.print(status_label);

    if (show_adc_value) {
        char adc_text[10];
        snprintf(adc_text, sizeof(adc_text), "(%u)", (unsigned)state.gas_raw_adc);
        display.setCursor(ADC_VALUE_CURSOR_X_PX, PRIMARY_BANNER_Y_PX + 4);
        display.print(adc_text);
    }
}

/**
 * @brief Rysuje dolny baner komunikatów Zigbee i diagnostyki systemu.
 */
static void draw_secondary_banner(const HostState_t &state) {
    uint16_t    background_color = COLOR_BACKGROUND;
    uint16_t    foreground_color = COLOR_OK;
    const char *banner_message   = "ZIGBEE GOTOWE";

    if (state.command_error[0] != '\0') {
        background_color = COLOR_ALARM;
        foreground_color = TFT_WHITE;
        banner_message   = state.command_error;
    } else if (state.zigbee_notice[0] != '\0') {
        background_color = COLOR_BACKGROUND;
        foreground_color = COLOR_OK;
        banner_message   = state.zigbee_notice;
    } else if (state.zigbee_pairing_active) {
        background_color = COLOR_BACKGROUND;
        foreground_color = COLOR_INFO;
        banner_message   = "ZB: PAROWANIE...";
    }

    display.fillRect(BANNER_MARGIN_X_PX, SECONDARY_BANNER_Y_PX, BANNER_WIDTH_PX, BANNER_HEIGHT_PX, background_color);
    display.drawRect(BANNER_MARGIN_X_PX, SECONDARY_BANNER_Y_PX, BANNER_WIDTH_PX, BANNER_HEIGHT_PX,
                     (background_color == COLOR_BACKGROUND) ? COLOR_BORDER : background_color);
    display.setTextSize(2);
    display.setTextColor(foreground_color, background_color);
    display.setCursor(BANNER_MARGIN_X_PX + 4, SECONDARY_BANNER_Y_PX + 4);
    display.print(banner_message);
}

/**
 * @brief Rysuje pojedynczą komórkę slotu Zigbee w siatce 2 kolumny x 5 wierszy.
 */
static void draw_zigbee_slot_cell(uint8_t slot_index, const HostZigbeeSlot_t &slot, bool zigbee_online) {
    uint8_t column_index = slot_index / ZIGBEE_GRID_ROWS_PER_COLUMN;
    uint8_t row_index    = slot_index % ZIGBEE_GRID_ROWS_PER_COLUMN;
    int16_t cell_x       = (column_index == 0) ? ZIGBEE_LEFT_COLUMN_X_PX : ZIGBEE_RIGHT_COLUMN_X_PX;
    int16_t cell_y       = ZIGBEE_GRID_TOP_Y_PX + (int16_t)(row_index * ZIGBEE_CELL_STEP_Y_PX);

    display.fillRect(cell_x, cell_y, ZIGBEE_CELL_WIDTH_PX, ZIGBEE_CELL_HEIGHT_PX, COLOR_BACKGROUND);
    display.drawRect(cell_x, cell_y, ZIGBEE_CELL_WIDTH_PX, ZIGBEE_CELL_HEIGHT_PX, COLOR_BORDER);

    if (!slot.is_used) return;

    display.setTextSize(2);
    display.setTextColor(zigbee_online ? TFT_WHITE : COLOR_MUTED, COLOR_BACKGROUND);
    display.setCursor(cell_x + 4, cell_y + 4);
    display.print(slot.name);

    if (!zigbee_online) {
        display.setTextColor(COLOR_MUTED, COLOR_BACKGROUND);
        display.setCursor(cell_x + 84, cell_y + 4);
        display.print("--");
    } else if (slot.is_on) {
        display.setTextColor(COLOR_OK, COLOR_BACKGROUND);
        display.setCursor(cell_x + 84, cell_y + 4);
        display.print("ON");
    } else {
        display.setTextColor(COLOR_ALARM, COLOR_BACKGROUND);
        display.setCursor(cell_x + 74, cell_y + 4);
        display.print("OFF");
    }
}

void ui_tft_init() {
    display.init();
    display.setRotation(DISPLAY_ROTATION_180);
    display.fillScreen(COLOR_BACKGROUND);
    is_first_frame = true;
}

void ui_tft_update() {
    HostState_t current_snapshot;                      ///< Lokalna kopia stanu g_host zwalniająca mutex przed rysowaniem SPI
    if (!host_state_lock()) return;
    current_snapshot = g_host;
    host_state_unlock();

    bool left_header_changed = is_first_frame ||       ///< Flaga zmiany danych w lewej górnej sekcji (WIFI/AWS/drzwi/SHT40)
                               current_snapshot.wifi_connected  != previous_snapshot.wifi_connected  ||
                               current_snapshot.mqtt_connected  != previous_snapshot.mqtt_connected  ||
                               current_snapshot.door_state      != previous_snapshot.door_state      ||
                               current_snapshot.sht40_sensor_ok != previous_snapshot.sht40_sensor_ok ||
                               fabsf(current_snapshot.temperature_celsius - previous_snapshot.temperature_celsius) >= TEMPERATURE_DELTA_MIN_C ||
                               fabsf(current_snapshot.humidity_percent - previous_snapshot.humidity_percent) >= HUMIDITY_DELTA_MIN_PERCENT;

    bool right_satellites_changed = is_first_frame ||  ///< Flaga zmiany statusu ONLINE lub RSSI w prawej górnej sekcji
                                    current_snapshot.gas_online      != previous_snapshot.gas_online      ||
                                    current_snapshot.door_online     != previous_snapshot.door_online     ||
                                    current_snapshot.zigbee_online   != previous_snapshot.zigbee_online   ||
                                    current_snapshot.gas_rssi_dbm    != previous_snapshot.gas_rssi_dbm    ||
                                    current_snapshot.door_rssi_dbm   != previous_snapshot.door_rssi_dbm   ||
                                    current_snapshot.zigbee_rssi_dbm != previous_snapshot.zigbee_rssi_dbm;

    bool primary_banner_changed = is_first_frame ||    ///< Flaga zmiany danych w górnym banerze (gaz / alarm drzwi)
                                  current_snapshot.gas_level   != previous_snapshot.gas_level   ||
                                  current_snapshot.gas_online  != previous_snapshot.gas_online  ||
                                  current_snapshot.gas_raw_adc != previous_snapshot.gas_raw_adc ||
                                  current_snapshot.door_state  != previous_snapshot.door_state;

    bool secondary_banner_changed = is_first_frame ||  ///< Flaga zmiany komunikatów w dolnym banerze (parowanie / błędy)
                                    current_snapshot.zigbee_pairing_active != previous_snapshot.zigbee_pairing_active ||
                                    strcmp(current_snapshot.zigbee_notice, previous_snapshot.zigbee_notice) != 0 ||
                                    strcmp(current_snapshot.command_error, previous_snapshot.command_error) != 0;

    if (left_header_changed)      draw_left_header(current_snapshot);
    if (right_satellites_changed) draw_right_satellites(current_snapshot);
    if (primary_banner_changed)   draw_primary_banner(current_snapshot);
    if (secondary_banner_changed) draw_secondary_banner(current_snapshot);

    bool zigbee_link_changed = (current_snapshot.zigbee_online != previous_snapshot.zigbee_online); ///< Zmiana statusu łączności z koordynatorem Zigbee
    for (uint8_t slot_index = 0; slot_index < ZIGBEE_MAX_SLOTS; slot_index++) {
        bool slot_cell_changed = is_first_frame || zigbee_link_changed ||
                                 current_snapshot.zigbee_slots[slot_index].is_used != previous_snapshot.zigbee_slots[slot_index].is_used ||
                                 current_snapshot.zigbee_slots[slot_index].is_on   != previous_snapshot.zigbee_slots[slot_index].is_on   ||
                                 strcmp(current_snapshot.zigbee_slots[slot_index].name, previous_snapshot.zigbee_slots[slot_index].name) != 0;
        if (slot_cell_changed) {
            draw_zigbee_slot_cell(slot_index, current_snapshot.zigbee_slots[slot_index], current_snapshot.zigbee_online);
        }
    }

    previous_snapshot = current_snapshot;
    is_first_frame    = false;
}