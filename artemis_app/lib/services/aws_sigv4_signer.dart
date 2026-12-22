import 'dart:convert';
import 'package:crypto/crypto.dart';
import '../config/aws_config.dart';

/// Zestaw tymczasowych kluczy dostepowych AWS STS uzyskanych z Amazon Cognito Identity Pool.
class AwsTemporaryCredentials {
  /// Tworzy instancje tymczasowych poswiadczen sesyjnych AWS.
  const AwsTemporaryCredentials({
    required this.accessKeyId,
    required this.secretAccessKey,
    required this.sessionToken,
    required this.expirationEpochSeconds,
  });

  /// Tymczasowy identyfikator klucza dostepu (Access Key ID).
  final String accessKeyId;

  /// Tymczasowy tajny klucz podpisujacy (Secret Access Key).
  final String secretAccessKey;

  /// Token sesji wymagany przy uwierzytelnianiu tymczasowymi poswiadczeniami STS.
  final String sessionToken;

  /// Znacznik czasu wygasniecia poswiadczen wyrazony w sekundach epoki Unix.
  final int expirationEpochSeconds;

  /// Sprawdza, czy poswiadczenia zachowuja waznosc z uwzglednieniem 60-sekundowego marginesu.
  bool get isValid {
    if (accessKeyId.isEmpty || secretAccessKey.isEmpty || sessionToken.isEmpty) {
      return false;
    }
    final int currentEpochSeconds = DateTime.now().millisecondsSinceEpoch ~/ 1000;
    return expirationEpochSeconds > (currentEpochSeconds + 60);
  }
}

/// Generator adresow WebSocket (WSS) podpisanych kryptograficznie algorytmem AWS Signature Version 4
/// dla brokera AWS IoT Core (usluga iotdevicegateway).
class AwsSigV4Signer {
  /// Prywatny konstruktor uniemozliwiajacy tworzenie instancji klasy narzedziowej.
  const AwsSigV4Signer._();

  /// Nazwa uslugi docelowej w przestrzeni AWS dla polaczen MQTT over WebSockets.
  static const String _iotGatewayServiceName = 'iotdevicegateway';

  /// Staly lancuch konczacy zakres poswiadczen w specyfikacji AWS SigV4.
  static const String _aws4RequestTerminator = 'aws4_request';

  /// Identyfikator algorytmu skrotu uzywanego do podpisywania zadan HTTP/WS.
  static const String _signingAlgorithm = 'AWS4-HMAC-SHA256';

  /// Skrot SHA-256 pustego ciala zadania HTTP GET (wymagany przy polaczeniu WebSocket).
  static const String _emptyPayloadSha256Hex =
      'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855';

  /// Sciezka zasobu MQTT na punkcie koncowym brokera AWS IoT Core.
  static const String _mqttWebSocketPath = '/mqtt';

  /// Buduje podpisany adres URL `wss://.../mqtt` gotowy do nawiazania sesji przez klienta MQTT.
  static String createSignedMqttWebSocketUrl({
    required AwsTemporaryCredentials credentials,
    String? endpointHost,
    String? awsRegion,
    DateTime? utcNow,
  }) {
    final String resolvedHost = (endpointHost ?? AwsConfig.iotEndpointHost).toLowerCase();
    final String resolvedRegion = awsRegion ?? AwsConfig.awsRegion;
    final DateTime timestampUtc = (utcNow ?? DateTime.now()).toUtc();

    final String dateStamp = _formatDateStamp(timestampUtc);
    final String amzDate = _formatAmzDateTime(timestampUtc);
    final String credentialScope =
        '$dateStamp/$resolvedRegion/$_iotGatewayServiceName/$_aws4RequestTerminator';
    final String encodedCredential =
        Uri.encodeComponent('${credentials.accessKeyId}/$credentialScope');

    // Parametry zapytania musza byc posortowane alfabetycznie przed obliczeniem podpisu
    final String canonicalQueryString = 'X-Amz-Algorithm=$_signingAlgorithm'
        '&X-Amz-Credential=$encodedCredential'
        '&X-Amz-Date=$amzDate'
        '&X-Amz-SignedHeaders=host';

    final String canonicalRequest = 'GET\n'
        '$_mqttWebSocketPath\n'
        '$canonicalQueryString\n'
        'host:$resolvedHost\n'
        '\n'
        'host\n'
        '$_emptyPayloadSha256Hex';

    final String stringToSign = '$_signingAlgorithm\n'
        '$amzDate\n'
        '$credentialScope\n'
        '${_computeSha256Hex(canonicalRequest)}';

    final List<int> signingKey = _deriveSigningKey(
      secretAccessKey: credentials.secretAccessKey,
      dateStamp: dateStamp,
      region: resolvedRegion,
      serviceName: _iotGatewayServiceName,
    );

    final String signatureHex = _computeHmacSha256Hex(signingKey, stringToSign);

    // Zgodnie ze specyfikacja AWS IoT Core token sesji STS dolaczany jest po podpisaniu zapytania
    final String encodedSessionToken = Uri.encodeComponent(credentials.sessionToken);
    return 'wss://$resolvedHost$_mqttWebSocketPath'
        '?$canonicalQueryString'
        '&X-Amz-Signature=$signatureHex'
        '&X-Amz-Security-Token=$encodedSessionToken';
  }

  /// Wyprowadza klucz podpisujacy poprzez czterostopniowy lancuch HMAC-SHA256.
  static List<int> _deriveSigningKey({
    required String secretAccessKey,
    required String dateStamp,
    required String region,
    required String serviceName,
  }) {
    final List<int> initialSecretBytes = utf8.encode('AWS4$secretAccessKey');
    final List<int> dateKey = _computeHmacSha256Bytes(initialSecretBytes, dateStamp);
    final List<int> regionKey = _computeHmacSha256Bytes(dateKey, region);
    final List<int> serviceKey = _computeHmacSha256Bytes(regionKey, serviceName);
    return _computeHmacSha256Bytes(serviceKey, _aws4RequestTerminator);
  }

  /// Oblicza surowy skrot HMAC-SHA256 i zwraca go w postaci listy bajtow.
  static List<int> _computeHmacSha256Bytes(List<int> keyBytes, String message) {
    final Hmac hmacCalculator = Hmac(sha256, keyBytes);
    return hmacCalculator.convert(utf8.encode(message)).bytes;
  }

  /// Oblicza skrot HMAC-SHA256 i zwraca jego reprezentacje szesnastkowa malymi literami.
  static String _computeHmacSha256Hex(List<int> keyBytes, String message) {
    final Hmac hmacCalculator = Hmac(sha256, keyBytes);
    return hmacCalculator.convert(utf8.encode(message)).toString();
  }

  /// Oblicza skrot SHA-256 i zwraca jego reprezentacje szesnastkowa malymi literami.
  static String _computeSha256Hex(String message) {
    return sha256.convert(utf8.encode(message)).toString();
  }

  /// Formatuje date UTC do postaci `YYYYMMDD` wymaganej w zakresie poswiadczen SigV4.
  static String _formatDateStamp(DateTime utcTime) {
    final String year = utcTime.year.toString().padLeft(4, '0');
    final String month = _twoDigits(utcTime.month);
    final String day = _twoDigits(utcTime.day);
    return '$year$month$day';
  }

  /// Formatuje znacznik czasu UTC do podstawowego formatu ISO 8601 `YYYYMMDDTHHMMSSZ`.
  static String _formatAmzDateTime(DateTime utcTime) {
    final String datePart = _formatDateStamp(utcTime);
    final String hour = _twoDigits(utcTime.hour);
    final String minute = _twoDigits(utcTime.minute);
    final String second = _twoDigits(utcTime.second);
    return '${datePart}T$hour$minute${second}Z';
  }

  /// Dopelnia liczbe jednocyfrowa wiodacym zerem do dwoch znakow.
  static String _twoDigits(int value) {
    return value.toString().padLeft(2, '0');
  }
}