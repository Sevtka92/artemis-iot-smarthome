import 'dart:async';
import 'package:flutter/material.dart';
import '../config/app_constants.dart';
import '../services/artemis_api_service.dart';
import '../services/aws_iot_mqtt_service.dart';
import '../services/cognito_auth_service.dart';
import 'alarms_tab.dart';
import 'charts_tab.dart';
import 'dashboard_tab.dart';
import 'mqtt_console_tab.dart';

/// Glowny kontener nawigacyjny zalogowanej czesci aplikacji z dolnym paskiem 4 zakladek
/// oraz globalnym banerem alarmowym wymagajacym potwierdzenia przyciskiem OK.
class HomeShellScreen extends StatefulWidget {
  /// Tworzy ekran glowny z zakladkami Panel, Alarmy, Wykresy oraz Konsola MQTT.
  const HomeShellScreen({
    super.key,
    required this.authService,
    required this.mqttService,
    required this.apiService,
    required this.selectedTabNotifier,
    required this.onSignOut,
  });

  /// Serwis autoryzacji uzytkownika.
  final CognitoAuthService authService;

  /// Serwis czasu rzeczywistego MQTT dla pulpitu, konsoli oraz globalnych alarmow.
  final AwsIotMqttService mqttService;

  /// Serwis REST API dla historii alarmow oraz wykresow telemetrii.
  final ArtemisApiService apiService;

  /// Kontroler indeksu aktywnej zakladki umozliwiajacy przelaczanie widoku z poziomu powiadomien.
  final ValueNotifier<int> selectedTabNotifier;

  /// Wywolanie zwrotne uruchamiane po nacisnieciu przycisku wylogowania.
  final Future<void> Function() onSignOut;

  /// Indeks zakladki pulpitu glownego (Panel).
  static const int dashboardTabIndex = 0;

  /// Indeks zakladki rejestru incydentow (Alarmy).
  static const int alarmsTabIndex = 1;

  /// Indeks zakladki wykresow historycznych (Wykresy).
  static const int chartsTabIndex = 2;

  /// Indeks zakladki podgladu ramek sieciowych (Konsola MQTT).
  static const int consoleTabIndex = 3;

  @override
  State<HomeShellScreen> createState() => _HomeShellScreenState();
}

class _HomeShellScreenState extends State<HomeShellScreen> {
  static const double _compactAppBarHeight = 46.0;

  @override
  Widget build(BuildContext context) {
    return ValueListenableBuilder<int>(
      valueListenable: widget.selectedTabNotifier,
      builder: (BuildContext context, int activeTabIndex, Widget? child) {
        return Scaffold(
          backgroundColor: AppColors.scaffoldBackground,
          appBar: AppBar(
            toolbarHeight: _compactAppBarHeight,
            backgroundColor: AppColors.primaryBrand,
            foregroundColor: Colors.white,
            title: const Text(
              'Artemis SmartHome',
              style: TextStyle(fontSize: 16.0, fontWeight: FontWeight.w700),
            ),
            actions: <Widget>[
              IconButton(
                onPressed: widget.onSignOut,
                tooltip: 'Wyloguj',
                icon: const Icon(Icons.logout, size: 20.0),
              ),
            ],
          ),
          body: Column(
            children: <Widget>[
              Expanded(
                child: IndexedStack(
                  index: activeTabIndex,
                  children: <Widget>[
                    DashboardTab(mqttService: widget.mqttService),
                    AlarmsTab(
                      apiService: widget.apiService,
                      mqttService: widget.mqttService,
                      isActive: activeTabIndex == HomeShellScreen.alarmsTabIndex,
                    ),
                    ChartsTab(
                      apiService: widget.apiService,
                      isActive: activeTabIndex == HomeShellScreen.chartsTabIndex,
                    ),
                    MqttConsoleTab(mqttService: widget.mqttService),
                  ],
                ),
              ),
              ListenableBuilder(
                listenable: widget.mqttService,
                builder: (BuildContext context, Widget? child) {
                  final ActiveMqttAlert? activeAlert = widget.mqttService.activeAlert;
                  if (activeAlert == null) {
                    return const SizedBox.shrink();
                  }
                  return _buildPersistentAlertBanner(activeAlert);
                },
              ),
            ],
          ),
          bottomNavigationBar: NavigationBar(
            height: 62.0,
            selectedIndex: activeTabIndex,
            onDestinationSelected: (int nextIndex) {
              widget.selectedTabNotifier.value = nextIndex;
              widget.mqttService.setConsoleTabActive(
                nextIndex == HomeShellScreen.consoleTabIndex,
              );
            },
            destinations: const <NavigationDestination>[
              NavigationDestination(
                icon: Icon(Icons.dashboard_outlined),
                selectedIcon: Icon(Icons.dashboard),
                label: 'Panel',
              ),
              NavigationDestination(
                icon: Icon(Icons.notifications_active_outlined),
                selectedIcon: Icon(Icons.notifications_active),
                label: 'Alarmy',
              ),
              NavigationDestination(
                icon: Icon(Icons.show_chart),
                selectedIcon: Icon(Icons.area_chart),
                label: 'Wykresy',
              ),
              NavigationDestination(
                icon: Icon(Icons.terminal_outlined),
                selectedIcon: Icon(Icons.terminal),
                label: 'Konsola MQTT',
              ),
            ],
          ),
        );
      },
    );
  }

  /// Buduje trwaly dolny baner alarmowy lub neutralny szary komunikat diagnostyczny.
  Widget _buildPersistentAlertBanner(ActiveMqttAlert alert) {
    final Color bannerColor;
    final IconData bannerIcon;

    switch (alert.severity) {
      case MqttAlertSeverity.criticalAlarm:
        bannerColor = AppColors.statusCritical;
        bannerIcon = Icons.warning_amber_rounded;
      case MqttAlertSeverity.warning:
        bannerColor = AppColors.statusWarning;
        bannerIcon = Icons.warning_amber_rounded;
      case MqttAlertSeverity.infoNeutral:
        bannerColor = AppColors.statusOffline;
        bannerIcon = Icons.info_outline;
    }

    return Container(
      width: double.infinity,
      padding: const EdgeInsets.symmetric(horizontal: 12.0, vertical: 10.0),
      color: bannerColor,
      child: Row(
        children: <Widget>[
          Icon(bannerIcon, color: Colors.white, size: 24.0),
          const SizedBox(width: 10.0),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: <Widget>[
                Text(
                  alert.title,
                  style: const TextStyle(
                    fontSize: 13.5,
                    fontWeight: FontWeight.w800,
                    color: Colors.white,
                  ),
                ),
                Text(
                  alert.message,
                  style: const TextStyle(
                    fontSize: 12.0,
                    color: Colors.white,
                  ),
                ),
              ],
            ),
          ),
          const SizedBox(width: 8.0),
          FilledButton(
            onPressed: () {
              unawaited(widget.mqttService.acknowledgeActiveAlert());
            },
            style: FilledButton.styleFrom(
              backgroundColor: Colors.white,
              foregroundColor: bannerColor,
            ),
            child: const Text(
              'OK',
              style: TextStyle(fontWeight: FontWeight.w800),
            ),
          ),
        ],
      ),
    );
  }
}