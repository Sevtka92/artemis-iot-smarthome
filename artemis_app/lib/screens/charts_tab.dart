import 'dart:async';
import 'dart:math' as math;
import 'package:fl_chart/fl_chart.dart';
import 'package:flutter/material.dart';
import '../config/app_constants.dart';
import '../models/telemetry_sample.dart';
import '../services/artemis_api_service.dart';

/// Zakladka prezentujaca historyczne przebiegi temperatury oraz wilgotnosci (SHT40)
/// na ruchomej osi czasu zakotwiczonej z prawej strony na biezacej chwili.
class ChartsTab extends StatefulWidget {
  /// Tworzy zakladke wykresow powiazana z klientem REST API [ArtemisApiService].
  const ChartsTab({
    super.key,
    required this.apiService,
    this.isActive = false,
  });

  /// Serwis komunikacji HTTPS pobierajacy zagregowane serie czasowe z DynamoDB.
  final ArtemisApiService apiService;

  /// Flaga aktywnosci zakladki w kontenerze nawigacyjnym wyzwalajaca pobranie danych przy wejsciu.
  final bool isActive;

  @override
  State<ChartsTab> createState() => _ChartsTabState();
}

class _ChartsTabState extends State<ChartsTab> {
  static const double _chartCanvasHeight = 140.0;
  static const double _chartLineWidth = 2.2;
  static const double _chartDotRadius = 2.5;
  static const double _leftAxisReservedWidth = 38.0;
  static const double _bottomAxisReservedHeight = 22.0;
  static const double _verticalAxisPadding = 1.5;
  static const int _verticalDivisionsCount = 4;
  static const double _horizontalEdgeMarginRatio = 0.035;

  static const Duration _dayWindow = Duration(hours: 24);
  static const Duration _weekWindow = Duration(days: 7);
  static const Duration _monthWindow = Duration(days: 30);

  static const Duration _dayMaxGap = Duration(minutes: 90);
  static const Duration _weekMaxGap = Duration(hours: 9);
  static const Duration _monthMaxGap = Duration(hours: 36);

  String _selectedRange = ProtocolConstants.telemetryRangeDay;
  List<TelemetrySample> _samples = const <TelemetrySample>[];
  bool _isLoading = false;
  String? _errorMessage;

  @override
  void initState() {
    super.initState();
    if (widget.isActive) {
      unawaited(_loadTelemetry());
    }
  }

  @override
  void didUpdateWidget(covariant ChartsTab oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (!oldWidget.isActive && widget.isActive && !_isLoading) {
      unawaited(_loadTelemetry());
    }
  }

  /// Pobiera serie probek pomiarowych dla aktualnie wybranego przedzialu czasowego.
  Future<void> _loadTelemetry({bool forceRefresh = false}) async {
    setState(() {
      _isLoading = true;
      _errorMessage = null;
    });

    try {
      final List<TelemetrySample> fetchedSamples =
          await widget.apiService.fetchTelemetryHistory(
        rangeKey: _selectedRange,
        forceRefresh: forceRefresh,
      );
      if (!mounted) {
        return;
      }
      final List<TelemetrySample> sortedSamples = List<TelemetrySample>.of(fetchedSamples)
        ..sort((TelemetrySample a, TelemetrySample b) => a.timestamp.compareTo(b.timestamp));
      setState(() {
        _samples = sortedSamples;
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

  /// Zmienia aktywny zakres czasowy (`24h`, `7d`, `30d`) i zleca pobranie danych.
  void _handleRangeSelection(Set<String> newSelection) {
    if (newSelection.isEmpty) {
      return;
    }
    final String nextRange = newSelection.first;
    if (nextRange == _selectedRange) {
      return;
    }
    setState(() {
      _selectedRange = nextRange;
    });
    unawaited(_loadTelemetry());
  }

  /// Zwraca dlugosc okna czasowego dla aktualnie wybranego zakresu.
  Duration _resolveWindowDuration() {
    switch (_selectedRange) {
      case ProtocolConstants.telemetryRangeWeek:
        return _weekWindow;
      case ProtocolConstants.telemetryRangeMonth:
        return _monthWindow;
      case ProtocolConstants.telemetryRangeDay:
      default:
        return _dayWindow;
    }
  }

  /// Zwraca maksymalny dopuszczalny odstep miedzy kubelkami przed przerwaniem ciaglosci linii.
  Duration _resolveMaxAllowedGap() {
    switch (_selectedRange) {
      case ProtocolConstants.telemetryRangeWeek:
        return _weekMaxGap;
      case ProtocolConstants.telemetryRangeMonth:
        return _monthMaxGap;
      case ProtocolConstants.telemetryRangeDay:
      default:
        return _dayMaxGap;
    }
  }

  /// Wyznacza prawa granice osi czasu wyrownana do pelnej minuty (24h) lub pelnej godziny (7d/30d).
  DateTime _resolveAlignedAnchorEnd() {
    final DateTime now = DateTime.now();
    if (_selectedRange == ProtocolConstants.telemetryRangeDay) {
      return DateTime(now.year, now.month, now.day, now.hour, now.minute);
    }
    return DateTime(now.year, now.month, now.day, now.hour);
  }

  /// Zwraca bazowy krok siatki osi X (1 min dla 24h, 1 h dla 7d i 30d) umozliwiajacy trafienie w pelne godziny.
  double _resolveHorizontalTickIntervalMs() {
    if (_selectedRange == ProtocolConstants.telemetryRangeDay) {
      return Duration.millisecondsPerMinute.toDouble();
    }
    return Duration.millisecondsPerHour.toDouble();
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
                  'Historia telemetrii',
                  style: TextStyle(
                    fontSize: 16.0,
                    fontWeight: FontWeight.w700,
                    color: AppColors.textPrimary,
                  ),
                ),
              ),
              FilledButton.tonalIcon(
                onPressed: _isLoading
                    ? null
                    : () => _loadTelemetry(forceRefresh: true),
                style: FilledButton.styleFrom(
                  tapTargetSize: MaterialTapTargetSize.shrinkWrap,
                ),
                icon: const Icon(Icons.refresh, size: 18.0),
                label: const Text('Odśwież', style: TextStyle(fontSize: 13.0)),
              ),
            ],
          ),
          const SizedBox(height: AppDimensions.gridSpacing),
          SegmentedButton<String>(
            segments: const <ButtonSegment<String>>[
              ButtonSegment<String>(
                value: ProtocolConstants.telemetryRangeDay,
                label: Text('24 godziny'),
              ),
              ButtonSegment<String>(
                value: ProtocolConstants.telemetryRangeWeek,
                label: Text('7 dni'),
              ),
              ButtonSegment<String>(
                value: ProtocolConstants.telemetryRangeMonth,
                label: Text('30 dni'),
              ),
            ],
            selected: <String>{_selectedRange},
            onSelectionChanged: _isLoading ? null : _handleRangeSelection,
          ),
          const SizedBox(height: 8.0),
          Expanded(child: _buildChartsBody()),
        ],
      ),
    );
  }

  /// Buduje obszar obu wykresow z uwzglednieniem stanu ladowania, bledu oraz pustej serii danych.
  Widget _buildChartsBody() {
    if (_isLoading && _samples.isEmpty) {
      return const Center(child: CircularProgressIndicator());
    }

    if (_errorMessage != null && _samples.isEmpty) {
      return Center(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: <Widget>[
            const Icon(Icons.cloud_off, size: 38.0, color: AppColors.statusCritical),
            const SizedBox(height: 8.0),
            Text(
              _errorMessage!,
              textAlign: TextAlign.center,
              style: const TextStyle(color: AppColors.textSecondary),
            ),
            const SizedBox(height: 10.0),
            FilledButton(
              onPressed: () => _loadTelemetry(forceRefresh: true),
              child: const Text('Sprobuj ponownie'),
            ),
          ],
        ),
      );
    }

    if (_samples.isEmpty) {
      return const Center(
        child: Text(
          'Brak probek telemetrycznych w wybranym przedziale czasowym.',
          textAlign: TextAlign.center,
          style: TextStyle(color: AppColors.textSecondary),
        ),
      );
    }

    final DateTime anchorEnd = _resolveAlignedAnchorEnd();
    final DateTime windowStart = anchorEnd.subtract(_resolveWindowDuration());

    return RefreshIndicator(
      onRefresh: () => _loadTelemetry(forceRefresh: true),
      child: ListView(
        children: <Widget>[
          _buildSingleChartCard(
            title: 'Temperatura powietrza (°C)',
            unitSuffix: '°C',
            lineColor: AppColors.statusCritical,
            windowStart: windowStart,
            windowEnd: anchorEnd,
            valueExtractor: (TelemetrySample sample) => sample.temperatureCelsius,
          ),
          const SizedBox(height: 8.0),
          _buildSingleChartCard(
            title: 'Wilgotnosc wzgledna (%)',
            unitSuffix: '%',
            lineColor: AppColors.primaryBrand,
            windowStart: windowStart,
            windowEnd: anchorEnd,
            valueExtractor: (TelemetrySample sample) => sample.humidityPercent,
          ),
        ],
      ),
    );
  }

  /// Buduje pojedynczy wykres z osia czasu zakotwiczona z prawej strony na [windowEnd],
  /// widocznymi punktami dla izolowanych pomiarow oraz przerywaniem linii przy lukach w zasilaniu.
  Widget _buildSingleChartCard({
    required String title,
    required String unitSuffix,
    required Color lineColor,
    required DateTime windowStart,
    required DateTime windowEnd,
    required double Function(TelemetrySample sample) valueExtractor,
  }) {
    final double minX = windowStart.millisecondsSinceEpoch.toDouble();
    final double maxX = windowEnd.millisecondsSinceEpoch.toDouble();
    final Duration maxAllowedGap = _resolveMaxAllowedGap();

    final List<FlSpot> spots = <FlSpot>[];
    double minimumValue = double.infinity;
    double maximumValue = double.negativeInfinity;
    DateTime? previousTimestamp;

    // Mapowanie zagregowanych kubelkow na os czasu z wstawianiem nullSpot przy lukach pomiarowych
    for (final TelemetrySample sample in _samples) {
      if (sample.timestamp.isBefore(windowStart)) {
        continue;
      }
      if (previousTimestamp != null &&
          sample.timestamp.difference(previousTimestamp) > maxAllowedGap) {
        spots.add(FlSpot.nullSpot);
      }
      final double xEpoch = sample.timestamp.millisecondsSinceEpoch.toDouble();
      final double yValue = valueExtractor(sample);
      spots.add(FlSpot(xEpoch, yValue));
      minimumValue = math.min(minimumValue, yValue);
      maximumValue = math.max(maximumValue, yValue);
      previousTimestamp = sample.timestamp;
    }

    final double latestValue = valueExtractor(_samples.last);
    final double safeMinY =
        minimumValue.isFinite ? (minimumValue - _verticalAxisPadding).floorToDouble() : 0.0;
    final double rawMaxY =
        maximumValue.isFinite ? (maximumValue + _verticalAxisPadding).ceilToDouble() : 100.0;
    final double safeMaxY = rawMaxY <= safeMinY ? safeMinY + 2.0 : rawMaxY;
    final double verticalInterval = (safeMaxY - safeMinY) / _verticalDivisionsCount;
    final double horizontalInterval = _resolveHorizontalTickIntervalMs();

    return Container(
      padding: const EdgeInsets.all(10.0),
      decoration: BoxDecoration(
        color: AppColors.cardSurface,
        borderRadius: BorderRadius.circular(AppDimensions.cardBorderRadius),
        border: Border.all(
          color: AppColors.cardBorderSubtle,
          width: AppDimensions.cardBorderWidth,
        ),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Row(
            children: <Widget>[
              Expanded(
                child: Text(
                  title,
                  style: const TextStyle(
                    fontSize: 13.0,
                    fontWeight: FontWeight.w700,
                    color: AppColors.textPrimary,
                  ),
                ),
              ),
              Text(
                'Ostatni: ${latestValue.toStringAsFixed(1)} $unitSuffix',
                style: TextStyle(
                  fontSize: 12.0,
                  fontWeight: FontWeight.w700,
                  color: lineColor,
                ),
              ),
            ],
          ),
          const SizedBox(height: 8.0),
          SizedBox(
            height: _chartCanvasHeight,
            child: LineChart(
              LineChartData(
                minX: minX,
                maxX: maxX,
                minY: safeMinY,
                maxY: safeMaxY,
                clipData: const FlClipData.all(),
                lineTouchData: const LineTouchData(enabled: true),
                gridData: FlGridData(
                  show: true,
                  drawVerticalLine: false,
                  horizontalInterval: verticalInterval,
                ),
                borderData: FlBorderData(
                  show: true,
                  border: const Border(
                    left: BorderSide(color: AppColors.cardBorderSubtle),
                    bottom: BorderSide(color: AppColors.cardBorderSubtle),
                  ),
                ),
                titlesData: FlTitlesData(
                  topTitles: const AxisTitles(
                    sideTitles: SideTitles(showTitles: false),
                  ),
                  rightTitles: const AxisTitles(
                    sideTitles: SideTitles(showTitles: false),
                  ),
                  leftTitles: AxisTitles(
                    sideTitles: SideTitles(
                      showTitles: true,
                      reservedSize: _leftAxisReservedWidth,
                      interval: verticalInterval,
                      getTitlesWidget: (double value, TitleMeta meta) {
                        return Padding(
                          padding: const EdgeInsets.only(right: 6.0),
                          child: Text(
                            value.toStringAsFixed(0),
                            textAlign: TextAlign.right,
                            style: const TextStyle(
                              fontSize: 10.0,
                              color: AppColors.textSecondary,
                            ),
                          ),
                        );
                      },
                    ),
                  ),
                  bottomTitles: AxisTitles(
                    sideTitles: SideTitles(
                      showTitles: true,
                      reservedSize: _bottomAxisReservedHeight,
                      interval: horizontalInterval,
                      getTitlesWidget: (double value, TitleMeta meta) {
                        final String? label = _resolveBottomAxisLabel(
                          value: value,
                          minX: meta.min,
                          maxX: meta.max,
                        );
                        if (label == null) {
                          return const SizedBox.shrink();
                        }
                        return Padding(
                          padding: const EdgeInsets.only(top: 5.0),
                          child: Text(
                            label,
                            style: const TextStyle(
                              fontSize: 10.0,
                              color: AppColors.textSecondary,
                            ),
                          ),
                        );
                      },
                    ),
                  ),
                ),
                lineBarsData: <LineChartBarData>[
                  LineChartBarData(
                    spots: spots,
                    isCurved: false,
                    color: lineColor,
                    barWidth: _chartLineWidth,
                    dotData: FlDotData(
                      show: true,
                      getDotPainter: (
                        FlSpot spot,
                        double xPercentage,
                        LineChartBarData bar,
                        int index,
                      ) {
                        return FlDotCirclePainter(
                          radius: _chartDotRadius,
                          color: lineColor,
                          strokeWidth: 0.0,
                        );
                      },
                    ),
                    belowBarData: BarAreaData(
                      show: true,
                      color: lineColor.withAlpha(30),
                    ),
                  ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }

  /// Filtruje znaczniki osi X do pelnych godzin (co 6 h) lub polnocy (DD.MM)
  /// z pominięciem etykiet zbyt bliskich lewej i prawej krawedzi wykresu.
  String? _resolveBottomAxisLabel({
    required double value,
    required double minX,
    required double maxX,
  }) {
    final double edgeMargin = (maxX - minX) * _horizontalEdgeMarginRatio;
    if (value <= minX + edgeMargin || value >= maxX - edgeMargin) {
      return null;
    }

    final DateTime tickDate = DateTime.fromMillisecondsSinceEpoch(value.round());

    if (_selectedRange == ProtocolConstants.telemetryRangeDay) {
      if (tickDate.minute != 0 || tickDate.hour % 6 != 0) {
        return null;
      }
      final String hours = tickDate.hour.toString().padLeft(2, '0');
      return '$hours:00';
    }

    if (tickDate.hour != 0 || tickDate.minute != 0) {
      return null;
    }

    if (_selectedRange == ProtocolConstants.telemetryRangeMonth && tickDate.day % 5 != 0) {
      return null;
    }

    final String day = tickDate.day.toString().padLeft(2, '0');
    final String month = tickDate.month.toString().padLeft(2, '0');
    return '$day.$month';
  }
}