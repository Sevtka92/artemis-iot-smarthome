/// Kierunek przeplywu ramki komunikacyjnej pomiedzy aplikacja mobilna a brokerem AWS IoT Core.
enum MqttTrafficDirection {
  /// Rozkaz sterujacy opublikowany przez aplikacje na temat artemis/cmd.
  outgoingCommand,

  /// Zrzut stanu odebrany przez aplikacje z tematu artemis/state.
  incomingState,
}

/// Pojedynczy wpis rejestru diagnostycznego ruchu MQTT dla zakladki Konsola MQTT.
class MqttTransactionLog {
  /// Tworzy niemutowalny wpis transakcji sieciowej MQTT.
  const MqttTransactionLog({
    required this.timestamp,
    required this.direction,
    required this.topic,
    required this.formattedPayload,
    required this.byteLength,
  });

  /// Lokalny czas nadania lub odebrania komunikatu.
  final DateTime timestamp;

  /// Kierunek transmisji ramki (TX lub RX).
  final MqttTrafficDirection direction;

  /// Pelna nazwa tematu MQTT (np. artemis/state lub artemis/cmd).
  final String topic;

  /// Sformatowany z wcieciami ladunek JSON gotowy do wyswietlenia i skopiowania.
  final String formattedPayload;

  /// Rozmiar surowego ladunku w bajtach (kodowanie UTF-8).
  final int byteLength;
}