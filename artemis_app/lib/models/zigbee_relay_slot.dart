import '../config/app_constants.dart';

/// Niemutowalny model pojedynczego urzadzenia wykonawczego Zigbee 3.0 przypisanego do slotu NVS.
class ZigbeeRelaySlot {
  /// Tworzy instancje opisu slotu urzadzenia wykonawczego Zigbee.
  const ZigbeeRelaySlot({
    required this.slotIndex,
    required this.deviceName,
    required this.isPoweredOn,
  });

  /// Buduje obiekt [ZigbeeRelaySlot] na podstawie zdekodowanego obiektu JSON z tematu artemis/state.
  factory ZigbeeRelaySlot.fromJson(Map<String, dynamic> jsonMap) {
    final Object? rawIdentifier = jsonMap[ProtocolConstants.jsonKeySlotIdentifier];
    final Object? rawName = jsonMap[ProtocolConstants.jsonKeySlotName];
    final Object? rawPowerState = jsonMap[ProtocolConstants.jsonKeySlotPowerState];

    final int parsedIndex = rawIdentifier is int ? rawIdentifier : 0;
    final String parsedName = rawName is String && rawName.isNotEmpty
        ? rawName
        : 'Urzadzenie Zigbee $parsedIndex';
    final bool parsedPowerState = rawPowerState is bool ? rawPowerState : false;

    return ZigbeeRelaySlot(
      slotIndex: parsedIndex,
      deviceName: parsedName,
      isPoweredOn: parsedPowerState,
    );
  }

  /// Numer indeksu slotu w tablicy koordynatora Zigbee (zakres od 0 do 9).
  final int slotIndex;

  /// Czytelna etykieta urzadzenia wykonawczego wyswietlana na liscie sterowania.
  final String deviceName;

  /// Aktualny stan zasilania obwodu wyjsciowego (true = zalaczony, false = wylaczony).
  final bool isPoweredOn;

  /// Zwraca kopie obiektu ze zmodyfikowanym stanem zasilania dla optymistycznej aktualizacji UI.
  ZigbeeRelaySlot copyWith({
    bool? isPoweredOn,
  }) {
    return ZigbeeRelaySlot(
      slotIndex: slotIndex,
      deviceName: deviceName,
      isPoweredOn: isPoweredOn ?? this.isPoweredOn,
    );
  }
}