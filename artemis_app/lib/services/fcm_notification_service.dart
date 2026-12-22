import 'dart:async';
import 'package:firebase_core/firebase_core.dart';
import 'package:firebase_messaging/firebase_messaging.dart';
import 'package:flutter/foundation.dart';
import 'package:flutter_local_notifications/flutter_local_notifications.dart';
import '../config/aws_config.dart';

/// Funkcja najwyzszego poziomu obslugujaca komunikaty FCM odebrane w izolacie tla Androida.
@pragma('vm:entry-point')
Future<void> firebaseMessagingBackgroundHandler(RemoteMessage message) async {
  await Firebase.initializeApp();
}

/// Serwis zarzadzajacy subskrypcja tematu alarmowego Firebase Cloud Messaging,
/// kanalem powiadomien z wlasnym dzwiekiem oraz tlumieniem alertow FCM na pierwszym planie.
class FcmNotificationService {
  /// Tworzy instancje serwisu powiadomien z wywolaniem zwrotnym otwierajacym zakladke Alarmy.
  FcmNotificationService({
    required VoidCallback onAlarmNotificationOpened,
  }) : _onAlarmNotificationOpened = onAlarmNotificationOpened;

  /// Nazwa kanalu powiadomien wyswietlana w ustawieniach powiadomien systemu Android.
  static const String _notificationChannelName = 'Alarmy krytyczne Artemis';

  /// Opis przeznaczenia kanalu powiadomien w ustawieniach systemowych Androida.
  static const String _notificationChannelDescription =
      'Natychmiastowe powiadomienia o naruszeniu strefy wejsciowej lub wykryciu gazu palnego.';

  /// Domyslna ikona zasobu Androida uzywana dla lokalnych powiadomien.
  static const String _androidLauncherIcon = '@mipmap/ic_launcher';


  final VoidCallback _onAlarmNotificationOpened;
  final FlutterLocalNotificationsPlugin _localNotificationsPlugin =
      FlutterLocalNotificationsPlugin();

  StreamSubscription<RemoteMessage>? _foregroundMessageSubscription;
  StreamSubscription<RemoteMessage>? _openedAppMessageSubscription;
  bool _isInitialized = false;
  bool _isAppInForeground = true;

  /// Aktualizuje stan widocznosci aplikacji w celu tlumienia powiadomien FCM na pierwszym planie.
  void setAppForegroundState(bool isForeground) {
    _isAppInForeground = isForeground;
  }

  /// Rejestruje kanal Androida z wlasnym dzwiekiem, prosi o uprawnienia i subskrybuje temat alarmowy.
  Future<void> initialize() async {
    if (_isInitialized) {
      return;
    }
    _isInitialized = true;

    await _configureLocalNotificationsChannel();

    final FirebaseMessaging messaging = FirebaseMessaging.instance;
    await messaging.requestPermission(
      alert: true,
      badge: true,
      sound: true,
    );

    await messaging.setForegroundNotificationPresentationOptions(
      alert: false,
      badge: false,
      sound: false,
    );

    await messaging.subscribeToTopic(AwsConfig.fcmAlarmTopic);

    final RemoteMessage? initialMessage = await messaging.getInitialMessage();
    if (initialMessage != null) {
      _onAlarmNotificationOpened();
    }

    _foregroundMessageSubscription =
        FirebaseMessaging.onMessage.listen(_handleForegroundMessage);
    _openedAppMessageSubscription =
        FirebaseMessaging.onMessageOpenedApp.listen((RemoteMessage _) {
      _onAlarmNotificationOpened();
    });
  }

  /// Anuluje subskrypcje strumieni zdarzen Firebase Cloud Messaging.
  Future<void> dispose() async {
    await _foregroundMessageSubscription?.cancel();
    await _openedAppMessageSubscription?.cancel();
  }

  /// Tworzy kanal powiadomien o priorytecie MAX z przypisanym zasobem dzwiekowym res/raw/alarm_fcm.
  Future<void> _configureLocalNotificationsChannel() async {
    const AndroidInitializationSettings androidSettings =
        AndroidInitializationSettings(_androidLauncherIcon);
    const InitializationSettings initializationSettings = InitializationSettings(
      android: androidSettings,
    );

    await _localNotificationsPlugin.initialize(
      initializationSettings,
      onDidReceiveNotificationResponse: (NotificationResponse _) {
        _onAlarmNotificationOpened();
      },
    );

    final AndroidFlutterLocalNotificationsPlugin? androidImplementation =
        _localNotificationsPlugin.resolvePlatformSpecificImplementation<
            AndroidFlutterLocalNotificationsPlugin>();

    if (androidImplementation != null) {
      await androidImplementation.requestNotificationsPermission();
      const AndroidNotificationChannel criticalChannel = AndroidNotificationChannel(
        AwsConfig.androidNotificationChannelId,
        _notificationChannelName,
        description: _notificationChannelDescription,
        importance: Importance.max,
        playSound: true,
        enableVibration: true,
      );
        await androidImplementation.createNotificationChannel(criticalChannel);
    }
  }

  /// Pomija sygnalizacje FCM gdy aplikacja jest otwarta (obsluge przejmuje szybki strumien MQTT).
  Future<void> _handleForegroundMessage(RemoteMessage message) async {
    if (_isAppInForeground) {
      return;
    }

    final RemoteNotification? notification = message.notification;
    final String resolvedTitle =
        notification?.title ?? 'Alarm systemu bezpieczenstwa Artemis';
    final String resolvedBody = notification?.body ??
        'Wykryto zdarzenie krytyczne. Otworz zakladke Alarmy po szczegoly.';

    const AndroidNotificationDetails androidDetails = AndroidNotificationDetails(
      AwsConfig.androidNotificationChannelId,
      _notificationChannelName,
      channelDescription: _notificationChannelDescription,
      importance: Importance.max,
      priority: Priority.high,
      playSound: true,
      enableVibration: true,
    );
    const NotificationDetails notificationDetails = NotificationDetails(
      android: androidDetails,
    );

    await _localNotificationsPlugin.show(
      message.hashCode,
      resolvedTitle,
      resolvedBody,
      notificationDetails,
    );
  }
}