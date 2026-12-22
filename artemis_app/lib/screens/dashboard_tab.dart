import 'package:flutter/material.dart';
import '../config/app_constants.dart';
import '../models/system_state.dart';
import '../models/zigbee_relay_slot.dart';
import '../services/aws_iot_mqtt_service.dart';

/// Jednowidokowy pulpit czasu rzeczywistego z statusem Hosta, odczytami klimatu,
/// wyrownana kolumna statusow ONLINE/OFFLINE oraz dwukolumnowa siatka Zigbee 5+5.
class DashboardTab extends StatelessWidget {
  /// Tworzy zakladke pulpitu glownego powiazana z serwisem [AwsIotMqttService].
  const DashboardTab({
    super.key,
    required this.mqttService,
  });

  /// Serwis MQTT dostarczajacy biezaca migawke stanu oraz wysylajacy rozkazy sterujace.
  final AwsIotMqttService mqttService;

  static const double _uniformTextSize = 14.0;
  static const double _inlineSpacing = 8.0;
  static const double _nodeLabelColumnWidth = 72.0;
  static const int _maxDisplayedZigbeeSlots = 10;
  static const int _zigbeeItemsPerColumn = 5;

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: mqttService,
      builder: (BuildContext context, Widget? child) {
        final SystemState state = mqttService.currentState;

        return SingleChildScrollView(
          padding: const EdgeInsets.all(AppDimensions.screenPadding),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              _buildBrokerStatusRow(state),
              if (mqttService.connectionErrorMessage != null) ...<Widget>[
                const SizedBox(height: 6.0),
                Text(
                  mqttService.connectionErrorMessage!,
                  style: const TextStyle(
                    fontSize: _uniformTextSize,
                    color: AppColors.textSecondary,
                  ),
                ),
              ],
              const Divider(height: 20.0),
              _buildHostAndClimateSection(state),
              const Divider(height: 20.0),
              _buildDoorSection(state),
              const Divider(height: 20.0),
              _buildGasSection(state),
              const Divider(height: 20.0),
              _buildZigbeeSection(state),
            ],
          ),
        );
      },
    );
  }

  /// Buduje wiersz statusu polaczenia z AWS IoT Core, godzine ostatniej ramki oraz przyciski Snapshot i Auto.
  Widget _buildBrokerStatusRow(SystemState state) {
    final String statusLabel;
    final Color statusColor;
    if (state.isBrokerConnected) {
      statusLabel = 'ONLINE';
      statusColor = AppColors.statusNormal;
    } else if (mqttService.isConnecting) {
      statusLabel = 'CONNECTING';
      statusColor = AppColors.statusWarning;
    } else {
      statusLabel = 'OFFLINE';
      statusColor = AppColors.statusOffline;
    }

    final String lastSyncText = state.lastUpdatedAt != null
        ? 'Ostatnia ramka: ${_formatClockTime(state.lastUpdatedAt!)}'
        : 'Ostatnia ramka: --:--:--';

    return Row(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        Expanded(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: <Widget>[
              Text.rich(
                TextSpan(
                  style: const TextStyle(
                    fontSize: _uniformTextSize,
                    fontWeight: FontWeight.w700,
                    color: AppColors.textPrimary,
                  ),
                  children: <InlineSpan>[
                    const TextSpan(text: 'AWS IoT Core: '),
                    TextSpan(
                      text: statusLabel,
                      style: TextStyle(color: statusColor),
                    ),
                  ],
                ),
              ),
              Text(
                lastSyncText,
                style: const TextStyle(
                  fontSize: _uniformTextSize,
                  color: AppColors.textSecondary,
                ),
              ),
            ],
          ),
        ),
        const SizedBox(width: _inlineSpacing),
        Column(
          crossAxisAlignment: CrossAxisAlignment.end,
          children: <Widget>[
            FilledButton.tonalIcon(
              onPressed: state.isBrokerConnected
                  ? mqttService.sendSnapshotCommand
                  : mqttService.connect,
              style: FilledButton.styleFrom(
                tapTargetSize: MaterialTapTargetSize.shrinkWrap,
              ),
              icon: Icon(
                state.isBrokerConnected ? Icons.sync : Icons.refresh,
                size: 18.0,
              ),
              label: Text(
                state.isBrokerConnected ? 'Snapshot' : 'Polacz',
                style: const TextStyle(fontSize: _uniformTextSize),
              ),
            ),
            const SizedBox(height: AppDimensions.screenPadding),
            OutlinedButton(
              onPressed: mqttService.toggleAutoSnapshot,
              style: OutlinedButton.styleFrom(
                tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                visualDensity: VisualDensity.compact,
                foregroundColor: mqttService.isAutoSnapshotEnabled
                    ? AppColors.statusNormal
                    : AppColors.statusOffline,
                side: BorderSide(
                  color: mqttService.isAutoSnapshotEnabled
                      ? AppColors.statusNormal
                      : AppColors.cardBorderSubtle,
                ),
              ),
              child: Text(
                mqttService.isAutoSnapshotEnabled ? 'Auto: ON' : 'Auto: OFF',
                style: const TextStyle(
                  fontSize: 12.5,
                  fontWeight: FontWeight.w700,
                ),
              ),
            ),
          ],
        ),
      ],
    );
  }

  /// Buduje sekcje jednostki centralnej Host Node (ONLINE/OFFLINE) oraz wiersz temperatury i wilgotnosci.
  Widget _buildHostAndClimateSection(SystemState state) {
    final String temperatureDisplay =
        (state.hostNodeOnline && state.temperatureCelsius != null)
            ? '${state.temperatureCelsius!.toStringAsFixed(1)} °C'
            : '--.- °C';
    final String humidityDisplay = (state.hostNodeOnline && state.humidityPercent != null)
        ? '${state.humidityPercent!.toStringAsFixed(0)} %'
        : '-- %';

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        _buildNodeOnlineHeader(nodeName: 'Host', isOnline: state.hostNodeOnline),
        const SizedBox(height: 8.0),
        Row(
          children: <Widget>[
            const Icon(
              Icons.thermostat_outlined,
              size: 20.0,
              color: AppColors.primaryBrand,
            ),
            const SizedBox(width: _inlineSpacing),
            Text(
              temperatureDisplay,
              style: const TextStyle(
                fontSize: _uniformTextSize,
                fontWeight: FontWeight.w700,
                color: AppColors.textPrimary,
              ),
            ),
            const SizedBox(width: 20.0),
            const Icon(
              Icons.water_drop_outlined,
              size: 20.0,
              color: AppColors.primaryBrand,
            ),
            const SizedBox(width: _inlineSpacing),
            Text(
              humidityDisplay,
              style: const TextStyle(
                fontSize: _uniformTextSize,
                fontWeight: FontWeight.w700,
                color: AppColors.textPrimary,
              ),
            ),
          ],
        ),
      ],
    );
  }

  /// Buduje sekcje strefy drzwiowej: status ONLINE/OFFLINE oraz stan strefy wejsciowej.
  Widget _buildDoorSection(SystemState state) {
    final String doorStateText;
    final Color doorStateColor;

    if (!state.doorNodeOnline) {
      doorStateText = '--';
      doorStateColor = AppColors.statusOffline;
    } else {
      switch (state.doorSecurityState) {
        case DoorSecurityState.armed:
          doorStateText = 'Uzbrojone';
          doorStateColor = AppColors.primaryBrand;
        case DoorSecurityState.disarmed:
          doorStateText = 'Rozbrojone';
          doorStateColor = AppColors.statusOffline;
        case DoorSecurityState.countdown:
          doorStateText = 'Odliczanie (PIN)';
          doorStateColor = AppColors.statusWarning;
        case DoorSecurityState.alarm:
          doorStateText = 'ALARM - Włamanie';
          doorStateColor = AppColors.statusCritical;
      }
    }

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        _buildNodeOnlineHeader(nodeName: 'Door', isOnline: state.doorNodeOnline),
        const SizedBox(height: 4.0),
        Text(
          doorStateText,
          style: TextStyle(
            fontSize: _uniformTextSize,
            fontWeight: FontWeight.w700,
            color: doorStateColor,
          ),
        ),
      ],
    );
  }

  /// Buduje sekcje czujnika gazu: status ONLINE/OFFLINE oraz poziom stezenia gazu.
  Widget _buildGasSection(SystemState state) {
    final Widget gasStatusWidget;

    if (!state.gasNodeOnline) {
      gasStatusWidget = const Text(
        '--',
        style: TextStyle(
          fontSize: _uniformTextSize,
          fontWeight: FontWeight.w700,
          color: AppColors.statusOffline,
        ),
      );
    } else {
      switch (state.gasAlertLevel) {
        case GasAlertLevel.normal:
          gasStatusWidget = const Text.rich(
            TextSpan(
              style: TextStyle(
                fontSize: _uniformTextSize,
                fontWeight: FontWeight.w700,
                color: AppColors.statusOffline,
              ),
              children: <InlineSpan>[
                TextSpan(text: 'Stężenie gazu: '),
                TextSpan(
                  text: '0',
                  style: TextStyle(color: AppColors.statusNormal),
                ),
              ],
            ),
          );
        case GasAlertLevel.warning:
          gasStatusWidget = const Text(
            'Stężenie gazu: 1',
            style: TextStyle(
              fontSize: _uniformTextSize,
              fontWeight: FontWeight.w700,
              color: AppColors.statusWarning,
            ),
          );
        case GasAlertLevel.alarm:
          gasStatusWidget = const Text(
            'Stężenie gazu: 2',
            style: TextStyle(
              fontSize: _uniformTextSize,
              fontWeight: FontWeight.w700,
              color: AppColors.statusCritical,
            ),
          );
      }
    }

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        _buildNodeOnlineHeader(nodeName: 'Gas', isOnline: state.gasNodeOnline),
        const SizedBox(height: 4.0),
        gasStatusWidget,
      ],
    );
  }

  /// Buduje sekcje Zigbee ze stalym podzialem ekranu na pol: lewa kolumna 1-5, prawa kolumna 6-10.
  Widget _buildZigbeeSection(SystemState state) {
    final List<ZigbeeRelaySlot> visibleSlots = state.zigbeeRelaySlots
        .take(_maxDisplayedZigbeeSlots)
        .toList(growable: false);

    final List<ZigbeeRelaySlot> leftColumnSlots =
        visibleSlots.take(_zigbeeItemsPerColumn).toList(growable: false);
    final List<ZigbeeRelaySlot> rightColumnSlots =
        visibleSlots.skip(_zigbeeItemsPerColumn).toList(growable: false);

    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        _buildNodeOnlineHeader(nodeName: 'Zigbee', isOnline: state.zigbeeNodeOnline),
        const SizedBox(height: 6.0),
        if (!state.zigbeeNodeOnline)
          const Text(
            '--',
            style: TextStyle(
              fontSize: _uniformTextSize,
              fontWeight: FontWeight.w700,
              color: AppColors.statusOffline,
            ),
          )
        else if (visibleSlots.isEmpty)
          const Text(
            'Brak aktywnych urzadzen Zigbee',
            style: TextStyle(
              fontSize: _uniformTextSize,
              color: AppColors.textSecondary,
            ),
          )
        else
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: <Widget>[
              Expanded(
                child: Column(
                  children: leftColumnSlots
                      .map((ZigbeeRelaySlot slot) => _buildZigbeeSwitchRow(state, slot))
                      .toList(growable: false),
                ),
              ),
              const SizedBox(width: 12.0),
              Expanded(
                child: Column(
                  children: rightColumnSlots
                      .map((ZigbeeRelaySlot slot) => _buildZigbeeSwitchRow(state, slot))
                      .toList(growable: false),
                ),
              ),
            ],
          ),
      ],
    );
  }

  /// Buduje naglowek wezla ze stala szerokoscia etykiety wyrównujaca kolumne ONLINE/OFFLINE.
  Widget _buildNodeOnlineHeader({
    required String nodeName,
    required bool isOnline,
  }) {
    return Row(
      children: <Widget>[
        SizedBox(
          width: _nodeLabelColumnWidth,
          child: Text(
            '$nodeName:',
            style: const TextStyle(
              fontSize: _uniformTextSize,
              fontWeight: FontWeight.w700,
              color: AppColors.textPrimary,
            ),
          ),
        ),
        Text(
          isOnline ? 'ONLINE' : 'OFFLINE',
          style: TextStyle(
            fontSize: _uniformTextSize,
            fontWeight: FontWeight.w700,
            color: isOnline ? AppColors.statusNormal : AppColors.statusOffline,
          ),
        ),
      ],
    );
  }

  /// Buduje pojedynczy wiersz przelacznika ON/OFF z ujednolicona nazwa `Zigbee 1`..`Zigbee 10`.
  Widget _buildZigbeeSwitchRow(SystemState state, ZigbeeRelaySlot slot) {
    final bool controlsEnabled = state.isBrokerConnected && state.zigbeeNodeOnline;
    final String displayName = 'Zigbee ${slot.slotIndex + 1}';

    return Row(
      children: <Widget>[
        Expanded(
          child: Text(
            displayName,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: const TextStyle(
              fontSize: _uniformTextSize,
              fontWeight: FontWeight.w700,
              color: AppColors.textPrimary,
            ),
          ),
        ),
        Switch(
          value: slot.isPoweredOn,
          activeThumbColor: AppColors.primaryBrand,
          onChanged: controlsEnabled
              ? (bool nextValue) {
                  mqttService.sendZigbeeToggleCommand(
                    slotIndex: slot.slotIndex,
                    targetPowerState: nextValue,
                  );
                }
              : null,
        ),
      ],
    );
  }

  /// Formatuje znacznik czasu do postaci `GG:MM:SS`.
  String _formatClockTime(DateTime dateTime) {
    final String hours = dateTime.hour.toString().padLeft(2, '0');
    final String minutes = dateTime.minute.toString().padLeft(2, '0');
    final String seconds = dateTime.second.toString().padLeft(2, '0');
    return '$hours:$minutes:$seconds';
  }
}