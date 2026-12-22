import 'package:flutter/material.dart';

/// Zestaw stalych wymiarow i odstepow interfejsu uzytkownika aplikacji Artemis.
class AppDimensions {
  /// Prywatny konstruktor uniemozliwiajacy tworzenie instancji klasy narzedziowej.
  const AppDimensions._();

  /// Zewnetrzny margines zawartosci ekranow wzgledem krawedzi bezpiecznego obszaru.
  static const double screenPadding = 12.0;

  /// Wewnetrzny odstep zawartosci pojedynczej karty strefy systemowej.
  static const double cardPadding = 12.0;

  /// Odstep pionowy oraz poziomy pomiedzy sasiadujacymi kartami na pulpicie.
  static const double gridSpacing = 10.0;

  /// Zaokraglenie naroznikow kart, przyciskow oraz kontenerow diagnostycznych.
  static const double cardBorderRadius = 12.0;

  /// Grubosc obramowania kart i elementow statusowych.
  static const double cardBorderWidth = 1.0;

  /// Standardowy rozmiar ikon statusowych w naglowkach kart.
  static const double statusIconSize = 22.0;

  /// Srednica diody wskaznika polaczenia sieciowego węzla satelitarnego.
  static const double onlineIndicatorDiameter = 10.0;

  /// Minimalna wysokosc ekranu (dp), ponizej ktorej pulpit wlacza awaryjne przewijanie.
  static const double compactScreenHeightThreshold = 640.0;

  /// Dolna granica wspolczynnika skalowania czcionek systemowych dla zachowania ukladu.
  static const double minimumTextScaleFactor = 0.85;

  /// Gorna granica wspolczynnika skalowania czcionek systemowych zapobiegajaca przepelnieniu.
  static const double maximumTextScaleFactor = 1.15;
}

/// Paleta barw semantycznych oraz powierzchni interfejsu uzytkownika Material 3.
class AppColors {
  /// Prywatny konstruktor uniemozliwiajacy tworzenie instancji klasy narzedziowej.
  const AppColors._();

  /// Glowny kolor akcentu aplikacji (ciemny granat techniczny).
  static const Color primaryBrand = Color(0xFF1B365D);

  /// Kolor tla calego obszaru roboczego ekranow.
  static const Color scaffoldBackground = Color(0xFFF4F6F9);

  /// Kolor tla pojedynczej karty strefy lub wpisu listy.
  static const Color cardSurface = Color(0xFFFFFFFF);

  /// Kolor obramowania kart w stanie normalnym.
  static const Color cardBorderSubtle = Color(0xFFCBD5E1);

  /// Kolor sygnalizujacy poprawna prace lub stan rozbrojony (zielony).
  static const Color statusNormal = Color(0xFF15803D);

  /// Kolor sygnalizujacy stan ostrzegawczy lub odliczanie na rozbrojenie (bursztynowy).
  static const Color statusWarning = Color(0xFFB45309);

  /// Kolor sygnalizujacy aktywny alarm krytyczny gazu lub wlamania (czerwony).
  static const Color statusCritical = Color(0xFFB91C1C);

  /// Kolor sygnalizujacy brak lacznosci z wezlem satelitarnym (szary).
  static const Color statusOffline = Color(0xFF64748B);

  /// Kolor glownego tekstu oraz wartosci liczbowych.
  static const Color textPrimary = Color(0xFF0F172A);

  /// Kolor etykiet pomocniczych i znacznikow czasu.
  static const Color textSecondary = Color(0xFF475569);

  /// Kolor tla terminala diagnostycznego w zakladce Konsola MQTT.
  static const Color consoleBackground = Color(0xFF0F172A);

  /// Kolor tekstu ramek przychodzacych z brokera AWS IoT Core (RX).
  static const Color consoleIncomingText = Color(0xFF4ADE80);

  /// Kolor tekstu komend wysylanych z aplikacji mobilnej (TX).
  static const Color consoleOutgoingText = Color(0xFF38BDF8);
}

/// Stale protokolu wymiany danych JSON oraz ograniczenia buforow aplikacji.
class ProtocolConstants {
  /// Prywatny konstruktor uniemozliwiajacy tworzenie instancji klasy narzedziowej.
  const ProtocolConstants._();

  /// Kod poziomu gazu oznaczajacy brak zagrozenia (GAS_OK).
  static const int gasLevelNormal = 0;

  /// Kod poziomu gazu oznaczajacy przekroczenie pierwszego progu (GAS_WARN).
  static const int gasLevelWarning = 1;

  /// Kod poziomu gazu oznaczajacy krytyczne stezenie gazu (GAS_ALARM).
  static const int gasLevelAlarm = 2;

  /// Etykieta tekstowa stanu rozbrojonego strefy wejsciowej.
  static const String doorStateDisarmed = 'DISARMED';

  /// Etykieta tekstowa stanu uzbrojonego strefy wejsciowej.
  static const String doorStateArmed = 'ARMED';

  /// Etykieta tekstowa odliczania 10 sekund na wpisanie kodu PIN.
  static const String doorStateCountdown = 'COUNTDOWN';

  /// Etykieta tekstowa aktywnego alarmu wlamaniowego.
  static const String doorStateAlarm = 'ALARM';

  /// Maksymalna liczba slotow urzadzen wykonawczych Zigbee obslugiwana przez koordynator.
  static const int zigbeeMaxSlots = 10;

  /// Maksymalna liczba transakcji MQTT przechowywana w buforze podgladu na zywo.
  static const int maxTransactionHistoryEntries = 100;

  /// Klucz JSON pola temperatury powietrza z czujnika SHT40.
  static const String jsonKeyTemperature = 'temp_c';

  /// Klucz JSON pola wilgotnosci wzglednej powietrza z czujnika SHT40.
  static const String jsonKeyHumidity = 'hum_rh';

  /// Klucz JSON obiektu statusow lacznosci satelitow ESP-NOW.
  static const String jsonKeyOnlineMap = 'online';

  /// Klucz JSON pola statusu lacznosci satelity gazu.
  static const String jsonKeyGasOnline = 'gas';

  /// Klucz JSON pola statusu lacznosci satelity drzwi.
  static const String jsonKeyDoorOnline = 'door';

  /// Klucz JSON pola statusu lacznosci koordynatora Zigbee.
  static const String jsonKeyZigbeeOnline = 'zigbee';

  /// Klucz JSON pola poziomu alarmowego detektora gazu MQ-2.
  static const String jsonKeyGasLevel = 'gas_level';

  /// Klucz JSON pola stanu maszyny bezpieczenstwa strefy drzwiowej.
  static const String jsonKeyDoorState = 'door_state';

  /// Klucz JSON tablicy aktywnych przelacznikow Zigbee.
  static const String jsonKeyZigbeeList = 'zigbee';

  /// Klucz JSON pola komunikatu bledu wykonania ostatniej komendy.
  static const String jsonKeyCommandError = 'cmd_error';

  /// Klucz JSON identyfikatora slotu urzadzenia Zigbee.
  static const String jsonKeySlotIdentifier = 'id';

  /// Klucz JSON nazwy urzadzenia Zigbee.
  static const String jsonKeySlotName = 'name';

  /// Klucz JSON stanu zalaczenia przelacznika Zigbee.
  static const String jsonKeySlotPowerState = 'on';

  /// Klucz JSON nazwy rozkazu sterujacego wysylanego na temat artemis/cmd.
  static const String jsonKeyCommandName = 'cmd';

  /// Wartosc pola cmd wymuszajaca natychmiastowy zrzut stanu z Host Node.
  static const String commandSnapshot = 'snapshot';

  /// Wartosc pola cmd przelaczajaca wskazany slot urzadzenia Zigbee.
  static const String commandZigbeeSet = 'zb_set';

  /// Parametr zapytania REST API dla wykresu dobowego (24 godziny).
  static const String telemetryRangeDay = '24h';

  /// Parametr zapytania REST API dla wykresu tygodniowego (7 dni).
  static const String telemetryRangeWeek = '7d';

  /// Parametr zapytania REST API dla wykresu miesiecznego (30 dni).
  static const String telemetryRangeMonth = '30d';
}