import '../config/app_constants.dart';

/// Pojedyncza probka historyczna pomiarow mikroklimatu pobrana z endpointu GET /telemetry.
class TelemetrySample {
  /// Tworzy instancje historycznego punktu pomiarowego.
  const TelemetrySample({
    required this.timestamp,
    required this.temperatureCelsius,
    required this.humidityPercent,
    required this.gasLevel,
    required this.doorState,
  });

  /// Dekoduje pojedynczy rekord z tablicy items zwroconej przez funkcje AWS Lambda.
  factory TelemetrySample.fromJson(Map<String, dynamic> jsonMap) {
    final Object? rawTimestamp = jsonMap['ts'];
    final Object? rawTemperature = jsonMap[ProtocolConstants.jsonKeyTemperature];
    final Object? rawHumidity = jsonMap[ProtocolConstants.jsonKeyHumidity];
    final Object? rawGasLevel = jsonMap[ProtocolConstants.jsonKeyGasLevel];
    final Object? rawDoorState = jsonMap[ProtocolConstants.jsonKeyDoorState];

    final int epochMilliseconds = rawTimestamp is num ? rawTimestamp.toInt() : 0;

    return TelemetrySample(
      timestamp: DateTime.fromMillisecondsSinceEpoch(epochMilliseconds),
      temperatureCelsius: rawTemperature is num ? rawTemperature.toDouble() : 0.0,
      humidityPercent: rawHumidity is num ? rawHumidity.toDouble() : 0.0,
      gasLevel: rawGasLevel is num ? rawGasLevel.toInt() : ProtocolConstants.gasLevelNormal,
      doorState: rawDoorState is String ? rawDoorState : ProtocolConstants.doorStateDisarmed,
    );
  }

  /// Znacznik czasu rejestracji lub uśrednienia probki pomiarowej.
  final DateTime timestamp;

  /// Temperatura powietrza w stopniach Celsjusza.
  final double temperatureCelsius;

  /// Wilgotnosc wzgledna powietrza w procentach.
  final double humidityPercent;

  /// Poziom zagrozenia gazowego w chwili rejestracji rekordu.
  final int gasLevel;

  /// Stan strefy drzwiowej w chwili rejestracji rekordu.
  final String doorState;
}