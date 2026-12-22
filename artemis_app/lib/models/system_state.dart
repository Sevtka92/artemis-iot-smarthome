import '../config/app_constants.dart';
import 'zigbee_relay_slot.dart';

/// Poziom zagrozenia zglaszany przez satelite detekcji gazu palnego MQ-2.
enum GasAlertLevel {
  /// Stezenie gazu w normie ponizej progu ostrzegawczego.
  normal,

  /// Przekroczony pierwszy prog detekcji (stan ostrzegawczy).
  warning,

  /// Przekroczony drugi prog detekcji (aktywny alarm gazowy).
  alarm,
}

/// Stan maszyny bezpieczenstwa strefy wejsciowej nadzorowanej przez Door Node.
enum DoorSecurityState {
  /// Strefa rozbrojona — otwarcie drzwi nie wyzwala alarmu.
  disarmed,

  /// Strefa uzbrojona — otwarcie drzwi rozpoczyna odliczanie na wpisanie kodu PIN.
  armed,

  /// Trwa 10-sekundowe odliczanie czasu na rozbrojenie systemu kodem PIN.
  countdown,

  /// Naruszenie strefy lub utrata zasilania satelity w stanie uzbrojenia.
  alarm,
}

/// Niemutowalna migawka bieżącego stanu calego systemu domowego odbierana z tematu artemis/state.
class SystemState {
  /// Tworzy pelny obiekt stanu systemu IoT.
  const SystemState({
    required this.temperatureCelsius,
    required this.humidityPercent,
    required this.hostNodeOnline,
    required this.gasNodeOnline,
    required this.doorNodeOnline,
    required this.zigbeeNodeOnline,
    required this.gasAlertLevel,
    required this.doorSecurityState,
    required this.zigbeeRelaySlots,
    required this.commandErrorMessage,
    required this.lastUpdatedAt,
    required this.isBrokerConnected,
  });

  /// Zwraca bezpieczny stan poczatkowy przed odebraniem pierwszej ramki z brokera AWS IoT Core.
  factory SystemState.initial() {
    return const SystemState(
      temperatureCelsius: null,
      humidityPercent: null,
      hostNodeOnline: false,
      gasNodeOnline: false,
      doorNodeOnline: false,
      zigbeeNodeOnline: false,
      gasAlertLevel: GasAlertLevel.normal,
      doorSecurityState: DoorSecurityState.disarmed,
      zigbeeRelaySlots: <ZigbeeRelaySlot>[],
      commandErrorMessage: null,
      lastUpdatedAt: null,
      isBrokerConnected: false,
    );
  }

  /// Dekoduje zrzut stanu JSON opublikowany przez jednostke centralna Host Node.
  factory SystemState.fromJson(
    Map<String, dynamic> jsonMap, {
    required bool isBrokerConnected,
  }) {
    final Object? rawTemperature = jsonMap[ProtocolConstants.jsonKeyTemperature];
    final Object? rawHumidity = jsonMap[ProtocolConstants.jsonKeyHumidity];
    final Object? rawOnlineObject = jsonMap[ProtocolConstants.jsonKeyOnlineMap];
    final Object? rawGasLevel = jsonMap[ProtocolConstants.jsonKeyGasLevel];
    final Object? rawDoorState = jsonMap[ProtocolConstants.jsonKeyDoorState];
    final Object? rawZigbeeArray = jsonMap[ProtocolConstants.jsonKeyZigbeeList];
    final Object? rawCommandError = jsonMap[ProtocolConstants.jsonKeyCommandError];

    bool parsedGasOnline = false;
    bool parsedDoorOnline = false;
    bool parsedZigbeeOnline = false;

    if (rawOnlineObject is Map<String, dynamic>) {
      parsedGasOnline = rawOnlineObject[ProtocolConstants.jsonKeyGasOnline] == true;
      parsedDoorOnline = rawOnlineObject[ProtocolConstants.jsonKeyDoorOnline] == true;
      parsedZigbeeOnline = rawOnlineObject[ProtocolConstants.jsonKeyZigbeeOnline] == true;
    }

    final List<ZigbeeRelaySlot> parsedSlots = <ZigbeeRelaySlot>[];
    if (rawZigbeeArray is List<dynamic>) {
      // Iteracja po tablicy aktywnych urzadzen Zigbee zwroconej przez Host Node
      for (final Object? rawSlotItem in rawZigbeeArray) {
        if (rawSlotItem is Map<String, dynamic>) {
          parsedSlots.add(ZigbeeRelaySlot.fromJson(rawSlotItem));
        }
      }
    }

    return SystemState(
      temperatureCelsius: rawTemperature is num ? rawTemperature.toDouble() : null,
      humidityPercent: rawHumidity is num ? rawHumidity.toDouble() : null,
      hostNodeOnline: true,
      gasNodeOnline: parsedGasOnline,
      doorNodeOnline: parsedDoorOnline,
      zigbeeNodeOnline: parsedZigbeeOnline,
      gasAlertLevel: _parseGasAlertLevel(rawGasLevel is int ? rawGasLevel : 0),
      doorSecurityState: _parseDoorSecurityState(rawDoorState is String ? rawDoorState : ''),
      zigbeeRelaySlots: List<ZigbeeRelaySlot>.unmodifiable(parsedSlots),
      commandErrorMessage: rawCommandError is String && rawCommandError.isNotEmpty
          ? rawCommandError
          : null,
      lastUpdatedAt: DateTime.now(),
      isBrokerConnected: isBrokerConnected,
    );
  }

  /// Temperatura powietrza zmierzona przez czujnik SHT40 w stopniach Celsjusza.
  final double? temperatureCelsius;

  /// Wilgotnosc wzgledna powietrza zmierzona przez czujnik SHT40 w procentach.
  final double? humidityPercent;

  /// Status lacznosci chmurowej jednostki centralnej Host Node (ESP32-S3).
  final bool hostNodeOnline;

  /// Status lacznosci radiowej ESP-NOW satelity detekcji gazu.
  final bool gasNodeOnline;

  /// Status lacznosci radiowej ESP-NOW satelity kontroli dostepu drzwi.
  final bool doorNodeOnline;

  /// Status lacznosci radiowej ESP-NOW koordynatora sieci Zigbee 3.0.
  final bool zigbeeNodeOnline;

  /// Aktualny poziom alarmowy czujnika gazu MQ-2.
  final GasAlertLevel gasAlertLevel;

  /// Aktualny stan maszyny bezpieczenstwa strefy wejsciowej.
  final DoorSecurityState doorSecurityState;

  /// Niemutowalna lista aktywnych urzadzen wykonawczych Zigbee (0..9).
  final List<ZigbeeRelaySlot> zigbeeRelaySlots;

  /// Opcjonalny kod bledu wykonania ostatniego rozkazu (np. ZIGBEE_TIMEOUT).
  final String? commandErrorMessage;

  /// Lokalny znacznik czasu odebrania ostatniej aktualizacji stanu.
  final DateTime? lastUpdatedAt;

  /// Informacja o aktywnym polaczeniu WebSocket z brokerem AWS IoT Core.
  final bool isBrokerConnected;

  /// Tworzy zaktualizowana kopie stanu z zachowaniem pozostalych pol.
  SystemState copyWith({
    bool? isBrokerConnected,
    bool? hostNodeOnline,
    List<ZigbeeRelaySlot>? zigbeeRelaySlots,
  }) {
    return SystemState(
      temperatureCelsius: temperatureCelsius,
      humidityPercent: humidityPercent,
      hostNodeOnline: hostNodeOnline ?? this.hostNodeOnline,
      gasNodeOnline: gasNodeOnline,
      doorNodeOnline: doorNodeOnline,
      zigbeeNodeOnline: zigbeeNodeOnline,
      gasAlertLevel: gasAlertLevel,
      doorSecurityState: doorSecurityState,
      zigbeeRelaySlots: zigbeeRelaySlots ?? this.zigbeeRelaySlots,
      commandErrorMessage: commandErrorMessage,
      lastUpdatedAt: lastUpdatedAt,
      isBrokerConnected: isBrokerConnected ?? this.isBrokerConnected,
    );
  }

  /// Przestawia wszystkie wezly w stan OFFLINE przy zachowaniu znacznika ostatniej ramki.
  SystemState markAllNodesOffline() {
    return SystemState(
      temperatureCelsius: null,
      humidityPercent: null,
      hostNodeOnline: false,
      gasNodeOnline: false,
      doorNodeOnline: false,
      zigbeeNodeOnline: false,
      gasAlertLevel: GasAlertLevel.normal,
      doorSecurityState: DoorSecurityState.disarmed,
      zigbeeRelaySlots: const <ZigbeeRelaySlot>[],
      commandErrorMessage: null,
      lastUpdatedAt: lastUpdatedAt,
      isBrokerConnected: isBrokerConnected,
    );
  }

  /// Mapuje numeryczny kod poziomu gazu z protokolu ESP-NOW na typ wyliczeniowy [GasAlertLevel].
  static GasAlertLevel _parseGasAlertLevel(int rawLevel) {
    if (rawLevel >= ProtocolConstants.gasLevelAlarm) {
      return GasAlertLevel.alarm;
    }
    if (rawLevel == ProtocolConstants.gasLevelWarning) {
      return GasAlertLevel.warning;
    }
    return GasAlertLevel.normal;
  }

  /// Mapuje etykiete tekstowa stanu drzwi na typ wyliczeniowy [DoorSecurityState].
  static DoorSecurityState _parseDoorSecurityState(String rawState) {
    switch (rawState) {
      case ProtocolConstants.doorStateArmed:
        return DoorSecurityState.armed;
      case ProtocolConstants.doorStateCountdown:
        return DoorSecurityState.countdown;
      case ProtocolConstants.doorStateAlarm:
        return DoorSecurityState.alarm;
      default:
        return DoorSecurityState.disarmed;
    }
  }
}