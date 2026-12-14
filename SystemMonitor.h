#pragma once

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <memory>

#ifdef Q_OS_WIN
class ProcessorCounterReader;
#endif

/*!
 * \brief Lightweight system load provider (CPU + RAM + busiest processes).
 *
 * Uses GetSystemTimes()/GlobalMemoryStatusEx() on Windows and /proc/stat +
 * /proc/meminfo on Linux, so a single timer tick costs practically nothing
 * compared to parsing performance counters.
 * The timer is coarse and runs once per second by default.
 *
 * Processes are read with a single NtQuerySystemInformation call on Windows and
 * by walking /proc/<pid> on Linux; CPU time deltas are tracked per PID so a
 * process can be ranked by the load it caused since the previous sample. Names
 * are aggregated, because two instances of the same executable are shown as one
 * entry.
 */
class SystemMonitor : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(qreal cpuLoad READ cpuLoad NOTIFY cpuLoadChanged FINAL)
    Q_PROPERTY(qreal cpuFrequencyMhz READ cpuFrequencyMhz NOTIFY cpuFrequencyChanged FINAL)
    Q_PROPERTY(qreal cpuFrequencyCeilingMhz READ cpuFrequencyCeilingMhz NOTIFY cpuFrequencyCeilingChanged FINAL)
    Q_PROPERTY(qreal memoryLoad READ memoryLoad NOTIFY memoryLoadChanged FINAL)
    Q_PROPERTY(qreal memoryUsedGb READ memoryUsedGb NOTIFY memoryChanged FINAL)
    Q_PROPERTY(qreal memoryTotalGb READ memoryTotalGb NOTIFY memoryChanged FINAL)
    Q_PROPERTY(QVariantList topProcesses READ topProcesses NOTIFY topProcessesChanged FINAL)
    Q_PROPERTY(int updateInterval READ updateInterval WRITE setUpdateInterval NOTIFY updateIntervalChanged FINAL)

public:
    explicit SystemMonitor(QObject *parent = nullptr);
    ~SystemMonitor() override;

    qreal cpuLoad() const { return m_cpuLoad; }
    qreal cpuFrequencyMhz() const { return m_cpuFrequencyMhz; }
    qreal cpuFrequencyCeilingMhz() const { return m_cpuFrequencyCeilingMhz; }
    qreal memoryLoad() const { return m_memoryLoad; }
    qreal memoryUsedGb() const { return m_memoryUsedGb; }
    qreal memoryTotalGb() const { return m_memoryTotalGb; }
    QVariantList topProcesses() const { return m_topProcesses; }

    int updateInterval() const;
    void setUpdateInterval(int msec);

    //! Restores the ceiling learned in a previous run (persisted by QML).
    Q_INVOKABLE void seedFrequencyCeiling(qreal mhz);

signals:
    void cpuLoadChanged();
    void cpuFrequencyChanged();
    void cpuFrequencyCeilingChanged();
    void memoryLoadChanged();
    void memoryChanged();
    void topProcessesChanged();
    void updateIntervalChanged();

private:
    void sample();
    void updateTopProcesses(quint64 totalCpuDelta);

    QTimer m_timer;
    qreal m_cpuLoad = 0.0;
    qreal m_cpuFrequencyMhz = 0.0;
    // Highest clock ever observed on this machine. The power manager only
    // knows the base clock, so the real turbo ceiling has to be learned from
    // the live counter (the bar then spans base..turbo instead of a guess).
    qreal m_cpuFrequencyCeilingMhz = 0.0;
    // Candidate seen in the previous sample; a new ceiling has to repeat.
    qreal m_pendingCeilingMhz = 0.0;
    qreal m_fallbackFrequencyMhz = 0.0;
    qreal m_memoryLoad = 0.0;
    qreal m_memoryUsedGb = 0.0;
    qreal m_memoryTotalGb = 0.0;
    QVariantList m_topProcesses;
#ifdef Q_OS_WIN
    // ProcessorCounterReader is only defined on Windows, so the owning pointer
    // must not be compiled elsewhere (a unique_ptr of an incomplete type breaks
    // in the destructor and in the constructor's unwind path).
    std::unique_ptr<ProcessorCounterReader> m_perfReader;
#endif

    // Per-PID kernel + user time from the previous tick, used to derive the
    // CPU share the process used since then.
    QHash<quint32, quint64> m_prevProcessTimes;
    quint64 m_processCpuDelta = 0;
    int m_processTickCounter = 0;

    quint64 m_prevIdle = 0;
    quint64 m_prevTotal = 0;
    bool m_hasCpuSample = false;
    bool m_hasCpuValue = false;
};
