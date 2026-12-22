import 'dart:async';
import 'package:firebase_core/firebase_core.dart';
import 'package:firebase_messaging/firebase_messaging.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'config/app_constants.dart';
import 'screens/home_shell_screen.dart';
import 'screens/login_screen.dart';
import 'services/artemis_api_service.dart';
import 'services/aws_iot_mqtt_service.dart';
import 'services/cognito_auth_service.dart';
import 'services/fcm_notification_service.dart';

/// Aktywuje pelnoekranowy tryb immersiveSticky ukrywajacy gorny i dolny pasek systemowy Androida.
Future<void> _enableImmersiveFullscreenMode() async {
  await SystemChrome.setEnabledSystemUIMode(SystemUiMode.immersiveSticky);
}

/// Punkt wejscia aplikacji mobilnej Artemis IoT.
Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  await Firebase.initializeApp();
  FirebaseMessaging.onBackgroundMessage(firebaseMessagingBackgroundHandler);

  await SystemChrome.setPreferredOrientations(<DeviceOrientation>[
    DeviceOrientation.portraitUp,
  ]);
  await _enableImmersiveFullscreenMode();
  await SystemChrome.setSystemUIChangeCallback((bool systemOverlaysAreVisible) async {
    if (systemOverlaysAreVisible) {
      await _enableImmersiveFullscreenMode();
    }
  });

  runApp(const ArtemisApplication());
}

/// Glowny widzet aplikacji zarzadzajacy cyklem zycia uslug sieciowych, trybem pelnoekranowym
/// oraz przekazujacy stan widocznosci okna do serwisu powiadomien push FCM.
class ArtemisApplication extends StatefulWidget {
  /// Tworzy glowna instancje aplikacji Artemis.
  const ArtemisApplication({super.key});

  @override
  State<ArtemisApplication> createState() => _ArtemisApplicationState();
}

class _ArtemisApplicationState extends State<ArtemisApplication>
    with WidgetsBindingObserver {
  late final CognitoAuthService _authService;
  late final AwsIotMqttService _mqttService;
  late final ArtemisApiService _apiService;
  late final FcmNotificationService _fcmService;
  final ValueNotifier<int> _selectedTabNotifier =
      ValueNotifier<int>(HomeShellScreen.dashboardTabIndex);

  bool _isRestoringSession = true;
  bool _isAuthenticated = false;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _authService = CognitoAuthService();
    _mqttService = AwsIotMqttService(authService: _authService);
    _apiService = ArtemisApiService(authService: _authService);
    _fcmService = FcmNotificationService(
      onAlarmNotificationOpened: () {
        _selectedTabNotifier.value = HomeShellScreen.alarmsTabIndex;
      },
    );
    _fcmService.setAppForegroundState(true);
    unawaited(_fcmService.initialize());
    unawaited(_initializeApplicationSession());
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    final bool isForeground = state == AppLifecycleState.resumed;
    _fcmService.setAppForegroundState(isForeground);
    _mqttService.setAppForegroundState(isForeground);
    if (isForeground) {
      unawaited(_enableImmersiveFullscreenMode());
    }
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    unawaited(_fcmService.dispose());
    _selectedTabNotifier.dispose();
    _mqttService.dispose();
    _apiService.dispose();
    super.dispose();
  }

  /// Probuje odtworzyc zapisana sesje Cognito przy uruchomieniu i nawiazac polaczenie MQTT.
  Future<void> _initializeApplicationSession() async {
    final bool restored = await _authService.restoreSession();
    if (!mounted) {
      return;
    }

    setState(() {
      _isAuthenticated = restored;
      _isRestoringSession = false;
    });

    if (restored) {
      unawaited(_mqttService.connect());
    }
  }

  /// Aktywuje glowny interfejs po poprawnym zalogowaniu w ekranie [LoginScreen].
  void _handleLoginSuccess() {
    unawaited(_enableImmersiveFullscreenMode());
    setState(() {
      _isAuthenticated = true;
    });
    unawaited(_mqttService.connect());
  }

  /// Rozlacza brokera MQTT, usuwa tokeny sesyjne i przywraca ekran logowania.
  Future<void> _handleSignOut() async {
    await _mqttService.disconnect();
    await _authService.signOut();
    if (!mounted) {
      return;
    }
    _selectedTabNotifier.value = HomeShellScreen.dashboardTabIndex;
    setState(() {
      _isAuthenticated = false;
    });
  }

  @override
  Widget build(BuildContext context) {
    final ThemeData applicationTheme = ThemeData(
      useMaterial3: true,
      colorScheme: ColorScheme.fromSeed(
        seedColor: AppColors.primaryBrand,
        surface: AppColors.cardSurface,
      ),
      scaffoldBackgroundColor: AppColors.scaffoldBackground,
    );

    return GestureDetector(
      behavior: HitTestBehavior.translucent,
      onTap: () {
        FocusManager.instance.primaryFocus?.unfocus();
        unawaited(_enableImmersiveFullscreenMode());
      },
      child: MaterialApp(
        title: 'Artemis SmartHome',
        debugShowCheckedModeBanner: false,
        theme: applicationTheme,
        builder: (BuildContext context, Widget? child) {
          return MediaQuery.withClampedTextScaling(
            minScaleFactor: AppDimensions.minimumTextScaleFactor,
            maxScaleFactor: AppDimensions.maximumTextScaleFactor,
            child: child ?? const SizedBox.shrink(),
          );
        },
        home: _buildRootScreen(),
      ),
    );
  }

  /// Wybiera ekran startowy w zaleznosci od etapu inicjalizacji oraz statusu autoryzacji.
  Widget _buildRootScreen() {
    if (_isRestoringSession) {
      return const Scaffold(
        backgroundColor: AppColors.scaffoldBackground,
        body: Center(
          child: CircularProgressIndicator(color: AppColors.primaryBrand),
        ),
      );
    }

    if (!_isAuthenticated) {
      return LoginScreen(
        authService: _authService,
        onLoginSuccess: _handleLoginSuccess,
      );
    }

    return HomeShellScreen(
      authService: _authService,
      mqttService: _mqttService,
      apiService: _apiService,
      selectedTabNotifier: _selectedTabNotifier,
      onSignOut: _handleSignOut,
    );
  }
}