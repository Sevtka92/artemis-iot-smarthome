import 'package:artemis_app/config/app_constants.dart';
import 'package:artemis_app/models/alarm_event.dart';
import 'package:artemis_app/models/system_state.dart';
import 'package:artemis_app/services/aws_sigv4_signer.dart';
import 'package:flutter_test/flutter_test.dart';

/// Punkt wejscia zestawu testow jednostkowych logiki kryptograficznej i modeli domenowych.
void main() {
  group('AwsSigV4Signer oraz AwsTemporaryCredentials', () {
    test('generuje poprawny adres WSS podpisany algorytmem AWS4-HMAC-SHA256', () {
      const AwsTemporaryCredentials testCredentials = AwsTemporaryCredentials(
        accessKeyId: 'AKIAIOSFODNN7EXAMPLE',
        secretAccessKey: 'wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY',
        sessionToken: 'AQoDYXdzEJr//////////wEa8AExampleSessionToken',
        expirationEpochSeconds: 1893456000,
      );
      final DateTime fixedUtcTimestamp = DateTime.utc(2026, 12, 6, 14, 30, 0);

      final String signedUrl = AwsSigV4Signer.createSignedMqttWebSocketUrl(
        credentials: testCredentials,
        endpointHost: 'example-ats.iot.eu-central-1.amazonaws.com',
        awsRegion: 'eu-central-1',
        utcNow: fixedUtcTimestamp,
      );

      final Uri parsedUri = Uri.parse(signedUrl);
      final String? signatureHex = parsedUri.queryParameters['X-Amz-Signature'];

      expect(parsedUri.scheme, 'wss');
      expect(parsedUri.host, 'example-ats.iot.eu-central-1.amazonaws.com');
      expect(parsedUri.path, '/mqtt');
      expect(parsedUri.queryParameters['X-Amz-Algorithm'], 'AWS4-HMAC-SHA256');
      expect(parsedUri.queryParameters['X-Amz-Date'], '20261206T143000Z');
      expect(parsedUri.queryParameters['X-Amz-SignedHeaders'], 'host');
      expect(
        parsedUri.queryParameters['X-Amz-Credential'],
        'AKIAIOSFODNN7EXAMPLE/20261206/eu-central-1/iotdevicegateway/aws4_request',
      );
      expect(
        parsedUri.queryParameters['X-Amz-Security-Token'],
        testCredentials.sessionToken,
      );
      expect(signatureHex, isNotNull);
      expect(signatureHex!.length, 64);
    });

    test('uwzglednia 60-sekundowy margines bezpieczenstwa waznosci kluczy STS', () {
      final int currentEpochSeconds = DateTime.now().millisecondsSinceEpoch ~/ 1000;

      final AwsTemporaryCredentials validCredentials = AwsTemporaryCredentials(
        accessKeyId: 'ASIA_TEST_KEY',
        secretAccessKey: 'SECRET_TEST_KEY',
        sessionToken: 'TOKEN_TEST',
        expirationEpochSeconds: currentEpochSeconds + 120,
      );

      final AwsTemporaryCredentials expiringCredentials = AwsTemporaryCredentials(
        accessKeyId: 'ASIA_TEST_KEY',
        secretAccessKey: 'SECRET_TEST_KEY',
        sessionToken: 'TOKEN_TEST',
        expirationEpochSeconds: currentEpochSeconds + 30,
      );

      expect(validCredentials.isValid, isTrue);
      expect(expiringCredentials.isValid, isFalse);
    });
  });

  group('SystemState.fromJson', () {
    test('dekoduje pelna ramke stanu z tematu artemis/state', () {
      final Map<String, dynamic> sampleStatePayload = <String, dynamic>{
        ProtocolConstants.jsonKeyTemperature: 22.8,
        ProtocolConstants.jsonKeyHumidity: 46.5,
        ProtocolConstants.jsonKeyOnlineMap: <String, dynamic>{
          ProtocolConstants.jsonKeyGasOnline: true,
          ProtocolConstants.jsonKeyDoorOnline: true,
          ProtocolConstants.jsonKeyZigbeeOnline: false,
        },
        ProtocolConstants.jsonKeyGasLevel: ProtocolConstants.gasLevelWarning,
        ProtocolConstants.jsonKeyDoorState: ProtocolConstants.doorStateCountdown,
        ProtocolConstants.jsonKeyZigbeeList: [
          <String, dynamic>{
            ProtocolConstants.jsonKeySlotIdentifier: 0,
            ProtocolConstants.jsonKeySlotName: 'Lampa Salon',
            ProtocolConstants.jsonKeySlotPowerState: true,
          },
          <String, dynamic>{
            ProtocolConstants.jsonKeySlotIdentifier: 2,
            ProtocolConstants.jsonKeySlotName: 'Gniazdo Kuchnia',
            ProtocolConstants.jsonKeySlotPowerState: false,
          },
        ],
      };

      final SystemState parsedState = SystemState.fromJson(
        sampleStatePayload,
        isBrokerConnected: true,
      );

      expect(parsedState.isBrokerConnected, isTrue);
      expect(parsedState.temperatureCelsius, 22.8);
      expect(parsedState.humidityPercent, 46.5);
      expect(parsedState.gasNodeOnline, isTrue);
      expect(parsedState.doorNodeOnline, isTrue);
      expect(parsedState.zigbeeNodeOnline, isFalse);
      expect(parsedState.gasAlertLevel, GasAlertLevel.warning);
      expect(parsedState.doorSecurityState, DoorSecurityState.countdown);
      expect(parsedState.zigbeeRelaySlots.length, 2);
      expect(parsedState.zigbeeRelaySlots.first.deviceName, 'Lampa Salon');
      expect(parsedState.zigbeeRelaySlots.first.isPoweredOn, isTrue);
      expect(parsedState.zigbeeRelaySlots.last.slotIndex, 2);
    });

    test('zachowuje bezpieczne wartosci domyslne przy niekompletnym obiekcie JSON', () {
      final SystemState fallbackState = SystemState.fromJson(
        <String, dynamic>{},
        isBrokerConnected: false,
      );

      expect(fallbackState.temperatureCelsius, isNull);
      expect(fallbackState.humidityPercent, isNull);
      expect(fallbackState.gasAlertLevel, GasAlertLevel.normal);
      expect(fallbackState.doorSecurityState, DoorSecurityState.disarmed);
      expect(fallbackState.zigbeeRelaySlots, isEmpty);
    });
  });

  group('AlarmEvent.fromJson', () {
    test('klasyfikuje krytyczny alarm gazu oraz ostrzezenie pierwszego progu', () {
      final AlarmEvent criticalGasEvent = AlarmEvent.fromJson(<String, dynamic>{
        'ts': 1733490000000,
        ProtocolConstants.jsonKeyGasLevel: ProtocolConstants.gasLevelAlarm,
        ProtocolConstants.jsonKeyDoorState: ProtocolConstants.doorStateDisarmed,
      });

      final AlarmEvent warningGasEvent = AlarmEvent.fromJson(<String, dynamic>{
        'ts': 1733489000000,
        ProtocolConstants.jsonKeyGasLevel: ProtocolConstants.gasLevelWarning,
        ProtocolConstants.jsonKeyDoorState: ProtocolConstants.doorStateDisarmed,
      });

      expect(criticalGasEvent.severity, AlarmSeverity.critical);
      expect(warningGasEvent.severity, AlarmSeverity.warning);
    });
  });
}