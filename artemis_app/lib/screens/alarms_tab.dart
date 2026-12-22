import 'dart:async';
import 'package:flutter/material.dart';
import '../config/app_constants.dart';
import '../models/alarm_event.dart';
import '../services/artemis_api_service.dart';
import '../services/aws_iot_mqtt_service.dart';

/// Zakladka wyswietlajaca chronologiczny rejestr incydentow alarmowych z endpointu GET /events
/// oraz umozliwiajaca wyczyszczenie bazy incydentow przyciskiem Clear.
class AlarmsTab extends StatefulWidget {
  /// Tworzy zakladke historii alarmow powiazana z klientem REST API oraz serwisem banerow MQTT.
  const AlarmsTab({
    super.key,
    required this.apiService,
    required this.mqttService,
    this.isActive = false,
  });

  /// Serwis komunikacji HTTPS pobierajacy zdarzenia z tabeli DynamoDB artemis_events.
  final ArtemisApiService apiService;

  /// Serwis MQTT udostepniajacy dolny neutralny baner powiadomien systemowych.
  final AwsIotMqttService mqttService;

  /// Flaga aktywnosci zakladki w kontenerze nawigacyjnym wyzwalajaca pobranie danych przy wejsciu.
  final bool isActive;

  @override
  State<AlarmsTab> createState() => _AlarmsTabState();
}

class _AlarmsTabState extends State<AlarmsTab> {
  static const int _maxDisplayedAlarmEvents = 100;

  List<AlarmEvent> _alarmEvents = const <AlarmEvent>[];
  bool _isLoading = false;
  String? _errorMessage;

  @override
  void initState() {
    super.initState();
    if (widget.isActive) {
      unawaited(_loadEvents());
    }
  }

  @override
  void didUpdateWidget(covariant AlarmsTab oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (!oldWidget.isActive && widget.isActive && !_isLoading) {
      unawaited(_loadEvents());
    }
  }

  /// Pobiera najnowsza liste maksymalnie 100 zdarzen alarmowych z AWS API Gateway.
  Future<void> _loadEvents() async {
    setState(() {
      _isLoading = true;
      _errorMessage = null;
    });

    try {
      final List<AlarmEvent> fetchedEvents = await widget.apiService.fetchAlarmEvents(
        limit: _maxDisplayedAlarmEvents,
      );
      if (!mounted) {
        return;
      }
      setState(() {
        _alarmEvents = fetchedEvents.take(_maxDisplayedAlarmEvents).toList(growable: false);
      });
    } on ArtemisApiException catch (error) {
      if (!mounted) {
        return;
      }
      setState(() {
        _errorMessage = error.message;
      });
    } finally {
      if (mounted) {
        setState(() {
          _isLoading = false;
        });
      }
    }
  }

  /// Wysyla zadanie HTTP DELETE do AWS DynamoDB i po potwierdzeniu czysci lokalna liste.
  Future<void> _clearEvents() async {
    setState(() {
      _isLoading = true;
      _errorMessage = null;
    });

    try {
      await widget.apiService.clearAlarmEvents();
      if (!mounted) {
        return;
      }
      setState(() {
        _alarmEvents = const <AlarmEvent>[];
      });
      widget.mqttService.showInfoBanner('Usunięto historię alarmów');
    } on ArtemisApiException catch (error) {
      if (!mounted) {
        return;
      }
      widget.mqttService.showInfoBanner(error.message);
    } finally {
      if (mounted) {
        setState(() {
          _isLoading = false;
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.all(AppDimensions.screenPadding),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: <Widget>[
              const Expanded(
                child: Text(
                  'Rejestr alarmów',
                  style: TextStyle(
                    fontSize: 16.0,
                    fontWeight: FontWeight.w700,
                    color: AppColors.textPrimary,
                  ),
                ),
              ),
              IconButton.filledTonal(
                onPressed: (_isLoading || _alarmEvents.isEmpty) ? null : _clearEvents,
                tooltip: 'Wyczyść rejestr',
                style: IconButton.styleFrom(
                  tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                  backgroundColor: AppColors.statusCritical.withAlpha(35),
                  foregroundColor: AppColors.statusCritical,
                ),
                icon: const Icon(Icons.delete_outline, size: 20.0),
              ),
              const SizedBox(width: 10.0),
              FilledButton.tonalIcon(
                onPressed: _isLoading ? null : _loadEvents,
                style: FilledButton.styleFrom(
                  tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                ),
                icon: const Icon(Icons.refresh, size: 18.0),
                label: const Text('Odśwież', style: TextStyle(fontSize: 13.0)),
              ),
            ],
          ),
          const SizedBox(height: AppDimensions.gridSpacing),
          Expanded(child: _buildBodyContent()),
        ],
      ),
    );
  }

  /// Buduje zawartosc listy z uwzglednieniem stanu ladowania, bledu sieciowego oraz braku wpisow.
  Widget _buildBodyContent() {
    if (_isLoading && _alarmEvents.isEmpty) {
      return const Center(child: CircularProgressIndicator());
    }

    if (_errorMessage != null && _alarmEvents.isEmpty) {
      return Center(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: <Widget>[
            const Icon(Icons.cloud_off, size: 42.0, color: AppColors.statusCritical),
            const SizedBox(height: 8.0),
            Text(
              _errorMessage!,
              textAlign: TextAlign.center,
              style: const TextStyle(color: AppColors.textSecondary),
            ),
            const SizedBox(height: 12.0),
            FilledButton(
              onPressed: _loadEvents,
              child: const Text('Sprobuj ponownie'),
            ),
          ],
        ),
      );
    }

    if (_alarmEvents.isEmpty) {
      return const Center(
        child: Text(
          'Brak zarejestrowanych incydentow alarmowych w bazie DynamoDB.',
          textAlign: TextAlign.center,
          style: TextStyle(color: AppColors.textSecondary),
        ),
      );
    }

    return RefreshIndicator(
      onRefresh: _loadEvents,
      child: ListView.separated(
        itemCount: _alarmEvents.length,
        separatorBuilder: (_, _) => const SizedBox(height: AppDimensions.gridSpacing),
        itemBuilder: (BuildContext context, int index) {
          return _buildEventCard(_alarmEvents[index]);
        },
      ),
    );
  }

  /// Buduje pojedyncza karte zdarzenia alarmowego z rozroznieniem krytycznosci.
  Widget _buildEventCard(AlarmEvent event) {
    final bool isCritical = event.severity == AlarmSeverity.critical;
    final Color accentColor = isCritical ? AppColors.statusCritical : AppColors.statusWarning;

    return Container(
      padding: const EdgeInsets.all(AppDimensions.cardPadding),
      decoration: BoxDecoration(
        color: AppColors.cardSurface,
        borderRadius: BorderRadius.circular(AppDimensions.cardBorderRadius),
        border: Border.all(
          color: isCritical ? AppColors.statusCritical : AppColors.cardBorderSubtle,
          width: isCritical ? 1.4 : AppDimensions.cardBorderWidth,
        ),
      ),
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: <Widget>[
          Icon(
            isCritical ? Icons.warning_amber_rounded : Icons.info_outline,
            color: accentColor,
            size: 26.0,
          ),
          const SizedBox(width: 10.0),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: <Widget>[
                Text(
                  event.title,
                  style: TextStyle(
                    fontSize: 13.5,
                    fontWeight: FontWeight.w700,
                    color: accentColor,
                  ),
                ),
                const SizedBox(height: 2.0),
                Text(
                  '${event.sourceZone} • ${_formatFullTimestamp(event.timestamp)}',
                  style: const TextStyle(
                    fontSize: 11.5,
                    fontWeight: FontWeight.w600,
                    color: AppColors.textSecondary,
                  ),
                ),
                const SizedBox(height: 4.0),
                Text(
                  event.description,
                  style: const TextStyle(
                    fontSize: 12.5,
                    color: AppColors.textPrimary,
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }

  /// Formatuje pelny znacznik daty i godziny do postaci `RRRR-MM-DD GG:MM:SS`.
  String _formatFullTimestamp(DateTime dateTime) {
    final String year = dateTime.year.toString().padLeft(4, '0');
    final String month = dateTime.month.toString().padLeft(2, '0');
    final String day = dateTime.day.toString().padLeft(2, '0');
    final String hours = dateTime.hour.toString().padLeft(2, '0');
    final String minutes = dateTime.minute.toString().padLeft(2, '0');
    final String seconds = dateTime.second.toString().padLeft(2, '0');
    return '$year-$month-$day $hours:$minutes:$seconds';
  }
}