import '../config/app_constants.dart';

/// Poziom istotnosci incydentu bezpieczenstwa w rejestrze historycznym.
enum AlarmSeverity {
  /// Zdarzenie ostrzegawcze (np. pierwszy prog gazu MQ-2).
  warning,

  /// Zdarzenie krytyczne wymagajace natychmiastowej reakcji (alarm gazu lub wlamania).
  critical,
}

/// Pojedynczy wpis incydentu bezpieczenstwa pobrany z endpointu GET /events.
class AlarmEvent {
  /// Tworzy instancje historycznego zdarzenia alarmowego.
  const AlarmEvent({
    required this.timestamp,
    required this.sourceZone,
    required this.title,
    required this.description,
    required this.severity,
  });

  /// Dekoduje rekord incydentu z tabeli DynamoDB artemis_events.
  factory AlarmEvent.fromJson(Map<String, dynamic> jsonMap) {
    final Object? rawTimestamp = jsonMap['ts'];
    final Object? rawGasLevel = jsonMap[ProtocolConstants.jsonKeyGasLevel];
    final Object? rawDoorState = jsonMap[ProtocolConstants.jsonKeyDoorState];
    final Object? rawSource = jsonMap['source'];
    final Object? rawMessage = jsonMap['message'];

    final int epochMilliseconds = rawTimestamp is num ? rawTimestamp.toInt() : 0;
    final int gasLevel = rawGasLevel is num ? rawGasLevel.toInt() : ProtocolConstants.gasLevelNormal;
    final String doorState = rawDoorState is String
        ? rawDoorState
        : ProtocolConstants.doorStateDisarmed;

    final bool isDoorAlarm = doorState == ProtocolConstants.doorStateAlarm;
    final bool isGasCritical = gasLevel >= ProtocolConstants.gasLevelAlarm;
    final bool isGasWarning = gasLevel == ProtocolConstants.gasLevelWarning;

    final AlarmSeverity resolvedSeverity = (isDoorAlarm || isGasCritical)
        ? AlarmSeverity.critical
        : AlarmSeverity.warning;

    final String resolvedZone;
    final String resolvedTitle;

    if (isDoorAlarm || rawSource == 'door') {
      resolvedZone = 'Strefa drzwiowa (Door Node)';
      resolvedTitle = 'Alarm naruszenia strefy wejsciowej';
    } else if (isGasCritical) {
      resolvedZone = 'Detektor gazu (Gas Node)';
      resolvedTitle = 'Krytyczne stezenie gazu palnego (Poziom 2)';
    } else if (isGasWarning) {
      resolvedZone = 'Detektor gazu (Gas Node)';
      resolvedTitle = 'Ostrzezenie: podwyzszone stezenie gazu (Poziom 1)';
    } else {
      resolvedZone = rawSource is String && rawSource.isNotEmpty ? rawSource : 'System Artemis';
      resolvedTitle = 'Zdarzenie alarmowe systemu';
    }

    final String resolvedDescription = rawMessage is String && rawMessage.isNotEmpty
        ? rawMessage
        : 'Stan drzwi: $doorState | Poziom gazu: $gasLevel';

    return AlarmEvent(
      timestamp: DateTime.fromMillisecondsSinceEpoch(epochMilliseconds),
      sourceZone: resolvedZone,
      title: resolvedTitle,
      description: resolvedDescription,
      severity: resolvedSeverity,
    );
  }

  /// Czas wystapienia zdarzenia zarejestrowany przez regule AWS IoT Core.
  final DateTime timestamp;

  /// Nazwa podsystemu zglaszajacego incydent.
  final String sourceZone;

  /// Krotki naglowek zdarzenia wyswietlany na liscie alarmow.
  final String title;

  /// Szczegolowy opis parametrow systemu w momencie wyzwolenia alarmu.
  final String description;

  /// Poziom krytycznosci zdarzenia decydujacy o wyroznieniu wizualnym.
  final AlarmSeverity severity;
}