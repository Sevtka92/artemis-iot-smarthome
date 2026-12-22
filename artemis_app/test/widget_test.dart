import 'package:artemis_app/models/system_state.dart';
import 'package:artemis_app/models/zigbee_relay_slot.dart';
import 'package:artemis_app/screens/dashboard_tab.dart';
import 'package:artemis_app/services/aws_iot_mqtt_service.dart';
import 'package:artemis_app/services/cognito_auth_service.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

/// Atrapa serwisu MQTT umozliwiajaca deterministyczne testowanie widoku DashboardTab.
class _StubAwsIotMqttService extends AwsIotMqttService {
  /// Tworzy atrape serwisu z zadanym poczatkowym stanem systemu.
  _StubAwsIotMqttService(this._stubState)
      : super(authService: CognitoAuthService());

  SystemState _stubState;

  /// Licznik wywolan rozkazu wymuszenia zrzutu stanu Snapshot.
  int snapshotCommandCount = 0;

  @override
  SystemState get currentState => _stubState;

  @override
  void sendSnapshotCommand() {
    snapshotCommandCount++;
  }

  @override
  void sendZigbeeToggleCommand({
    required int slotIndex,
    required bool targetPowerState,
  }) {
    final List<ZigbeeRelaySlot> updatedSlots = _stubState.zigbeeRelaySlots
        .map(
          (ZigbeeRelaySlot slot) => slot.slotIndex == slotIndex
              ? slot.copyWith(isPoweredOn: targetPowerState)
              : slot,
        )
        .toList(growable: false);
    _stubState = _stubState.copyWith(zigbeeRelaySlots: updatedSlots);
    notifyListeners();
  }
}

/// Punkt wejscia testow widzetow warstwy prezentacji pulpitu glownego.
void main() {
  const Size standardPhoneViewport = Size(412.0, 915.0);

  testWidgets('DashboardTab wyswietla telemetrie, statusy alarmowe i obsluguje Snapshot',
      (WidgetTester tester) async {
    tester.view.physicalSize = standardPhoneViewport;
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.resetPhysicalSize);
    addTearDown(tester.view.resetDevicePixelRatio);

    final SystemState activeState = SystemState(
      temperatureCelsius: 23.4,
      humidityPercent: 51.0,
      hostNodeOnline: true,
      gasNodeOnline: true,
      doorNodeOnline: true,
      zigbeeNodeOnline: true,
      gasAlertLevel: GasAlertLevel.alarm,
      doorSecurityState: DoorSecurityState.armed,
      zigbeeRelaySlots: const <ZigbeeRelaySlot>[
        ZigbeeRelaySlot(
          slotIndex: 0,
          deviceName: 'Zigbee 1',
          isPoweredOn: false,
        ),
      ],
      commandErrorMessage: null,
      lastUpdatedAt: DateTime(2026, 12, 6, 15, 0, 0),
      isBrokerConnected: true,
    );

    final _StubAwsIotMqttService stubMqttService = _StubAwsIotMqttService(activeState);

    await tester.pumpWidget(
      MaterialApp(
        home: Scaffold(
          body: DashboardTab(mqttService: stubMqttService),
        ),
      ),
    );

    expect(find.text('AWS IoT Core: ONLINE'), findsOneWidget);
    expect(find.text('23.4 °C'), findsOneWidget);
    expect(find.text('51 %'), findsOneWidget);
    expect(find.text('Stężenie gazu: 2'), findsOneWidget);
    expect(find.text('Uzbrojone'), findsOneWidget);
    expect(find.text('Zigbee 1'), findsOneWidget);

    await tester.tap(find.text('Snapshot'));
    await tester.pump();
    expect(stubMqttService.snapshotCommandCount, 1);

    await tester.tap(find.byType(Switch));
    await tester.pump();
    expect(stubMqttService.currentState.zigbeeRelaySlots.first.isPoweredOn, isTrue);
  });

  testWidgets('DashboardTab blokuje przelacznik Zigbee gdy koordynator jest OFFLINE',
      (WidgetTester tester) async {
    tester.view.physicalSize = standardPhoneViewport;
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.resetPhysicalSize);
    addTearDown(tester.view.resetDevicePixelRatio);

    const SystemState offlineZigbeeState = SystemState(
      temperatureCelsius: 21.0,
      humidityPercent: 45.0,
      hostNodeOnline: true,
      gasNodeOnline: true,
      doorNodeOnline: true,
      zigbeeNodeOnline: false,
      gasAlertLevel: GasAlertLevel.normal,
      doorSecurityState: DoorSecurityState.disarmed,
      zigbeeRelaySlots: <ZigbeeRelaySlot>[
        ZigbeeRelaySlot(
          slotIndex: 0,
          deviceName: 'Zigbee 1',
          isPoweredOn: true,
        ),
      ],
      commandErrorMessage: null,
      lastUpdatedAt: null,
      isBrokerConnected: true,
    );

    final _StubAwsIotMqttService stubMqttService =
        _StubAwsIotMqttService(offlineZigbeeState);

    await tester.pumpWidget(
      MaterialApp(
        home: Scaffold(
          body: DashboardTab(mqttService: stubMqttService),
        ),
      ),
    );

    expect(find.byType(Switch), findsNothing);
    expect(find.text('--'), findsOneWidget);
    expect(find.text('OFFLINE'), findsOneWidget);
  });
}