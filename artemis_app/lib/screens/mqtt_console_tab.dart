import 'dart:async';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import '../config/app_constants.dart';
import '../models/mqtt_transaction_log.dart';
import '../services/aws_iot_mqtt_service.dart';

/// Zakladka diagnostyczna prezentujaca na zywo strumien ramek JSON wymienianych
/// pomiedzy aplikacja mobilna a brokerem AWS IoT Core (tematy artemis/state oraz artemis/cmd).
class MqttConsoleTab extends StatelessWidget {
  /// Tworzy zakladke konsoli MQTT powiazana z serwisem [AwsIotMqttService].
  const MqttConsoleTab({
    super.key,
    required this.mqttService,
  });

  /// Serwis MQTT udostepniajacy bufor ostatnich transakcji TX/RX.
  final AwsIotMqttService mqttService;

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: mqttService,
      builder: (BuildContext context, Widget? child) {
        final List<MqttTransactionLog> logs = mqttService.transactionLogs;
        final bool isConnected = mqttService.currentState.isBrokerConnected;

        return Padding(
          padding: const EdgeInsets.all(AppDimensions.screenPadding),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: <Widget>[
                        const Text(
                          'Konsola MQTT',
                          style: TextStyle(
                            fontSize: 16.0,
                            fontWeight: FontWeight.w700,
                            color: AppColors.textPrimary,
                          ),
                        ),
                        Text.rich(
                          TextSpan(
                            style: const TextStyle(
                              fontSize: 13.0,
                              color: AppColors.textSecondary,
                            ),
                            children: <InlineSpan>[
                              const TextSpan(text: 'Zarejestrowane ramki: '),
                              TextSpan(
                                text:
                                    '${logs.length}/${ProtocolConstants.maxTransactionHistoryEntries}',
                                style: const TextStyle(
                                  fontWeight: FontWeight.w700,
                                  color: AppColors.textPrimary,
                                ),
                              ),
                            ],
                          ),
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(width: 8.0),
                  IconButton.filledTonal(
                    onPressed: logs.isEmpty ? null : mqttService.clearTransactionLogs,
                    tooltip: 'Wyczyść logi',
                    style: IconButton.styleFrom(
                      tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                      backgroundColor: AppColors.statusCritical.withAlpha(35),
                      foregroundColor: AppColors.statusCritical,
                    ),
                    icon: const Icon(Icons.delete_outline, size: 20.0),
                  ),
                  const SizedBox(width: 10.0),
                  FilledButton.tonalIcon(
                    onPressed: isConnected ? mqttService.sendSnapshotCommand : null,
                    style: FilledButton.styleFrom(
                      tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                    ),
                    icon: const Icon(Icons.sync, size: 18.0),
                    label: const Text('Snapshot', style: TextStyle(fontSize: 13.0)),
                  ),
                ],
              ),
              const SizedBox(height: AppDimensions.gridSpacing),
              Expanded(
                child: Container(
                  padding: const EdgeInsets.all(10.0),
                  decoration: BoxDecoration(
                    color: AppColors.consoleBackground,
                    borderRadius: BorderRadius.circular(AppDimensions.cardBorderRadius),
                    border: Border.all(
                      color: AppColors.cardBorderSubtle,
                      width: AppDimensions.cardBorderWidth,
                    ),
                  ),
                  child: logs.isEmpty
                      ? const Center(
                          child: Text(
                            'Brak zarejestrowanych pakietow MQTT w biezacej sesji.',
                            textAlign: TextAlign.center,
                            style: TextStyle(
                              fontFamily: 'monospace',
                              fontSize: 12.5,
                              color: AppColors.statusOffline,
                            ),
                          ),
                        )
                      : ListView.separated(
                          itemCount: logs.length,
                          separatorBuilder: (_, _) => const Divider(
                            color: Color(0xFF334155),
                            height: 14.0,
                          ),
                          itemBuilder: (BuildContext context, int index) {
                            return _buildTransactionEntry(context, logs[index]);
                          },
                        ),
                ),
              ),
            ],
          ),
        );
      },
    );
  }

  /// Buduje pojedynczy wpis transakcji TX lub RX wewnatrz terminala diagnostycznego.
  Widget _buildTransactionEntry(
    BuildContext context,
    MqttTransactionLog entry,
  ) {
    final bool isOutgoing = entry.direction == MqttTrafficDirection.outgoingCommand;
    final Color directionColor = isOutgoing
        ? AppColors.consoleOutgoingText
        : AppColors.consoleIncomingText;
    final String directionPrefix = isOutgoing ? 'TX ->' : 'RX <-';

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Row(
          children: <Widget>[
            Container(
              padding: const EdgeInsets.symmetric(horizontal: 6.0, vertical: 2.0),
              decoration: BoxDecoration(
                color: directionColor.withAlpha(35),
                borderRadius: BorderRadius.circular(4.0),
              ),
              child: Text(
                '$directionPrefix ${entry.topic}',
                style: TextStyle(
                  fontFamily: 'monospace',
                  fontSize: 11.0,
                  fontWeight: FontWeight.w700,
                  color: directionColor,
                ),
              ),
            ),
            const SizedBox(width: 8.0),
            Expanded(
              child: Text(
                '${_formatPreciseTimestamp(entry.timestamp)} (${entry.byteLength} B)',
                style: const TextStyle(
                  fontFamily: 'monospace',
                  fontSize: 10.5,
                  color: Color(0xFF94A3B8),
                ),
              ),
            ),
            InkWell(
              onTap: () => _copyPayloadToClipboard(context, entry.formattedPayload),
              child: const Padding(
                padding: EdgeInsets.all(4.0),
                child: Icon(
                  Icons.copy_all_outlined,
                  size: 16.0,
                  color: Color(0xFF94A3B8),
                ),
              ),
            ),
          ],
        ),
        const SizedBox(height: 4.0),
        SelectableText(
          entry.formattedPayload,
          style: TextStyle(
            fontFamily: 'monospace',
            fontSize: 11.5,
            height: 1.25,
            color: directionColor,
          ),
        ),
      ],
    );
  }

  /// Kopiuje sformatowany ladunek JSON do schowka systemowego i wyswietla potwierdzenie.
  void _copyPayloadToClipboard(BuildContext context, String payload) {
    unawaited(Clipboard.setData(ClipboardData(text: payload)));
    ScaffoldMessenger.of(context).showSnackBar(
      const SnackBar(
        content: Text('Skopiowano ladunek JSON do schowka.'),
        duration: Duration(seconds: 2),
      ),
    );
  }

  /// Formatuje znacznik czasu z dokladnoscia do milisekund (`GG:MM:SS.mmm`).
  String _formatPreciseTimestamp(DateTime dateTime) {
    final String hours = dateTime.hour.toString().padLeft(2, '0');
    final String minutes = dateTime.minute.toString().padLeft(2, '0');
    final String seconds = dateTime.second.toString().padLeft(2, '0');
    final String milliseconds = dateTime.millisecond.toString().padLeft(3, '0');
    return '$hours:$minutes:$seconds.$milliseconds';
  }
}