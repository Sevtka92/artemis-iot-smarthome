/// Szablon konfiguracji polaczenia z chmura AWS oraz usluga Firebase Cloud Messaging.
/// Przed kompilacja skopiuj ten plik jako `lib/config/aws_config.dart` i uzupelnij wlasnymi danymi.
class AwsConfig {
  /// Prywatny konstruktor uniemozliwiajacy tworzenie instancji klasy konfiguracyjnej.
  const AwsConfig._();

  /// Region infrastruktury AWS wykorzystywany do autoryzacji Cognito oraz podpisu SigV4.
  static const String awsRegion = 'eu-central-1';

  /// Adres punktu koncowego brokera AWS IoT Core dla polaczen MQTT over WebSockets.
  static const String iotEndpointHost = '';

  /// Port sieciowy wykorzystywany przez szyfrowany protokol WSS (MQTT over WebSockets).
  static const int iotWebSocketPort = 443;

  /// Bazowy adres HTTPS interfejsu REST API w usludze AWS API Gateway.
  static const String apiGatewayBaseUrl = '';

  /// Identyfikator puli uzytkownikow Amazon Cognito User Pool.
  static const String cognitoUserPoolId = '';

  /// Identyfikator klienta aplikacji mobilnej w puli Amazon Cognito User Pool.
  static const String cognitoAppClientId = '';

  /// Identyfikator puli tozsamosci Amazon Cognito Identity Pool wymieniajacej token JWT na klucze STS.
  static const String cognitoIdentityPoolId = '';

  /// Temat MQTT publikujacy aktualny stan urzadzen z jednostki centralnej Host Node.
  static const String mqttStateTopic = 'artemis/state';

  /// Temat MQTT sluzacy do wysylania rozkazow sterujacych z aplikacji mobilnej do Host Node.
  static const String mqttCommandTopic = 'artemis/cmd';

  /// Nazwa tematu Firebase Cloud Messaging odbierajacego powiadomienia alarmowe w tle.
  static const String fcmAlarmTopic = 'artemis_alarms';

  /// Identyfikator kanalu powiadomien o najwyzszym priorytecie w systemie Android.
  static const String androidNotificationChannelId = 'artemis_critical_alerts';
}