import 'dart:async';
import 'dart:convert';
import 'dart:math';
import 'package:audioplayers/audioplayers.dart';
import 'package:flutter/foundation.dart';
import 'package:mqtt_client/mqtt_client.dart';
import 'package:mqtt_client/mqtt_server_client.dart';
import '../config/app_constants.dart';
import '../config/aws_config.dart';
import '../models/mqtt_transaction_log.dart';
import '../models/system_state.dart';
import '../models/zigbee_relay_slot.dart';
import 'aws_sigv4_signer.dart';
import 'cognito_auth_service.dart';

/// Poziom wizualny komunikatu banera MQTT.
enum MqttAlertSeverity {
  /// Krytyczny alarm bezpieczenstwa lub gazu (czerwony baner).
  criticalAlarm,

  /// Wczesne ostrzezenie progowe czujnika (zolty baner).
  warning,

  /// Neutralny komunikat diagnostyczny lub blad rozkazu (szary baner).
  infoNeutral,
}

/// Model aktywnego alertu wyzwalanego zboczem narastajacym z danych MQTT.
class ActiveMqttAlert {
  /// Tworzy obiekt komunikatu alarmowego wymagajacego potwierdzenia przyciskiem OK.
  const ActiveMqttAlert({
    required this.title,
    required this.message,
    required this.severity,
    required this.playSound,
  });

  /// Naglowek komunikatu alarmowego.
  final String title;

  /// Szczegolowy opis zdarzenia.
  final String message;

  /// Okresla styl kolorystyczny komunikatu (czerwony, zolty lub neutralny szary).
  final MqttAlertSeverity severity;

  /// Okresla, czy komunikatowi towarzyszy sygnalizacja dzwiekowa.
  final bool playSound;
}

/// Serwis zarzadzajacy dwukierunkowa komunikacja czasu rzeczywistego z brokerem AWS IoT Core
/// (MQTT 3.1.1 over WebSockets na porcie 443), nadzorem lacznosci z Host Node oraz sygnalizacja alarmow.
class AwsIotMqttService extends ChangeNotifier {
  /// Tworzy instancje serwisu MQTT powiazana z usluga autoryzacji [CognitoAuthService].
  AwsIotMqttService({
    required CognitoAuthService authService,
  }) : _authService = authService;

  /// Okres wysylania pakietow podtrzymujacych polaczenie MQTT PINGREQ (w sekundach).
  static const int _keepAlivePeriodSeconds = 30;

  /// Opoznienie przed automatyczna proba odnowienia sesji WebSocket po zerwaniu polaczenia.
  static const Duration _reconnectDelay = Duration(seconds: 4);

  /// Okres cyklicznego odpytywania Host Node rozkazem snapshot w celu weryfikacji lacznosci.
  static const Duration _periodicSnapshotInterval = Duration(seconds: 15);

  /// Odstep pomiedzy kolejnymi probami odpytania Host Node rozkazem snapshot (500 ms).
  static const Duration _snapshotProbeInterval = Duration(milliseconds: 500);

  /// Laczna liczba wysylanych ramek snapshot w jednej serii weryfikacji (1 + 2 ponowienia = 1,5 s).
  static const int _maxSnapshotProbeAttempts = 3;

  /// Maksymalny czas oczekiwania na potwierdzenie rozkazu sterowania Zigbee (3 s timeout Hosta + margines sieci).
  static const Duration _zigbeeCommandResponseTimeout = Duration(milliseconds: 4500);

  /// Maksymalny dopuszczalny okres bezczynnosci strumienia RX przed oznaczeniem wezlow jako OFFLINE.
  static const Duration _telemetryWatchdogTimeout = Duration(seconds: 25);

  /// Gorny zakres losowego sufiksu identyfikatora klienta MQTT zapobiegajacy kolizji sesji.
  static const int _clientIdentifierRandomBound = 900000;

  /// Przesuniecie zapewniajace szesciocyfrowy format losowego identyfikatora klienta.
  static const int _clientIdentifierRandomOffset = 100000;

  /// Sciezka zasobu dzwiekowego odtwarzanego przy nadejsciu alarmu MQTT.
  static const String _mqttAlarmAssetPath = 'sounds/alarm_mqtt.mp3';

  final CognitoAuthService _authService;
  final List<MqttTransactionLog> _transactionLogs = <MqttTransactionLog>[];

  MqttServerClient? _mqttClient;
  AudioPlayer? _alarmAudioPlayer;
  StreamSubscription<void>? _playerCompleteSubscription;
  StreamSubscription<List<MqttReceivedMessage<MqttMessage>>>? _updatesSubscription;
  Timer? _reconnectTimer;
  Timer? _periodicSnapshotTimer;
  Timer? _snapshotProbeTimer;
  Timer? _commandResponseTimer;
  Timer? _telemetryWatchdogTimer;

  SystemState _currentState = SystemState.initial();
  ActiveMqttAlert? _activeAlert;
  int _snapshotProbeAttempts = 0;
  bool _isConnecting = false;
  bool _shouldStayConnected = false;
  bool _isAppInForeground = true;
  bool _isAutoSnapshotEnabled = true;
  bool _isConsoleTabActive = false;
  String? _connectionErrorMessage;

  /// Aktualna niemutowalna migawka stanu systemu domowego odebrana z tematu artemis/state.
  SystemState get currentState => _currentState;

  /// Aktywny komunikat alarmowy wymagajacy potwierdzenia przyciskiem OK lub null.
  ActiveMqttAlert? get activeAlert => _activeAlert;

  /// Informuje, czy trwa nawiazywanie polaczenia WebSocket z brokerem AWS IoT Core.
  bool get isConnecting => _isConnecting;

  /// Zwraca komunikat ostatniego bledu polaczenia z brokerem lub null przy poprawnej pracy.
  String? get connectionErrorMessage => _connectionErrorMessage;

  /// Niemutowalna lista ostatnich transakcji MQTT (od najnowszej) dla zakladki Konsola MQTT.
  List<MqttTransactionLog> get transactionLogs =>
      List<MqttTransactionLog>.unmodifiable(_transactionLogs);

  /// Informuje, czy wlaczone jest automatyczne cykliczne odpytywanie snapshot co 15 s.
  bool get isAutoSnapshotEnabled => _isAutoSnapshotEnabled;

  /// Zwraca true, gdy harmonogram auto-snapshot i watchdog RX powinny byc aktywne.
  bool get _shouldRunAutoSnapshot =>
      _isAutoSnapshotEnabled && !_isConsoleTabActive;

  /// Aktualizuje stan widocznosci aplikacji, blokujac odtwarzanie dzwieku MQTT przy wygaszonym ekranie.
  void setAppForegroundState(bool isForeground) {
    _isAppInForeground = isForeground;
  }

  /// Przelacza tryb cyklicznego odpytywania snapshot (Auto ON/OFF) i synchronizuje timery nadzoru.
  void toggleAutoSnapshot() {
    _isAutoSnapshotEnabled = !_isAutoSnapshotEnabled;
    _syncAutoSnapshotTimers();
    notifyListeners();
  }

  /// Wstrzymuje lub wznawia automatyczne odpytywanie snapshot podczas pobytu w zakladce Konsola MQTT.
  void setConsoleTabActive(bool isActive) {
    if (_isConsoleTabActive == isActive) {
      return;
    }
    _isConsoleTabActive = isActive;
    _syncAutoSnapshotTimers();
  }

  /// Uruchamia lub zatrzymuje timer okresowego snapshotu (15 s) oraz watchdog RX (25 s) zaleznie od aktywnego trybu.
  void _syncAutoSnapshotTimers() {
    if (_currentState.isBrokerConnected && _shouldRunAutoSnapshot) {
      _startPeriodicSnapshotTimer();
      _resetTelemetryWatchdogTimer();
    } else {
      _periodicSnapshotTimer?.cancel();
      _periodicSnapshotTimer = null;
      _telemetryWatchdogTimer?.cancel();
      _telemetryWatchdogTimer = null;
    }
  }

  /// Nawiazywa szyfrowane polaczenie WebSocket z AWS IoT Core i subskrybuje temat artemis/state.
  Future<void> connect() async {
    _shouldStayConnected = true;
    _reconnectTimer?.cancel();

    if (_isConnecting || _currentState.isBrokerConnected) {
      return;
    }

    _isConnecting = true;
    _connectionErrorMessage = null;
    notifyListeners();

    try {
      final AwsTemporaryCredentials credentials =
          await _authService.fetchFreshAwsCredentials();
      final String signedWebSocketUrl = AwsSigV4Signer.createSignedMqttWebSocketUrl(
        credentials: credentials,
      );
      final String clientIdentifier = _generateClientIdentifier();

      await _disposeCurrentClient();

      final MqttServerClient client = MqttServerClient.withPort(
        signedWebSocketUrl,
        clientIdentifier,
        AwsConfig.iotWebSocketPort,
      );

      client.useWebSocket = true;
      client.websocketProtocols = MqttClientConstants.protocolsSingleDefault;
      client.logging(on: false);
      client.keepAlivePeriod = _keepAlivePeriodSeconds;
      client.autoReconnect = false;
      client.onDisconnected = _handleBrokerDisconnected;

      client.connectionMessage = MqttConnectMessage()
          .withClientIdentifier(clientIdentifier)
          .startClean();

      _mqttClient = client;

      final MqttClientConnectionStatus? connectionStatus = await client.connect();
      final bool connectedSuccessfully =
          connectionStatus?.state == MqttConnectionState.connected;

      if (!connectedSuccessfully) {
        throw StateError('Odrzucono sesje MQTT.');
      }

      _updatesSubscription = client.updates?.listen(_handleIncomingMessages);
      client.subscribe(AwsConfig.mqttStateTopic, MqttQos.atLeastOnce);

      _isConnecting = false;
      _connectionErrorMessage = null;
      _currentState = _currentState.copyWith(isBrokerConnected: true);
      notifyListeners();

      _startPeriodicSnapshotTimer();
      sendSnapshotCommand();
    } on CognitoAuthException catch (error) {
      _isConnecting = false;
      _authService.invalidateAwsCredentials();
      _connectionErrorMessage = error.message;
      _currentState = _currentState.markAllNodesOffline().copyWith(
            isBrokerConnected: false,
          );
      notifyListeners();
      _scheduleReconnectIfNeeded();
    } on Object {
      _isConnecting = false;
      _authService.invalidateAwsCredentials();
      _connectionErrorMessage = 'Brak polaczenia z AWS IoT Core.';
      _currentState = _currentState.markAllNodesOffline().copyWith(
            isBrokerConnected: false,
          );
      notifyListeners();
      _scheduleReconnectIfNeeded();
    }
  }

  /// Wysyla serie maksymalnie 3 rozkazow `{"cmd":"snapshot"}` co 0,5 s w celu weryfikacji lacznosci z Host Node.
  void sendSnapshotCommand() {
    if (!_currentState.isBrokerConnected) {
      return;
    }

    final Map<String, Object> commandMap = <String, Object>{
      ProtocolConstants.jsonKeyCommandName: ProtocolConstants.commandSnapshot,
    };
    _startSnapshotProbeSequence(commandMap);
  }

  /// Wysyla rozkaz zmiany stanu przelacznika Zigbee i wykonuje optymistyczna aktualizacje UI.
  void sendZigbeeToggleCommand({
    required int slotIndex,
    required bool targetPowerState,
  }) {
    final List<ZigbeeRelaySlot> updatedSlots = _currentState.zigbeeRelaySlots
        .map(
          (ZigbeeRelaySlot slot) => slot.slotIndex == slotIndex
              ? slot.copyWith(isPoweredOn: targetPowerState)
              : slot,
        )
        .toList(growable: false);

    _currentState = _currentState.copyWith(zigbeeRelaySlots: updatedSlots);
    notifyListeners();

    final Map<String, Object> commandMap = <String, Object>{
      ProtocolConstants.jsonKeyCommandName: ProtocolConstants.commandZigbeeSet,
      ProtocolConstants.jsonKeySlotIdentifier: slotIndex,
      ProtocolConstants.jsonKeySlotPowerState: targetPowerState,
    };
    _publishCommandJson(commandMap);
    _cancelSnapshotProbe();
    _startCommandResponseTimer(_zigbeeCommandResponseTimeout);
  }

  /// Wycisza sygnal dzwiekowy i zamyka aktywny baner alarmowy po zatwierdzeniu przyciskiem OK.
  Future<void> acknowledgeActiveAlert() async {
    _activeAlert = null;
    notifyListeners();
    await _stopAndDisposeAudioPlayer();
  }

  /// Wyswietla dolny neutralny komunikat informacyjny bez sygnalizacji dzwiekowej.
  void showInfoBanner(String message) {
    _activeAlert = ActiveMqttAlert(
      title: 'KOMUNIKAT SYSTEMOWY',
      message: message,
      severity: MqttAlertSeverity.infoNeutral,
      playSound: false,
    );
    notifyListeners();
  }

  /// Czysci lokalny bufor historii transakcji w zakladce Konsola MQTT.
  void clearTransactionLogs() {
    _transactionLogs.clear();
    notifyListeners();
  }

  /// Zamyka polaczenie z brokerem AWS IoT Core i zatrzymuje harmonogramy nadzoru.
  Future<void> disconnect() async {
    _shouldStayConnected = false;
    _cancelAllWatchdogTimers();
    _isConnecting = false;
    await acknowledgeActiveAlert();
    await _disposeCurrentClient();
    _currentState = SystemState.initial();
    notifyListeners();
  }

  @override
  void dispose() {
    _shouldStayConnected = false;
    _cancelAllWatchdogTimers();
    unawaited(_stopAndDisposeAudioPlayer());
    unawaited(_disposeCurrentClient());
    super.dispose();
  }

  /// Serializuje obiekt komendy do JSON i publikuje na temat artemis/cmd.
  void _publishCommandJson(Map<String, Object> commandMap) {
    final MqttServerClient? client = _mqttClient;
    if (client == null || !_currentState.isBrokerConnected) {
      return;
    }

    final String rawJsonPayload = jsonEncode(commandMap);
    final MqttClientPayloadBuilder payloadBuilder = MqttClientPayloadBuilder();
    payloadBuilder.addUTF8String(rawJsonPayload);

    client.publishMessage(
      AwsConfig.mqttCommandTopic,
      MqttQos.atLeastOnce,
      payloadBuilder.payload!,
    );

    _recordTransaction(
      direction: MqttTrafficDirection.outgoingCommand,
      topic: AwsConfig.mqttCommandTopic,
      rawPayload: rawJsonPayload,
    );
  }

  /// Odbiera ramki z subskrybowanego strumienia MQTT, ignoruje archiwalne ramki retain i aktualizuje stan.
  void _handleIncomingMessages(List<MqttReceivedMessage<MqttMessage>> messages) {
    for (final MqttReceivedMessage<MqttMessage> receivedMessage in messages) {
      final MqttMessage rawMessage = receivedMessage.payload;
      if (rawMessage is! MqttPublishMessage) {
        continue;
      }

      final bool isRetainedMessage = rawMessage.header?.retain ?? false;
      final String rawJsonPayload = MqttPublishPayload.bytesToStringAsString(
        rawMessage.payload.message,
      );

      _recordTransaction(
        direction: MqttTrafficDirection.incomingState,
        topic: receivedMessage.topic,
        rawPayload: rawJsonPayload,
      );

      if (isRetainedMessage) {
        continue;
      }

      try {
        final Object? decodedJson = jsonDecode(rawJsonPayload);
        if (decodedJson is Map<String, dynamic>) {
          _cancelSnapshotProbe();
          _commandResponseTimer?.cancel();
          _resetTelemetryWatchdogTimer();

          final SystemState previousState = _currentState;
          final SystemState nextState = SystemState.fromJson(
            decodedJson,
            isBrokerConnected: true,
          );
          _currentState = nextState;
          _evaluateEdgeTriggeredAlerts(previousState, nextState);
          notifyListeners();
        }
      } on FormatException {
        // Ignorujemy uszkodzone ramki JSON bez przerywania subskrypcji
      }
    }
  }

  /// Wykrywa zbocze narastajace alarmow (z dzwiekiem) oraz bledow komend Host Node (neutralny szary baner).
  void _evaluateEdgeTriggeredAlerts(
    SystemState previousState,
    SystemState nextState,
  ) {
    if (nextState.gasAlertLevel == GasAlertLevel.alarm &&
        previousState.gasAlertLevel != GasAlertLevel.alarm) {
      _triggerMqttAlert(
        const ActiveMqttAlert(
          title: 'ALARM GAZ',
          message: 'Przekroczono próg krytyczny stężenia gazu!',
          severity: MqttAlertSeverity.criticalAlarm,
          playSound: true,
        ),
      );
      return;
    }

    if (nextState.gasAlertLevel == GasAlertLevel.warning &&
        previousState.gasAlertLevel == GasAlertLevel.normal) {
      _triggerMqttAlert(
        const ActiveMqttAlert(
          title: 'OSTRZEZENIE GAZ',
          message: 'Wykryto podwyzszone stezenie gazu',
          severity: MqttAlertSeverity.warning,
          playSound: true,
        ),
      );
      return;
    }

    if (nextState.doorSecurityState == DoorSecurityState.alarm &&
        previousState.doorSecurityState != DoorSecurityState.alarm) {
      _triggerMqttAlert(
        const ActiveMqttAlert(
          title: 'ALARM DRZWI',
          message: 'Włamanie',
          severity: MqttAlertSeverity.criticalAlarm,
          playSound: true,
        ),
      );
      return;
    }

    final String? commandError = nextState.commandErrorMessage;
    if (commandError != null &&
        commandError != previousState.commandErrorMessage) {
      _triggerMqttAlert(
        ActiveMqttAlert(
          title: 'KOMUNIKAT SYSTEMOWY',
          message: commandError,
          severity: MqttAlertSeverity.infoNeutral,
          playSound: false,
        ),
      );
    }
  }

  /// Ustawia aktywny baner alarmowy i uruchamia dzwiek wylacznie przy otwartej aplikacji.
  void _triggerMqttAlert(ActiveMqttAlert alert) {
    _activeAlert = alert;
    if (alert.playSound && _isAppInForeground) {
      unawaited(_startAlarmAudioLoop());
    }
  }

  /// Inicjuje odtwarzanie pliku dzwiekowego z poprawna sekwencja stanow MediaPlayer Androida.
  Future<void> _startAlarmAudioLoop() async {
    try {
      await _stopAndDisposeAudioPlayer();
      final AudioPlayer player = AudioPlayer();
      _alarmAudioPlayer = player;
      await player.setReleaseMode(ReleaseMode.stop);
      await player.setSource(AssetSource(_mqttAlarmAssetPath));

      _playerCompleteSubscription = player.onPlayerComplete.listen((_) {
        if (_activeAlert != null && _activeAlert!.playSound) {
          unawaited(player.seek(Duration.zero));
          unawaited(player.resume());
        }
      });

      await player.resume();
    } on Object {
      // Brak pliku dzwiekowego lub blad kodeka nie przerywa wyswietlania komunikatu
    }
  }

  /// Zatrzymuje odtwarzanie i zwalnia zasoby natywnego odtwarzacza AudioPlayer.
  Future<void> _stopAndDisposeAudioPlayer() async {
    await _playerCompleteSubscription?.cancel();
    _playerCompleteSubscription = null;
    final AudioPlayer? player = _alarmAudioPlayer;
    _alarmAudioPlayer = null;
    if (player != null) {
      try {
        await player.stop();
        await player.dispose();
      } on Object {
        // Ignorujemy bledy zwalniania odtwarzacza na platformach bez wsparcia audio
      }
    }
  }

  /// Uruchamia cykliczny harmonogram wysylania komendy snapshot co 15 sekund.
  void _startPeriodicSnapshotTimer() {
    _periodicSnapshotTimer?.cancel();
    if (!_shouldRunAutoSnapshot) {
      return;
    }
    _periodicSnapshotTimer = Timer.periodic(_periodicSnapshotInterval, (_) {
      if (_currentState.isBrokerConnected && _shouldRunAutoSnapshot) {
        sendSnapshotCommand();
      }
    });
  }

  /// Wysyla natychmiast pierwsza ramke snapshot oraz maksymalnie dwie kolejne co 500 ms.
  /// Przy braku odpowiedzi w lacznie 1,5 s oznacza Host Node oraz satelity jako OFFLINE.
  void _startSnapshotProbeSequence(Map<String, Object> snapshotCommandMap) {
    _cancelSnapshotProbe();
    _commandResponseTimer?.cancel();

    _snapshotProbeAttempts = 1;
    _publishCommandJson(snapshotCommandMap);

    _snapshotProbeTimer = Timer.periodic(_snapshotProbeInterval, (Timer timer) {
      if (!_currentState.isBrokerConnected) {
        _cancelSnapshotProbe();
        return;
      }

      if (_snapshotProbeAttempts < _maxSnapshotProbeAttempts) {
        _snapshotProbeAttempts++;
        _publishCommandJson(snapshotCommandMap);
      } else {
        _cancelSnapshotProbe();
        _markAllNodesOffline();
      }
    });
  }

  /// Zatrzymuje aktywna serie odpytywania snapshot.
  void _cancelSnapshotProbe() {
    _snapshotProbeTimer?.cancel();
    _snapshotProbeTimer = null;
    _snapshotProbeAttempts = 0;
  }

  /// Uruchamia licznik oczekiwania na odpowiedz Host Node po wyslaniu rozkazu TX.
  void _startCommandResponseTimer(Duration timeout) {
    _commandResponseTimer?.cancel();
    _commandResponseTimer = Timer(timeout, _markAllNodesOffline);
  }

  /// Resetuje cykliczny licznik bezczynnosci strumienia telemetrycznego RX.
  void _resetTelemetryWatchdogTimer() {
    _telemetryWatchdogTimer?.cancel();
    if (!_shouldRunAutoSnapshot) {
      return;
    }
    _telemetryWatchdogTimer = Timer(_telemetryWatchdogTimeout, _markAllNodesOffline);
  }

  /// Zatrzymuje wszystkie timery nadzoru polaczenia i odpytywania.
  void _cancelAllWatchdogTimers() {
    _reconnectTimer?.cancel();
    _periodicSnapshotTimer?.cancel();
    _cancelSnapshotProbe();
    _commandResponseTimer?.cancel();
    _telemetryWatchdogTimer?.cancel();
  }

  /// Przestawia statusy Hosta oraz wszystkich wezlow lokalnych w stan OFFLINE.
  void _markAllNodesOffline() {
    if (!_currentState.hostNodeOnline &&
        !_currentState.gasNodeOnline &&
        !_currentState.doorNodeOnline &&
        !_currentState.zigbeeNodeOnline) {
      return;
    }
    _currentState = _currentState.markAllNodesOffline();
    notifyListeners();
  }

  /// Reaguje na utrate polaczenia WebSocket i zleca odnowienie sesji ze swiezym podpisem SigV4.
  void _handleBrokerDisconnected() {
    _periodicSnapshotTimer?.cancel();
    _cancelSnapshotProbe();
    _commandResponseTimer?.cancel();
    _telemetryWatchdogTimer?.cancel();
    if (_currentState.isBrokerConnected || _isConnecting) {
      _isConnecting = false;
      _currentState = _currentState.markAllNodesOffline().copyWith(
            isBrokerConnected: false,
          );
      notifyListeners();
    }
    _scheduleReconnectIfNeeded();
  }

  /// Planuje pojedyncza probe ponownego polaczenia po uplywie [_reconnectDelay].
  void _scheduleReconnectIfNeeded() {
    if (!_shouldStayConnected) {
      return;
    }
    _reconnectTimer?.cancel();
    _reconnectTimer = Timer(_reconnectDelay, () {
      if (_shouldStayConnected) {
        unawaited(connect());
      }
    });
  }

  /// Dodaje nowy wpis do pierscienia historii transakcji i odswieza widok Konsoli MQTT.
  void _recordTransaction({
    required MqttTrafficDirection direction,
    required String topic,
    required String rawPayload,
  }) {
    String prettyPayload = rawPayload;
    try {
      final Object? decoded = jsonDecode(rawPayload);
      const JsonEncoder prettyEncoder = JsonEncoder.withIndent('  ');
      prettyPayload = prettyEncoder.convert(decoded);
    } on FormatException {
      // W przypadku niepoprawnego JSON zachowujemy surowy ciag znakow
    }

    final MqttTransactionLog logEntry = MqttTransactionLog(
      timestamp: DateTime.now(),
      direction: direction,
      topic: topic,
      formattedPayload: prettyPayload,
      byteLength: utf8.encode(rawPayload).length,
    );

    _transactionLogs.insert(0, logEntry);
    if (_transactionLogs.length > ProtocolConstants.maxTransactionHistoryEntries) {
      _transactionLogs.removeLast();
    }
    notifyListeners();
  }

  /// Bezpiecznie zamyka subskrypcje strumienia oraz poprzednia instancje klienta MQTT.
  Future<void> _disposeCurrentClient() async {
    await _updatesSubscription?.cancel();
    _updatesSubscription = null;
    _mqttClient?.disconnect();
    _mqttClient = null;
  }

  /// Generuje unikalny identyfikator klienta MQTT wymagany przez broker AWS IoT Core.
  String _generateClientIdentifier() {
    final int randomSuffix = _clientIdentifierRandomOffset +
        Random.secure().nextInt(_clientIdentifierRandomBound);
    return 'artemis_flutter_$randomSuffix';
  }
}