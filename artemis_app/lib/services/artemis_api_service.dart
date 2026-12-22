import 'dart:async';
import 'dart:convert';
import 'package:http/http.dart' as http;
import '../config/app_constants.dart';
import '../config/aws_config.dart';
import '../models/alarm_event.dart';
import '../models/telemetry_sample.dart';
import 'cognito_auth_service.dart';

/// Wyjatek domenowy sygnalizujacy blad komunikacji z interfejsem REST API w AWS API Gateway.
class ArtemisApiException implements Exception {
  /// Tworzy instancje wyjatku z kodem statusu HTTP oraz czytelnym opisem bledu.
  const ArtemisApiException({
    required this.message,
    this.statusCode,
  });

  /// Komunikat bledu przeznaczony do wyswietlenia w warstwie interfejsu uzytkownika.
  final String message;

  /// Kod odpowiedzi HTTP zwrocony przez AWS API Gateway (lub null przy bledzie sieciowym).
  final int? statusCode;

  @override
  String toString() => 'ArtemisApiException(statusCode: $statusCode, message: $message)';
}

/// Wpis pamieci podrecznej przechowujacy zagregowana serie telemetrii wraz z czasem wygasniecia.
class _TelemetryCacheEntry {
  const _TelemetryCacheEntry({
    required this.samples,
    required this.expiresAt,
  });

  final List<TelemetrySample> samples;
  final DateTime expiresAt;

  bool get isFresh => DateTime.now().isBefore(expiresAt);
}

/// Serwis komunikacji HTTPS z AWS API Gateway pobierajacy historie telemetrii
/// oraz zarzadzajacy chronologicznym rejestrem zdarzen alarmowych w bazie Amazon DynamoDB.
class ArtemisApiService {
  /// Tworzy instancje klienta REST API powiazana z usluga autoryzacji [CognitoAuthService].
  ArtemisApiService({
    required CognitoAuthService authService,
    http.Client? httpClient,
  })  : _authService = authService,
        _httpClient = httpClient ?? http.Client();

  /// Maksymalny czas oczekiwania na odpowiedz z funkcji AWS Lambda.
  static const Duration _requestTimeout = Duration(seconds: 12);

  /// Czas waznosci pamieci podrecznej dla zakresu tygodniowego (7 dni).
  static const Duration _weekCacheTtl = Duration(minutes: 5);

  /// Czas waznosci pamieci podrecznej dla zakresu miesiecznego (30 dni).
  static const Duration _monthCacheTtl = Duration(minutes: 15);

  /// Domyslny identyfikator jednostki centralnej przekazywany w zapytaniach do DynamoDB.
  static const String _defaultDeviceIdentifier = 'host_1';

  /// Domyslny limit liczby incydentow pobieranych z tabeli artemis_events.
  static const int _defaultEventsQueryLimit = 100;

  /// Sciezka zasobu REST API zwracajacego probki pomiarowe temperatury i wilgotnosci.
  static const String _telemetryResourcePath = '/telemetry';

  /// Sciezka zasobu REST API obslugujacego incydenty alarmowe.
  static const String _eventsResourcePath = '/events';

  /// Nazwa naglowka HTTP przenoszacego token tozsamosci JWT z Amazon Cognito.
  static const String _authorizationHeaderName = 'Authorization';

  /// Nazwa naglowka HTTP okreslajacego akceptowany format odpowiedzi JSON.
  static const String _acceptHeaderName = 'Accept';

  /// Typ MIME wymagany przy komunikacji z endpointami AWS API Gateway.
  static const String _jsonMimeType = 'application/json';

  /// Kod HTTP oznaczajacy poprawna realizacje zapytania przez backend.
  static const int _httpStatusOk = 200;

  /// Kod HTTP oznaczajacy odrzucenie lub wygasniecie tokenu autoryzacyjnego JWT.
  static const int _httpStatusUnauthorized = 401;

  /// Kod HTTP oznaczajacy brak uprawnien do wywolania zasobu API Gateway.
  static const int _httpStatusForbidden = 403;

  final CognitoAuthService _authService;
  final http.Client _httpClient;
  final Map<String, _TelemetryCacheEntry> _telemetryCache = <String, _TelemetryCacheEntry>{};

  /// Pobiera zredukowana serie probek telemetrii dla wybranego zakresu (`24h`, `7d`, `30d`).
  Future<List<TelemetrySample>> fetchTelemetryHistory({
    String rangeKey = ProtocolConstants.telemetryRangeDay,
    String deviceIdentifier = _defaultDeviceIdentifier,
    bool forceRefresh = false,
  }) async {
    final String cacheKey = '$deviceIdentifier:$rangeKey';
    if (!forceRefresh) {
      final _TelemetryCacheEntry? cachedEntry = _telemetryCache[cacheKey];
      if (cachedEntry != null && cachedEntry.isFresh) {
        return cachedEntry.samples;
      }
    }

    final Uri requestUri = _buildEndpointUri(
      resourcePath: _telemetryResourcePath,
      queryParameters: <String, String>{
        'device_id': deviceIdentifier,
        'range': rangeKey,
      },
    );

    final Map<String, dynamic> responseBody = await _executeAuthorizedRequest(
      requestUri: requestUri,
      isDeleteMethod: false,
    );
    final Object? rawItems = responseBody['items'];
    if (rawItems is! List<dynamic>) {
      return const <TelemetrySample>[];
    }

    final List<TelemetrySample> parsedSamples = <TelemetrySample>[];
    // Dekodowanie kolejnych punktow pomiarowych zwroconych po redukcji w AWS Lambda
    for (final Object? rawItem in rawItems) {
      if (rawItem is Map<String, dynamic>) {
        parsedSamples.add(TelemetrySample.fromJson(rawItem));
      }
    }

    // Sortowanie rosnace chronologicznie dla poprawnego renderowania osi X wykresu
    parsedSamples.sort(
      (TelemetrySample first, TelemetrySample second) =>
          first.timestamp.compareTo(second.timestamp),
    );

    final List<TelemetrySample> unmodifiableSamples =
        List<TelemetrySample>.unmodifiable(parsedSamples);

    final Duration? cacheTtl = _resolveCacheTtl(rangeKey);
    if (cacheTtl != null) {
      _telemetryCache[cacheKey] = _TelemetryCacheEntry(
        samples: unmodifiableSamples,
        expiresAt: DateTime.now().add(cacheTtl),
      );
    }

    return unmodifiableSamples;
  }

  /// Pobiera liste maksymalnie 100 najnowszych incydentow bezpieczenstwa.
  Future<List<AlarmEvent>> fetchAlarmEvents({
    int limit = _defaultEventsQueryLimit,
  }) async {
    final Uri requestUri = _buildEndpointUri(
      resourcePath: _eventsResourcePath,
      queryParameters: <String, String>{
        'limit': limit.toString(),
      },
    );

    final Map<String, dynamic> responseBody = await _executeAuthorizedRequest(
      requestUri: requestUri,
      isDeleteMethod: false,
    );
    final Object? rawItems = responseBody['items'];
    if (rawItems is! List<dynamic>) {
      return const <AlarmEvent>[];
    }

    final List<AlarmEvent> parsedEvents = <AlarmEvent>[];
    // Dekodowanie wpisow incydentow alarmowych z tabeli artemis_events
    for (final Object? rawItem in rawItems) {
      if (rawItem is Map<String, dynamic>) {
        parsedEvents.add(AlarmEvent.fromJson(rawItem));
      }
    }

    // Sortowanie malejace, aby najnowsze alarmy znajdowaly sie na gorze listy
    parsedEvents.sort(
      (AlarmEvent first, AlarmEvent second) =>
          second.timestamp.compareTo(first.timestamp),
    );

    return List<AlarmEvent>.unmodifiable(parsedEvents);
  }

  /// Wysyla autoryzowane zadanie HTTP DELETE czyszczace rejestr incydentow w DynamoDB.
  Future<int> clearAlarmEvents() async {
    final Uri requestUri = _buildEndpointUri(
      resourcePath: _eventsResourcePath,
      queryParameters: const <String, String>{},
    );
    final Map<String, dynamic> responseBody = await _executeAuthorizedRequest(
      requestUri: requestUri,
      isDeleteMethod: true,
    );
    final Object? rawDeletedCount = responseBody['deleted_count'];
    return rawDeletedCount is num ? rawDeletedCount.toInt() : 0;
  }

  /// Zwalnia zasoby klienta HTTP przy zamykaniu aplikacji.
  void dispose() {
    _httpClient.close();
  }

  /// Zwraca czas zycia pamieci podrecznej dla zakresow wielodniowych lub null dla widoku 24h.
  Duration? _resolveCacheTtl(String rangeKey) {
    if (rangeKey == ProtocolConstants.telemetryRangeWeek) {
      return _weekCacheTtl;
    }
    if (rangeKey == ProtocolConstants.telemetryRangeMonth) {
      return _monthCacheTtl;
    }
    return null;
  }

  /// Buduje pelny adres URI endpointu z uwzglednieniem opcjonalnych parametrow zapytania.
  Uri _buildEndpointUri({
    required String resourcePath,
    required Map<String, String> queryParameters,
  }) {
    final String rawBaseUrl = AwsConfig.apiGatewayBaseUrl.trim();
    final String normalizedBaseUrl = rawBaseUrl.endsWith('/')
        ? rawBaseUrl.substring(0, rawBaseUrl.length - 1)
        : rawBaseUrl;

    final Uri baseUri = Uri.parse('$normalizedBaseUrl$resourcePath');
    if (queryParameters.isEmpty) {
      return baseUri;
    }
    return baseUri.replace(queryParameters: queryParameters);
  }

  /// Wykonuje autoryzowane zadanie HTTP GET lub DELETE z aktualnym tokenem JWT `idToken`.
  Future<Map<String, dynamic>> _executeAuthorizedRequest({
    required Uri requestUri,
    required bool isDeleteMethod,
  }) async {
    final String idToken;
    try {
      idToken = await _authService.getValidIdToken();
    } on CognitoAuthException catch (error) {
      throw ArtemisApiException(
        message: error.message,
        statusCode: _httpStatusUnauthorized,
      );
    }

    final Map<String, String> requestHeaders = <String, String>{
      _authorizationHeaderName: 'Bearer $idToken',
      _acceptHeaderName: _jsonMimeType,
    };

    final http.Response response;
    try {
      final Future<http.Response> pendingRequest = isDeleteMethod
          ? _httpClient.delete(requestUri, headers: requestHeaders)
          : _httpClient.get(requestUri, headers: requestHeaders);
      response = await pendingRequest.timeout(_requestTimeout);
    } on TimeoutException {
      throw const ArtemisApiException(
        message: 'Przekroczono czas oczekiwania na odpowiedz z serwera AWS.',
      );
    } on http.ClientException catch (error) {
      throw ArtemisApiException(
        message: 'Blad polaczenia sieciowego z API Gateway: ${error.message}',
      );
    } on Object catch (error) {
      throw ArtemisApiException(
        message: 'Nieoczekiwany blad zapytania HTTPS: $error',
      );
    }

    if (response.statusCode == _httpStatusUnauthorized ||
        response.statusCode == _httpStatusForbidden) {
      throw ArtemisApiException(
        message: 'Brak autoryzacji API Gateway. Zaloguj sie ponownie.',
        statusCode: response.statusCode,
      );
    }

    if (response.statusCode != _httpStatusOk) {
      throw ArtemisApiException(
        message: 'Serwer AWS zwrocil blad HTTP ${response.statusCode}.',
        statusCode: response.statusCode,
      );
    }

    try {
      final Object? decodedBody = jsonDecode(utf8.decode(response.bodyBytes));
      if (decodedBody is Map<String, dynamic>) {
        return decodedBody;
      }
      throw const ArtemisApiException(
        message: 'Nieprawidlowy format odpowiedzi JSON z funkcji AWS Lambda.',
      );
    } on FormatException {
      throw const ArtemisApiException(
        message: 'Nie udalo sie zdekodowac odpowiedzi JSON z serwera.',
      );
    }
  }
}