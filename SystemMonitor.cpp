#include "SystemMonitor.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QVarLengthArray>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#    include <pdh.h>
#    include <pdhmsg.h>
#    include <powrprof.h>
#    include <windows.h>
#elif defined(Q_OS_LINUX)
#    include <unistd.h>
#endif

namespace {

// ---------------------------------------------------------------------------
// Platform independent view of the data the widget needs. Every backend below
// fills these structures, so sample() and updateTopProcesses() contain no
// platform specific code.
// ---------------------------------------------------------------------------

// CPU times of the whole machine, in whatever unit the OS counts in (100 ns
// ticks on Windows, USER_HZ jiffies on Linux). Only the deltas between two
// samples are used, so the unit itself does not matter.
struct CpuTimes {
    quint64 idle = 0;  // time spent doing nothing
    quint64 total = 0; // time spent in total, idle included
};

struct MemoryInfo {
    quint64 total = 0;     // physical memory installed, bytes
    quint64 available = 0; // memory the system can hand out without paging
};

struct ProcessEntry {
    quint32 pid = 0;
    quint64 cpuTicks = 0;    // kernel + user time, same unit as CpuTimes
    quint64 memoryBytes = 0; // resident memory used by the process
    QString name;
};

bool readCpuTimes(CpuTimes &times);
bool readMemoryInfo(MemoryInfo &info);
//! Clock the cores currently run at, averaged over the package.
qreal readCpuFrequencyMhz();
//! Nominal (non-turbo) clock reported by the OS, 0 if unknown.
qreal readCpuBaseFrequencyMhz();
bool readProcessEntries(QList<ProcessEntry> &entries, QByteArray &buffer);

// A process row is laid out as two fixed columns so the numbers line up from
// row to row: the CPU share in cores (100 % = one fully loaded core, the way
// top/htop count it) and the memory footprint.
QString formatProcessCpu(qreal cpuCores)
{
    const int percent = int(std::lround(qBound<qreal>(0.0, cpuCores, 1000.0) * 100.0));
    return QString::number(percent) + QLatin1Char('%');
}

//! На сколько умножить «долю от всей машины», чтобы получить шкалу «100 % = одно ядро».
/*!
 * Загрузку процесса принято показывать в ядрах (top/htop и большинство
 * мониторов). Доля от всей машины на многоядерном хосте почти у всех процессов
 * меньше 0,5 % и после округления до целых превращается в «0%», поэтому колонка
 * пересчитывается по числу доступных ядер — и в Windows, и в Linux.
 */
qreal processCpuDisplayScale()
{
#ifdef Q_OS_WIN
    const DWORD count = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return count > 0 ? qreal(count) : 1.0;
#elif defined(Q_OS_LINUX)
    const long count = ::sysconf(_SC_NPROCESSORS_ONLN);
    return count > 0 ? qreal(count) : 1.0;
#else
    return 1.0;
#endif
}

QString formatProcessMemory(quint64 memoryBytes)
{
    const qreal megabytes = qreal(memoryBytes) / (1024.0 * 1024.0);

    QString memory;
    if (megabytes >= 10.0 * 1024.0)
        memory = QString::number(megabytes / 1024.0, 'f', 0) + QStringLiteral(" GB");
    else if (megabytes >= 1024.0)
        memory = QString::number(megabytes / 1024.0, 'f', 1) + QStringLiteral(" GB");
    else if (megabytes >= 10.0)
        memory = QString::number(megabytes, 'f', 0) + QStringLiteral(" MB");
    else if (megabytes >= 1.0)
        memory = QString::number(megabytes, 'f', 1) + QStringLiteral(" MB");
    else
        // System processes have a private working set of a few hundred KB;
        // rounding those to whole megabytes printed a misleading "0 MB".
        memory = QString::number(qMax<qint64>(1, qRound64(qreal(memoryBytes) / 1024.0))) + QStringLiteral(" KB");

    return memory;
}

#ifdef Q_OS_WIN
quint64 fileTimeToUInt64(const FILETIME &ft)
{
    return (quint64(ft.dwHighDateTime) << 32) | quint64(ft.dwLowDateTime);
}

// Same layout as PROCESSOR_POWER_INFORMATION from the Windows SDK. The MinGW
// headers used here only ship it with the DDK, so declare it locally.
struct ProcessorPowerInformation {
    ULONG Number;
    ULONG MaxMhz;
    ULONG CurrentMhz;
    ULONG MhzLimit;
    ULONG MaxIdleState;
    ULONG CurrentIdleState;
};

// Reports the clock the CPU cores are currently running at, as exposed by the
// Windows power manager (P-state). Also covers systems without perf counters.
qreal queryCpuFrequencyMhz()
{
    const DWORD processorCount = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (processorCount == 0)
        return 0.0;

    const int count = int(processorCount);
    QVarLengthArray<ProcessorPowerInformation, 64> info(count);
    const LONG status = CallNtPowerInformation(ProcessorInformation, nullptr, 0, info.data(),
                                               ULONG(processorCount * sizeof(ProcessorPowerInformation)));
    if (status != 0)
        return 0.0;

    quint64 sum = 0;
    for (DWORD i = 0; i < processorCount; ++i)
        sum += info[int(i)].CurrentMhz;
    return qreal(sum) / qreal(processorCount);
}

// Last-resort fallback: the nominal clock stored by the OS for CPU 0.
qreal registryBaseFrequencyMhz()
{
    DWORD mhz = 0;
    DWORD size = sizeof(mhz);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz",
                     RRF_RT_REG_DWORD, nullptr, &mhz, &size) != ERROR_SUCCESS)
        return 0.0;
    return qreal(mhz);
}

// Highest clock the OS considers "100 % performance" (no turbo headroom).
qreal queryMaxFrequencyMhz()
{
    const DWORD processorCount = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (processorCount == 0)
        return 0.0;

    const int count = int(processorCount);
    QVarLengthArray<ProcessorPowerInformation, 64> info(count);
    if (CallNtPowerInformation(ProcessorInformation, nullptr, 0, info.data(),
                               ULONG(processorCount * sizeof(ProcessorPowerInformation))) != 0)
        return 0.0;

    qreal maxMhz = 0.0;
    for (DWORD i = 0; i < processorCount; ++i)
        maxMhz = qMax(maxMhz, qreal(info[int(i)].MaxMhz));
    return maxMhz;
}

// ---------------------------------------------------------------------------
// Process enumeration.
//
// NtQuerySystemInformation(SystemProcessInformation) returns CPU times and
// working sets for every process in one call. Walking Toolhelp and opening
// each process instead costs ~30 ms per tick here, i.e. more than this whole
// widget is supposed to use.
// ---------------------------------------------------------------------------

constexpr NTSTATUS kStatusInfoLengthMismatch = NTSTATUS(0xC0000004);
constexpr ULONG kSystemProcessInformation = 5;

// Prefix of SYSTEM_PROCESS_INFORMATION from the WDK; only the fields up to the
// working set are needed, but the layout must match the system structure
// exactly because entries are walked by NextEntryOffset.
struct SystemProcessInformation {
    ULONG NextEntryOffset;
    ULONG NumberOfThreads;
    LARGE_INTEGER WorkingSetPrivateSize;
    ULONG HardFaultCount;
    ULONG NumberOfThreadsHighWatermark;
    ULONGLONG CycleTime;
    LARGE_INTEGER CreateTime;
    LARGE_INTEGER UserTime;
    LARGE_INTEGER KernelTime;
    USHORT ImageNameLength;
    USHORT ImageNameMaximumLength;
    wchar_t *ImageNameBuffer;
    LONG BasePriority;
    HANDLE UniqueProcessId;
    HANDLE InheritedFromUniqueProcessId;
    ULONG HandleCount;
    ULONG SessionId;
    ULONG_PTR UniqueProcessKey;
    SIZE_T PeakVirtualSize;
    SIZE_T VirtualSize;
    ULONG PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
};

using NtQuerySystemInformationFn = NTSTATUS(NTAPI *)(ULONG, PVOID, ULONG, PULONG);

NtQuerySystemInformationFn ntQuerySystemInformation()
{
    static const auto function = reinterpret_cast<NtQuerySystemInformationFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    return function;
}

// Fills \a buffer with all process entries. Returns false if the query is not
// available on this system.
bool queryProcessInformation(QByteArray &buffer)
{
    const NtQuerySystemInformationFn query = ntQuerySystemInformation();
    if (!query)
        return false;

    constexpr ULONG kInitialSize = 256 * 1024;
    ULONG size = buffer.size() > qsizetype(kInitialSize) ? ULONG(buffer.size()) : kInitialSize;
    for (int attempt = 0; attempt < 8; ++attempt) {
        buffer.resize(qsizetype(size));

        ULONG needed = 0;
        const NTSTATUS status = query(kSystemProcessInformation, buffer.data(), size, &needed);
        if (status == kStatusInfoLengthMismatch || needed > size) {
            size = qMax(needed, size * 2) + 64 * 1024;
            continue;
        }
        return status == 0;
    }
    return false;
}

// Windows backend ----------------------------------------------------------

bool readCpuTimesAllGroups(WORD groupCount, CpuTimes &times)
{
    using QueryByGroup = NTSTATUS(NTAPI *)(ULONG, PVOID, ULONG, PVOID, ULONG, PULONG);
    static const auto queryByGroup = reinterpret_cast<QueryByGroup>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformationEx"));
    if (!queryByGroup)
        return false;

    // SystemProcessorPerformanceInformation has one fixed-size entry per logical CPU.
    struct ProcessorTimes {
        LARGE_INTEGER idle;
        LARGE_INTEGER kernel;
        LARGE_INTEGER user;
        LARGE_INTEGER reserved[2];
        ULONG reservedCount;
    };
    static_assert(sizeof(ProcessorTimes) == 48);
    constexpr ULONG kSystemProcessorPerformanceInformation = 8;

    CpuTimes sum;
    for (WORD group = 0; group < groupCount; ++group) {
        const DWORD count = GetActiveProcessorCount(group);
        if (count == 0)
            return false;

        QVarLengthArray<ProcessorTimes, 64> counters(count);
        const ULONG size = ULONG(count * sizeof(ProcessorTimes));
        ULONG returnedSize = 0;
        if (queryByGroup(kSystemProcessorPerformanceInformation, &group, sizeof(group),
                         counters.data(), size, &returnedSize) != 0 || returnedSize == 0
            || returnedSize > size || returnedSize % sizeof(ProcessorTimes) != 0)
            return false;

        const int returnedCount = int(returnedSize / sizeof(ProcessorTimes));
        for (int i = 0; i < returnedCount; ++i) {
            const ProcessorTimes &cpu = counters[i];
            sum.idle += quint64(cpu.idle.QuadPart);
            // As with GetSystemTimes, kernel time includes idle time.
            sum.total += quint64(cpu.kernel.QuadPart) + quint64(cpu.user.QuadPart);
        }
    }
    times = sum;
    return true;
}

bool readCpuTimes(CpuTimes &times)
{
    const WORD groupCount = GetActiveProcessorGroupCount();
    if (groupCount != 1)
        return groupCount > 1 && readCpuTimesAllGroups(groupCount, times);

    FILETIME idleTime{};
    FILETIME kernelTime{};
    FILETIME userTime{};
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime))
        return false;

    // Kernel time already includes idle time, so total = kernel + user.
    times.idle = fileTimeToUInt64(idleTime);
    times.total = fileTimeToUInt64(kernelTime) + fileTimeToUInt64(userTime);
    return true;
}

bool readMemoryInfo(MemoryInfo &info)
{
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (!GlobalMemoryStatusEx(&memory))
        return false;

    info.total = quint64(memory.ullTotalPhys);
    info.available = quint64(memory.ullAvailPhys);
    return true;
}

qreal readCpuFrequencyMhz()
{
    return queryCpuFrequencyMhz();
}

qreal readCpuBaseFrequencyMhz()
{
    return registryBaseFrequencyMhz();
}

// Fills \a entries with one raw row per process. CPU times have to be compared
// with the previous sample, which happens in updateTopProcesses() so both
// platforms share that logic.
bool readProcessEntries(QList<ProcessEntry> &entries, QByteArray &buffer)
{
    if (!queryProcessInformation(buffer))
        return false;

    const auto *entry = reinterpret_cast<const SystemProcessInformation *>(buffer.constData());
    for (;;) {
        ProcessEntry item;
        item.pid = quint32(reinterpret_cast<quintptr>(entry->UniqueProcessId));
        item.cpuTicks = quint64(entry->KernelTime.QuadPart) + quint64(entry->UserTime.QuadPart);
        item.name = entry->ImageNameBuffer && entry->ImageNameLength > 0
                        ? QString::fromWCharArray(entry->ImageNameBuffer, entry->ImageNameLength / sizeof(wchar_t))
                        : QStringLiteral("System");
        // Private working set, i.e. the number Task Manager shows in its
        // "Memory" column. WorkingSetSize would also count shared pages
        // (DLLs, shared sections) and therefore reads much higher than the
        // value the user can compare against.
        const quint64 privateBytes = quint64(entry->WorkingSetPrivateSize.QuadPart);
        item.memoryBytes = privateBytes > 0 ? privateBytes : quint64(entry->WorkingSetSize);
        entries.append(item);

        if (entry->NextEntryOffset == 0)
            break;
        entry = reinterpret_cast<const SystemProcessInformation *>(reinterpret_cast<const char *>(entry) +
                                                                   entry->NextEntryOffset);
    }
    return true;
}

#elif defined(Q_OS_LINUX)

// Linux backend ------------------------------------------------------------
//
// Everything is read from procfs/sysfs: /proc/stat for the CPU counters,
// /proc/meminfo for the memory, /proc/<pid>/{stat,statm} for the processes and
// the cpufreq sysfs files for the clock. No extra libraries are needed.

QByteArray readSmallFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

//! Value of a "Key:   1234 kB" line of /proc/meminfo.
bool readMeminfoKb(const QByteArray &content, const char *key, quint64 &valueKb)
{
    const int position = content.indexOf(QByteArray(key) + ':');
    if (position < 0)
        return false;

    const int lineEnd = content.indexOf('\n', position);
    const QByteArray tail = content.mid(position, lineEnd < 0 ? -1 : lineEnd - position);
    bool ok = false;
    const quint64 value = tail.mid(tail.indexOf(':') + 1).simplified().split(' ').first().toULongLong(&ok);
    if (!ok)
        return false;

    valueKb = value;
    return true;
}

//! Entries of /sys/devices/system/cpu that describe cores (cpu0, cpu1, ...).
QStringList cpuDirectories()
{
    const QDir cpuDir(QStringLiteral("/sys/devices/system/cpu"));
    return cpuDir.entryList({QStringLiteral("cpu[0-9]*")}, QDir::Dirs | QDir::NoDotAndDotDot);
}

bool readCpuTimes(CpuTimes &times)
{
    const QByteArray content = readSmallFile(QStringLiteral("/proc/stat"));
    if (content.isEmpty())
        return false;

    // "cpu  user nice system idle iowait irq softirq steal guest guest_nice".
    // guest/guest_nice are already accounted in user/nice, so they are ignored.
    const QByteArray line = content.left(content.indexOf('\n'));
    const QList<QByteArray> fields = line.simplified().split(' ');
    if (fields.size() < 5 || fields.first() != QByteArrayLiteral("cpu"))
        return false;

    quint64 counters[8] = {};
    const int count = qMin<int>(fields.size() - 1, 8);
    for (int i = 0; i < count; ++i) {
        bool ok = false;
        counters[i] = fields.at(i + 1).toULongLong(&ok);
        if (!ok)
            return false;
    }

    quint64 total = 0;
    for (int i = 0; i < count; ++i)
        total += counters[i];

    // Waiting for I/O is not work either, so it counts as idle time.
    times.idle = counters[3] + counters[4];
    times.total = total;
    return times.total > 0;
}

bool readMemoryInfo(MemoryInfo &info)
{
    const QByteArray content = readSmallFile(QStringLiteral("/proc/meminfo"));
    if (content.isEmpty())
        return false;

    quint64 totalKb = 0;
    quint64 availableKb = 0;
    if (!readMeminfoKb(content, "MemTotal", totalKb) || totalKb == 0)
        return false;

    if (!readMeminfoKb(content, "MemAvailable", availableKb)) {
        // Kernels before 3.14 have no MemAvailable; approximate it the way the
        // kernel itself does.
        quint64 freeKb = 0;
        quint64 buffersKb = 0;
        quint64 cachedKb = 0;
        readMeminfoKb(content, "MemFree", freeKb);
        readMeminfoKb(content, "Buffers", buffersKb);
        readMeminfoKb(content, "Cached", cachedKb);
        availableKb = freeKb + buffersKb + cachedKb;
    }

    info.total = totalKb * 1024;
    info.available = qMin(availableKb, totalKb) * 1024;
    return true;
}

qreal readCpuFrequencyMhz()
{
    const QDir cpuDir(QStringLiteral("/sys/devices/system/cpu"));
    quint64 sumKhz = 0;
    int count = 0;
    const QStringList cpus = cpuDirectories();
    for (const QString &cpu : cpus) {
        const QByteArray value =
            readSmallFile(cpuDir.filePath(cpu + QStringLiteral("/cpufreq/scaling_cur_freq"))).trimmed();
        bool ok = false;
        const quint64 khz = value.toULongLong(&ok);
        if (ok && khz > 0) {
            sumKhz += khz;
            ++count;
        }
    }
    if (count > 0)
        return qreal(sumKhz) / qreal(count) / 1000.0;

    // Fallback for machines without cpufreq: the static "cpu MHz" lines.
    const QByteArray content = readSmallFile(QStringLiteral("/proc/cpuinfo"));
    qreal sumMhz = 0.0;
    int lines = 0;
    for (const QByteArray &line : content.split('\n')) {
        if (!line.startsWith("cpu MHz"))
            continue;
        bool ok = false;
        const qreal mhz = line.mid(line.indexOf(':') + 1).trimmed().toDouble(&ok);
        if (ok && mhz > 0.0) {
            sumMhz += mhz;
            ++lines;
        }
    }
    return lines > 0 ? sumMhz / qreal(lines) : 0.0;
}

qreal readCpuBaseFrequencyMhz()
{
    const QDir cpuDir(QStringLiteral("/sys/devices/system/cpu"));
    quint64 maxKhz = 0;
    const QStringList cpus = cpuDirectories();
    for (const QString &cpu : cpus) {
        bool ok = false;
        const quint64 khz = readSmallFile(cpuDir.filePath(cpu + QStringLiteral("/cpufreq/cpuinfo_max_freq")))
                                .trimmed()
                                .toULongLong(&ok);
        if (ok)
            maxKhz = qMax(maxKhz, khz);
    }
    return qreal(maxKhz) / 1000.0;
}

bool readProcessEntries(QList<ProcessEntry> &entries, QByteArray &buffer)
{
    Q_UNUSED(buffer);

    const long pageSize = ::sysconf(_SC_PAGESIZE);
    const quint64 pageBytes = pageSize > 0 ? quint64(pageSize) : quint64(4096);

    const QDir procDir(QStringLiteral("/proc"));
    const QStringList entriesInProc = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &pidEntry : entriesInProc) {
        bool pidOk = false;
        const quint32 pid = pidEntry.toUInt(&pidOk);
        if (!pidOk)
            continue;

        const QString basePath = procDir.filePath(pidEntry);
        const QByteArray stat = readSmallFile(basePath + QStringLiteral("/stat"));
        if (stat.isEmpty())
            continue;

        // Field 2 is the command name wrapped in parentheses and it may contain
        // spaces as well as parentheses, so the only reliable split point is the
        // last ')'. The fields after it start with the process state.
        const int commStart = stat.indexOf('(');
        const int commEnd = stat.lastIndexOf(')');
        if (commStart < 0 || commEnd <= commStart)
            continue;

        // fields[0] is state (field 3), so utime (field 14) is fields[11] and
        // stime (field 15) is fields[12].
        const QList<QByteArray> fields = stat.mid(commEnd + 1).simplified().split(' ');
        if (fields.size() < 13)
            continue;

        bool utimeOk = false;
        bool stimeOk = false;
        const quint64 utime = fields.at(11).toULongLong(&utimeOk);
        const quint64 stime = fields.at(12).toULongLong(&stimeOk);
        if (!utimeOk || !stimeOk)
            continue;

        ProcessEntry item;
        item.pid = pid;
        // utime already includes guest_time (time spent running a VM's vCPU),
        // which matches /proc/stat, where user/nice include guest/guest_nice.
        // cutime/cstime are left out on purpose: that is time of already
        // reaped children, which are also counted on their own.
        item.cpuTicks = utime + stime;
        item.name = QString::fromLocal8Bit(stat.mid(commStart + 1, commEnd - commStart - 1));

        // Resident set size in pages: the closest analogue of the private
        // working set the Windows build reports. Unreadable processes (kernels
        // with hidepid, or a race with the process exiting) simply show 0.
        const QByteArray statm = readSmallFile(basePath + QStringLiteral("/statm"));
        if (!statm.isEmpty()) {
            bool rssOk = false;
            const quint64 rssPages = statm.simplified().split(' ').value(1).toULongLong(&rssOk);
            if (rssOk)
                item.memoryBytes = rssPages * pageBytes;
        }

        entries.append(item);
    }
    return !entries.isEmpty();
}

#endif

constexpr qreal kBytesInGb = 1024.0 * 1024.0 * 1024.0;

// Fraction of the previous value kept when the CPU number is refreshed.
// A tiny bit of smoothing makes the gauge readable without hiding spikes.
constexpr qreal kCpuSmoothing = 0.55;

// Same idea for the clock: the WMI counter is instantaneous and per core, so
// the average still jitters a little between ticks.
constexpr qreal kFrequencySmoothing = 0.35;

// Below this delta the clock is considered unchanged (avoids pointless
// repaints).
constexpr qreal kFrequencyEpsilonMhz = 4.0;

// How many processes are taken from each of the two rankings (CPU and RAM).
// The union of the two rankings is the pool the displayed list is sliced from.
// Taking kMaxProcessCount from each ranking guarantees at least that many
// distinct candidates even when the rankings overlap completely; a smaller
// prefix (8 + 8) collapsed to a dozen names when the same processes were both
// CPU- and memory-hungry, and the widget showed fewer rows than requested.
constexpr int kRankingSize = SystemMonitor::kMaxProcessCount;
static_assert(kRankingSize >= SystemMonitor::kMaxProcessCount,
              "ranking pool must be large enough for the maximum process count");

// Weights of the two components of the "busy" metric used for ordering the
// shown processes. CPU dominates, because a process that keeps the machine
// busy is usually what the user is looking for; memory is the tie-breaker for
// background hogs.
constexpr qreal kCpuWeight = 0.7;
constexpr qreal kMemoryWeight = 0.3;

// Processes are heavier to sample than the CPU/RAM counters, so they are
// refreshed every second tick. This also makes the ranking calmer.
constexpr int kProcessSampleTicks = 2;

} // namespace

#ifdef Q_OS_WIN
/*!
 * \brief Reads "% Processor Performance" through PDH.
 *
 * CallNtPowerInformation(ProcessorInformation) reports a frozen clock on
 * HWP / Speed Shift machines (this laptop always answers 1792 MHz), while the
 * PDH counter keeps tracking the live P-state. The counter value is a
 * percentage of the nominal (non-turbo) maximum clock reported by the power
 * manager, which is exactly how Windows derives the current frequency.
 *
 * The English counter name is used on purpose: PdhAddCounter() needs the
 * localized name (e.g. "Производительность процессора %"), which differs per
 * Windows language, while PdhAddEnglishCounter() is language independent.
 */
class ProcessorCounterReader
{
public:
    ~ProcessorCounterReader() { shutdown(); }

    bool initialize();
    qreal samplePercentage();
    qreal maxFrequencyMhz() const { return m_maxMhz; }

private:
    void shutdown();

    PDH_HQUERY m_query = nullptr;
    PDH_HCOUNTER m_counter = nullptr;
    qreal m_maxMhz = 0.0;
    bool m_primed = false;
};

bool ProcessorCounterReader::initialize()
{
    if (m_query)
        return true;

    if (PdhOpenQueryW(nullptr, 0, &m_query) != ERROR_SUCCESS) {
        m_query = nullptr;
        return false;
    }

    // English path on purpose: the localized counter table is unreliable here.
    const HRESULT status =
        PdhAddEnglishCounterW(m_query, L"\\Processor Information(_Total)\\% Processor Performance", 0, &m_counter);
    if (status != ERROR_SUCCESS) {
        m_counter = nullptr;
        shutdown();
        return false;
    }

    m_primed = false;
    m_maxMhz = queryMaxFrequencyMhz();
    return true;
}

qreal ProcessorCounterReader::samplePercentage()
{
    if (!m_query || !m_counter)
        return -1.0;

    if (PdhCollectQueryData(m_query) != ERROR_SUCCESS)
        return -1.0;

    // A raw fraction still needs a second sample to become trustworthy.
    if (!m_primed) {
        m_primed = true;
        return -1.0;
    }

    PDH_FMT_COUNTERVALUE value{};
    if (PdhGetFormattedCounterValue(m_counter, PDH_FMT_DOUBLE, nullptr, &value) != ERROR_SUCCESS)
        return -1.0;
    if (value.CStatus != ERROR_SUCCESS || value.doubleValue <= 0.0)
        return -1.0;

    return value.doubleValue;
}

void ProcessorCounterReader::shutdown()
{
    if (m_query) {
        PdhCloseQuery(m_query);
        m_query = nullptr;
        m_counter = nullptr;
    }
    // Reset the whole state, not just the handles: after a failed initialize()
    // or a later shutdown() a repeated initialize() must start from a clean
    // query (a stale m_primed would skip the priming sample of the new query).
    m_primed = false;
    m_maxMhz = 0.0;
}
#endif

SystemMonitor::SystemMonitor(QObject *parent) : QObject(parent)
{
    m_timer.setInterval(1000);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &SystemMonitor::sample);

    m_fallbackFrequencyMhz = readCpuBaseFrequencyMhz();
#ifdef Q_OS_WIN
    m_perfReader = std::make_unique<ProcessorCounterReader>();
    if (!m_perfReader->initialize())
        m_perfReader.reset();

    // The power manager only knows the base clock, never the boost clock, so
    // the meter starts at the base clock and grows to the highest clock this
    // machine actually reaches (see sample()).
    const qreal nominalMhz = qMax(m_fallbackFrequencyMhz, m_perfReader ? m_perfReader->maxFrequencyMhz() : 0.0);
#else
    const qreal nominalMhz = m_fallbackFrequencyMhz;
#endif
    if (nominalMhz > 0.0)
        m_cpuFrequencyCeilingMhz = nominalMhz;

    // Prime the CPU deltas so the very first visible value is meaningful.
    sample();
    m_timer.start();
}

SystemMonitor::~SystemMonitor() = default;

int SystemMonitor::updateInterval() const
{
    return m_timer.interval();
}

void SystemMonitor::setUpdateInterval(int msec)
{
    msec = qBound(200, msec, 60000);
    if (msec == m_timer.interval())
        return;
    m_timer.setInterval(msec);
    emit updateIntervalChanged();
}

void SystemMonitor::setProcessCount(int count)
{
    const int bounded = qBound(kMinProcessCount, count, kMaxProcessCount);
    if (bounded == m_processCount)
        return;
    m_processCount = bounded;
    emit processCountChanged();
    // Re-slice the last ranking right away: waiting for the next process sample
    // would leave the list at its old length for up to two seconds.
    applyProcessCount();
}

void SystemMonitor::applyProcessCount()
{
    m_processModel.setRows(m_rankedRows.mid(0, m_processCount));
}

void SystemMonitor::seedFrequencyCeiling(qreal mhz)
{
    // Restored from the previous run; only ever raises the ceiling, so a
    // stale value cannot shrink the scale below what this machine can do.
    if (std::isfinite(mhz) && mhz > m_cpuFrequencyCeilingMhz) {
        m_cpuFrequencyCeilingMhz = mhz;
        emit cpuFrequencyCeilingChanged();
    }
}

void SystemMonitor::sample()
{
    // Total CPU time consumed by all cores since the previous tick. Also serves
    // as the denominator when ranking processes by CPU.
    quint64 totalCpuDelta = 0;
    bool hasCpuInterval = false;

    CpuTimes cpuTimes;
    const bool hasCpuSample = readCpuTimes(cpuTimes);
    if (hasCpuSample) {
        if (m_hasCpuSample && cpuTimes.idle >= m_prevIdle && cpuTimes.total >= m_prevTotal) {
            const quint64 idleDelta = cpuTimes.idle - m_prevIdle;
            const quint64 totalDelta = cpuTimes.total - m_prevTotal;
            hasCpuInterval = idleDelta <= totalDelta;

            if (hasCpuInterval && totalDelta > 0) {
                totalCpuDelta = totalDelta;
                qreal load = qreal(totalDelta - idleDelta) / qreal(totalDelta);
                if (m_hasCpuValue)
                    load = m_cpuLoad * kCpuSmoothing + load * (1.0 - kCpuSmoothing);
                m_hasCpuValue = true;

                if (!qFuzzyCompare(1.0 + load, 1.0 + m_cpuLoad)) {
                    m_cpuLoad = load;
                    emit cpuLoadChanged();
                }
            }
        }

        m_prevIdle = cpuTimes.idle;
        m_prevTotal = cpuTimes.total;
    }
    m_hasCpuSample = hasCpuSample;

    // Rebase both sides of the process calculation after a broken CPU interval.
    if (!hasCpuInterval) {
        m_prevProcessTimes.clear();
        m_processCpuDelta = 0;
        m_hasProcessCpuValue = false;
    }

    qreal frequencyMhz = 0.0;
#ifdef Q_OS_WIN
    if (m_perfReader) {
        const qreal percent = m_perfReader->samplePercentage();
        const qreal maxMhz =
            m_perfReader->maxFrequencyMhz() > 0.0 ? m_perfReader->maxFrequencyMhz() : m_fallbackFrequencyMhz;
        if (percent > 0.0 && maxMhz > 0.0)
            frequencyMhz = maxMhz * percent / 100.0;
    }
#endif
    // Fallback for machines where the perf counter is unavailable.
    if (frequencyMhz <= 0.0)
        frequencyMhz = readCpuFrequencyMhz();
    if (frequencyMhz <= 0.0)
        frequencyMhz = m_fallbackFrequencyMhz;

    if (std::isfinite(frequencyMhz) && frequencyMhz > 0.0) {
        // Learn the real boost ceiling of this machine from the live counter:
        // the OS reports the base clock only, while the live counter goes above
        // it when the package boosts. The value has to show up in two
        // consecutive samples, otherwise a single counter spike would
        // permanently stretch the scale. Rounded to 10 MHz so the bar does not
        // twitch.
        const qreal candidate = std::ceil(frequencyMhz / 10.0) * 10.0;
        if (candidate > m_cpuFrequencyCeilingMhz * 1.02) {
            const qreal confirmed = qMin(candidate, m_pendingCeilingMhz);
            if (qMax(candidate, m_pendingCeilingMhz) <= confirmed * 1.02) {
                m_cpuFrequencyCeilingMhz = confirmed;
                m_pendingCeilingMhz = 0.0;
                emit cpuFrequencyCeilingChanged();
            } else {
                m_pendingCeilingMhz = candidate;
            }
        } else {
            m_pendingCeilingMhz = 0.0;
        }

        if (m_cpuFrequencyMhz > 0.0)
            frequencyMhz = m_cpuFrequencyMhz * kFrequencySmoothing + frequencyMhz * (1.0 - kFrequencySmoothing);
        if (std::abs(frequencyMhz - m_cpuFrequencyMhz) > kFrequencyEpsilonMhz) {
            m_cpuFrequencyMhz = frequencyMhz;
            emit cpuFrequencyChanged();
        }
    } else {
        m_pendingCeilingMhz = 0.0;
    }

    MemoryInfo memory;
    if (readMemoryInfo(memory)) {
        const qreal totalGb = qreal(memory.total) / kBytesInGb;
        const qreal usedGb = qreal(memory.total - qMin(memory.available, memory.total)) / kBytesInGb;
        const qreal load = totalGb > 0.0 ? qBound<qreal>(0.0, usedGb / totalGb, 1.0) : 0.0;

        const bool memoryValuesChanged =
            !qFuzzyCompare(1.0 + usedGb, 1.0 + m_memoryUsedGb) || !qFuzzyCompare(1.0 + totalGb, 1.0 + m_memoryTotalGb);
        if (memoryValuesChanged) {
            m_memoryUsedGb = usedGb;
            m_memoryTotalGb = totalGb;
            emit memoryChanged();
        }

        if (!qFuzzyCompare(1.0 + load, 1.0 + m_memoryLoad)) {
            m_memoryLoad = load;
            emit memoryLoadChanged();
        }
    }

    // Accumulate CPU time between process samples so the percentages always
    // refer to the interval they were measured over. The first sample only
    // records the per-process baseline; the following tick computes the real
    // shares over a one-second interval, after which the normal cadence
    // (kProcessSampleTicks) takes over.
    m_processCpuDelta += totalCpuDelta;
    if (++m_processTickCounter >= kProcessSampleTicks || !m_hasProcessCpuValue) {
        m_processTickCounter = 0;
        // A failed process read leaves its baseline intact, so the system
        // denominator must keep accumulating from that same baseline.
        if (updateTopProcesses(m_processCpuDelta))
            m_processCpuDelta = 0;
    }
}

/*!
 * \brief Rebuilds the list of the busiest processes shown in the widget.
 *
 * The top \c kRankingSize entries by CPU and by RAM are collected and merged
 * into one candidate pool: taking their intersection dropped processes that
 * are extreme in a single dimension (for example 80 % CPU with a few megabytes
 * of RAM), because they never appear in the other ranking. The pool is then
 * ordered by a load score that mixes both components (see \c kCpuWeight /
 * \c kMemoryWeight), so the heaviest process ends up at the top of the widget.
 * The number of rows published from the ranking is \c m_processCount.
 */
bool SystemMonitor::updateTopProcesses(quint64 totalCpuDelta)
{
    struct Usage {
        qreal cpu = 0.0;    // share of the whole machine, 0..1
        quint64 memory = 0; // resident memory, bytes
    };

    QList<ProcessEntry> entries;
    if (!readProcessEntries(entries, m_processReadBuffer))
        return false;

    // На самом первом вызове предыдущих времён ещё нет: дельту по каждому
    // процессу посчитать не из чего, и честный процент равен «неизвестно».
    // Нули в этот момент были бы ложью — виджет стартовал бы с четырёх «0%».
    const bool hasCpuValue = totalCpuDelta > 0 && !m_prevProcessTimes.isEmpty();
    if (hasCpuValue)
        m_hasProcessCpuValue = true;

    QHash<QString, Usage> byName;
    QHash<quint32, quint64> currentTimes;
    const quint32 ownPid = quint32(QCoreApplication::applicationPid());

    for (const ProcessEntry &entry : entries) {
        if (entry.pid == 0 || entry.pid == ownPid)
            continue;

        currentTimes.insert(entry.pid, entry.cpuTicks);

        quint64 deltaTicks = 0;
        const auto previous = m_prevProcessTimes.constFind(entry.pid);
        if (previous != m_prevProcessTimes.constEnd() && entry.cpuTicks >= previous.value())
            deltaTicks = entry.cpuTicks - previous.value();
        // Otherwise this is the first sighting of the process (or the
        // counters wrapped): there is nothing to subtract yet.

        Usage &usage = byName[entry.name];
        usage.cpu += totalCpuDelta > 0 ? qBound<qreal>(0.0, qreal(deltaTicks) / qreal(totalCpuDelta), 1.0) : 0.0;
        usage.memory += entry.memoryBytes;
    }
    m_prevProcessTimes = currentTimes;

    QList<QString> names = byName.keys();
    const auto nameLess = [](const QString &lhs, const QString &rhs) {
        return QString::compare(lhs, rhs, Qt::CaseInsensitive) < 0;
    };

    QList<QString> byCpu = names;
    std::sort(byCpu.begin(), byCpu.end(), [&byName, &nameLess](const QString &lhs, const QString &rhs) {
        const Usage &a = byName[lhs];
        const Usage &b = byName[rhs];
        if (a.cpu != b.cpu)
            return a.cpu > b.cpu;
        return nameLess(lhs, rhs);
    });

    QList<QString> byMemory = names;
    std::sort(byMemory.begin(), byMemory.end(), [&byName, &nameLess](const QString &lhs, const QString &rhs) {
        const Usage &a = byName[lhs];
        const Usage &b = byName[rhs];
        if (a.memory != b.memory)
            return a.memory > b.memory;
        return nameLess(lhs, rhs);
    });

    byCpu = byCpu.mid(0, kRankingSize);
    byMemory = byMemory.mid(0, kRankingSize);

    // Union of both rankings, not their intersection. With the intersection a
    // process that burns 80 % of the CPU but holds only a few megabytes never
    // became a candidate at all: it is absent from the memory top list, and
    // the intersection was already full without it. The union guarantees that
    // the busiest CPU process and the hungriest memory process are always
    // considered; the weighted score below decides the final order.
    QList<QString> candidates = byCpu;
    const QSet<QString> cpuTop(byCpu.cbegin(), byCpu.cend());
    for (const QString &name : byMemory) {
        if (!cpuTop.contains(name))
            candidates.append(name);
    }

    // CPU is a share of the whole machine and memory is measured in bytes, so
    // the two cannot be added as-is. Both are normalised by the busiest
    // candidate (the heaviest entry becomes 1.0) and then mixed by weight.
    qreal maxCpu = 0.0;
    quint64 maxMemory = 0;
    for (const QString &name : candidates) {
        const Usage &usage = byName[name];
        maxCpu = qMax(maxCpu, usage.cpu);
        maxMemory = qMax(maxMemory, usage.memory);
    }

    const auto loadScore = [&byName, maxCpu, maxMemory](const QString &name) {
        const Usage &usage = byName[name];
        const qreal cpuPart = maxCpu > 0.0 ? qBound<qreal>(0.0, usage.cpu / maxCpu, 1.0) : 0.0;
        const qreal memoryPart = maxMemory > 0 ? qBound<qreal>(0.0, qreal(usage.memory) / qreal(maxMemory), 1.0) : 0.0;
        return kCpuWeight * cpuPart + kMemoryWeight * memoryPart;
    };

    // Heaviest first; the name is only a tie-break so equal loads keep a
    // deterministic order between samples.
    std::sort(candidates.begin(), candidates.end(), [&loadScore, &nameLess](const QString &lhs, const QString &rhs) {
        const qreal a = loadScore(lhs);
        const qreal b = loadScore(rhs);
        if (a != b)
            return a > b;
        return nameLess(lhs, rhs);
    });

    // The whole ranked pool is kept (not just the visible prefix), so the
    // context menu can change the list length without waiting for a new sample.
    QVector<ProcessRow> rows;
    rows.reserve(candidates.size());
    for (const QString &name : candidates) {
        const Usage &usage = byName[name];

        // The list is narrow, and the ".exe" suffix carries no information.
        QString displayName = name;
        if (displayName.size() > 4 && displayName.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive))
            displayName.chop(4);

        ProcessRow row;
        row.name = displayName;
        // usage.cpu — доля от всей машины; колонка показывает ядра, чтобы на
        // многоядерном хосте число не схлопывалось в «0%».
        row.cpu = hasCpuValue ? formatProcessCpu(usage.cpu * processCpuDisplayScale())
                              : QStringLiteral("—");
        row.memory = formatProcessMemory(usage.memory);
        rows.append(row);
    }

    if (rows != m_rankedRows) {
        m_rankedRows = rows;
        applyProcessCount();
    }
    return true;
}
