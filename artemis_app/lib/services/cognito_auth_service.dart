import 'dart:convert';
import 'package:amazon_cognito_identity_dart_2/cognito.dart';
import 'package:flutter_secure_storage/flutter_secure_storage.dart';
import '../config/aws_config.dart';
import 'aws_sigv4_signer.dart';

/// Wyjatek domenowy sygnalizujacy blad uwierzytelniania lub odswiezania sesji Amazon Cognito.
class CognitoAuthException implements Exception {
  /// Tworzy instancje wyjatku z czytelnym komunikatem dla warstwy prezentacji.
  const CognitoAuthException(this.message);

  /// Opis przyczyny bledu logowania lub wymiany tokenow.
  final String message;

  @override
  String toString() => 'CognitoAuthException: $message';
}

/// Wyjatek domenowy sygnalizujacy koniecznosc zmiany hasla tymczasowego przy pierwszym logowaniu.
class CognitoNewPasswordRequiredException extends CognitoAuthException {
  /// Tworzy instancje wyjatku wyzwania `NEW_PASSWORD_REQUIRED`.
  const CognitoNewPasswordRequiredException(super.message);
}

/// Adapter trwalego magazynu sesji Cognito wykorzystujacy szyfrowany Keystore systemu Android.
class SecureCognitoStorage extends CognitoStorage {
  /// Tworzy adapter magazynu w oparciu o przekazana instancje [FlutterSecureStorage].
  SecureCognitoStorage(this._secureStorage);

  final FlutterSecureStorage _secureStorage;

  @override
  Future<dynamic> setItem(String key, dynamic value) async {
    await _secureStorage.write(key: key, value: jsonEncode(value));
    return getItem(key);
  }

  @override
  Future<dynamic> getItem(String key) async {
    final String? serializedValue = await _secureStorage.read(key: key);
    if (serializedValue == null) {
      return null;
    }
    return jsonDecode(serializedValue);
  }

  @override
  Future<dynamic> removeItem(String key) async {
    final Object? previousValue = await getItem(key);
    await _secureStorage.delete(key: key);
    return previousValue;
  }

  @override
  Future<void> clear() async {
    await _secureStorage.deleteAll();
  }
}

/// Serwis zarzadzajacy logowaniem w Amazon Cognito User Pool, przechowywaniem tokenow JWT
/// oraz pobieraniem tymczasowych kluczy AWS STS z Cognito Identity Pool.
class CognitoAuthService {
  /// Inicjalizuje pule uzytkownikow Cognito oraz bezpieczny magazyn poswiadczen.
  CognitoAuthService({
    FlutterSecureStorage? secureStorage,
  }) : _secureStorage = secureStorage ??
            const FlutterSecureStorage(
              aOptions: AndroidOptions(encryptedSharedPreferences: true),
            ) {
    _storageAdapter = SecureCognitoStorage(_secureStorage);
    _userPool = CognitoUserPool(
      AwsConfig.cognitoUserPoolId,
      AwsConfig.cognitoAppClientId,
      storage: _storageAdapter,
    );
  }

  final FlutterSecureStorage _secureStorage;
  late final SecureCognitoStorage _storageAdapter;
  late final CognitoUserPool _userPool;

  CognitoUser? _activeUser;
  CognitoUser? _pendingChallengeUser;
  CognitoUserSession? _activeSession;
  AwsTemporaryCredentials? _cachedAwsCredentials;

  /// Informuje, czy uzytkownik posiada aktywna i wazna sesje JWT.
  bool get isAuthenticated {
    final CognitoUserSession? session = _activeSession;
    return session != null && session.isValid();
  }

  /// Zwraca adres e-mail aktualnie zalogowanego uzytkownika lub null przed zalogowaniem.
  String? get currentUserEmail => _activeUser?.username;

  /// Probuje odtworzyc i odswiezyc zapisana sesje uzytkownika przy uruchomieniu aplikacji.
  Future<bool> restoreSession() async {
    try {
      final CognitoUser? storedUser = await _userPool.getCurrentUser();
      if (storedUser == null) {
        return false;
      }

      final CognitoUserSession? restoredSession = await storedUser.getSession();
      if (restoredSession == null || !restoredSession.isValid()) {
        return false;
      }

      _activeUser = storedUser;
      _activeSession = restoredSession;
      await _exchangeJwtForAwsCredentials(restoredSession);
      return true;
    } on Object {
      _clearMemoryState();
      return false;
    }
  }

  /// Loguje uzytkownika haslem w Amazon Cognito User Pool i pobiera tymczasowe klucze AWS STS.
  Future<void> signIn({
    required String email,
    required String password,
  }) async {
    final String normalizedEmail = email.trim();
    if (normalizedEmail.isEmpty || password.isEmpty) {
      throw const CognitoAuthException('Wprowadz adres e-mail oraz haslo.');
    }

    final CognitoUser candidateUser = CognitoUser(
      normalizedEmail,
      _userPool,
      storage: _storageAdapter,
    );

    final AuthenticationDetails authenticationDetails = AuthenticationDetails(
      username: normalizedEmail,
      password: password,
    );

    _pendingChallengeUser = null;

    try {
      final CognitoUserSession? session =
          await candidateUser.authenticateUser(authenticationDetails);
      if (session == null || !session.isValid()) {
        throw const CognitoAuthException('Nie udalo sie uzyskac waznej sesji z Cognito.');
      }

      _activeUser = candidateUser;
      _activeSession = session;
      await _exchangeJwtForAwsCredentials(session);
    } on CognitoUserNewPasswordRequiredException {
      _pendingChallengeUser = candidateUser;
      throw const CognitoNewPasswordRequiredException(
        'Konto wymaga ustanowienia nowego hasla docelowego.',
      );
    } on CognitoClientException catch (error) {
      throw CognitoAuthException(
        error.message ?? 'Bledny adres e-mail lub haslo uzytkownika.',
      );
    } on CognitoAuthException {
      rethrow;
    } on Object catch (error) {
      throw CognitoAuthException('Blad komunikacji z usluga autoryzacji: $error');
    }
  }

  /// Konczy procedure pierwszego logowania poprzez wyslanie nowego hasla docelowego dla wyzwania SRP.
  Future<void> completeNewPasswordChallenge({
    required String newPassword,
  }) async {
    final CognitoUser? challengeUser = _pendingChallengeUser;
    if (challengeUser == null) {
      throw const CognitoAuthException('Brak aktywnego wyzwania zmiany hasla.');
    }
    if (newPassword.isEmpty) {
      throw const CognitoAuthException('Wprowadz nowe haslo docelowe.');
    }

    try {
      final CognitoUserSession? session =
          await challengeUser.sendNewPasswordRequiredAnswer(newPassword);
      if (session == null || !session.isValid()) {
        throw const CognitoAuthException('Nie udalo sie zatwierdzic nowego hasla.');
      }

      _pendingChallengeUser = null;
      _activeUser = challengeUser;
      _activeSession = session;
      await _exchangeJwtForAwsCredentials(session);
    } on CognitoClientException catch (error) {
      throw CognitoAuthException(
        error.message ?? 'Nowe haslo nie spelnia wymagan bezpieczenstwa puli Cognito.',
      );
    } on CognitoAuthException {
      rethrow;
    } on Object catch (error) {
      throw CognitoAuthException('Blad podczas zmiany hasla: $error');
    }
  }

  /// Zwraca aktualny token JWT `idToken` wymagany w naglowku `Authorization: Bearer` dla REST API.
  Future<String> getValidIdToken() async {
    final CognitoUserSession session = await _ensureValidSession();
    final String? jwtIdToken = session.getIdToken().getJwtToken();
    if (jwtIdToken == null || jwtIdToken.isEmpty) {
      throw const CognitoAuthException('Brak tokenu tozsamosci idToken w aktywnej sesji.');
    }
    return jwtIdToken;
  }

  /// Zwraca wazne tymczasowe klucze dostepowe AWS STS dla podpisywania polaczenia MQTT WebSocket.
  Future<AwsTemporaryCredentials> fetchFreshAwsCredentials() async {
    final AwsTemporaryCredentials? cached = _cachedAwsCredentials;
    if (cached != null && cached.isValid) {
      return cached;
    }

    final CognitoUserSession session = await _ensureValidSession();
    return _exchangeJwtForAwsCredentials(session);
  }

  /// Uniewaznia zapisane w pamieci tymczasowe poswiadczenia AWS STS, wymuszajac ich ponowne pobranie.
  void invalidateAwsCredentials() {
    _cachedAwsCredentials = null;
  }

  /// Wylogowuje uzytkownika i usuwa wszystkie tokeny z bezpiecznej pamieci urzadzenia.
  Future<void> signOut() async {
    try {
      await _activeUser?.signOut();
    } on Object {
      // Ignorujemy bledy sieciowe podczas lokalnego czyszczenia sesji
    } finally {
      _clearMemoryState();
      await _storageAdapter.clear();
    }
  }

  /// Weryfikuje waznosc biezacej sesji i w razie potrzeby automatycznie odswieza tokeny przez RefreshToken.
  Future<CognitoUserSession> _ensureValidSession() async {
    final CognitoUser? user = _activeUser;
    if (user == null) {
      throw const CognitoAuthException('Uzytkownik nie jest zalogowany.');
    }

    final CognitoUserSession? currentSession = _activeSession;
    if (currentSession != null && currentSession.isValid()) {
      return currentSession;
    }

    try {
      final CognitoUserSession? refreshedSession = await user.getSession();
      if (refreshedSession == null || !refreshedSession.isValid()) {
        _clearMemoryState();
        throw const CognitoAuthException('Sesja wygasla. Zaloguj sie ponownie.');
      }

      _activeSession = refreshedSession;
      return refreshedSession;
    } on CognitoClientException catch (error) {
      _clearMemoryState();
      throw CognitoAuthException(
        error.message ?? 'Sesja wygasla. Zaloguj sie ponownie.',
      );
    } on CognitoAuthException {
      rethrow;
    } on Object {
      _clearMemoryState();
      throw const CognitoAuthException('Blad odswiezania sesji uwierzytelniania.');
    }
  }

  /// Wymienia token JWT `idToken` w Amazon Cognito Identity Pool na tymczasowe klucze AWS STS.
  Future<AwsTemporaryCredentials> _exchangeJwtForAwsCredentials(
    CognitoUserSession session,
  ) async {
    final String? jwtIdToken = session.getIdToken().getJwtToken();
    if (jwtIdToken == null || jwtIdToken.isEmpty) {
      throw const CognitoAuthException('Token idToken jest pusty.');
    }

    final CognitoCredentials cognitoCredentials = CognitoCredentials(
      AwsConfig.cognitoIdentityPoolId,
      _userPool,
      region: AwsConfig.awsRegion,
    );

    try {
      await cognitoCredentials.getAwsCredentials(jwtIdToken);
    } on CognitoClientException catch (error) {
      _cachedAwsCredentials = null;
      throw CognitoAuthException(
        error.message ?? 'Odmowa autoryzacji AWS STS (403). Odswiez sesje.',
      );
    } on Object {
      _cachedAwsCredentials = null;
      throw const CognitoAuthException('Blad pobierania poswiadczen AWS STS.');
    }

    final String? accessKeyId = cognitoCredentials.accessKeyId;
    final String? secretAccessKey = cognitoCredentials.secretAccessKey;
    final String? sessionToken = cognitoCredentials.sessionToken;
    final int? expireTimeSeconds = cognitoCredentials.expireTime;

    if (accessKeyId == null ||
        secretAccessKey == null ||
        sessionToken == null ||
        expireTimeSeconds == null) {
      throw const CognitoAuthException(
        'Cognito Identity Pool nie zwrocil kompletu kluczy sesyjnych AWS STS.',
      );
    }

    final AwsTemporaryCredentials resolvedCredentials = AwsTemporaryCredentials(
      accessKeyId: accessKeyId,
      secretAccessKey: secretAccessKey,
      sessionToken: sessionToken,
      expirationEpochSeconds: expireTimeSeconds,
    );

    _cachedAwsCredentials = resolvedCredentials;
    return resolvedCredentials;
  }

  /// Czysci referencje sesji w pamieci operacyjnej aplikacji.
  void _clearMemoryState() {
    _activeUser = null;
    _activeSession = null;
    _cachedAwsCredentials = null;
  }
}