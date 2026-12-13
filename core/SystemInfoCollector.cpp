#include "SystemInfoCollector.h"
#include "WmiClient.h"

#include <QElapsedTimer>
#include <QHash>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <dxgi.h>
#include <cpuid.h>

#include <cstring>
#include <vector>

namespace {

constexpr double kBytesPerMB = 1024.0 * 1024.0;
constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;

const GUID kIID_IDXGIFactory1 = {
    0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}
};

template <typename Fn>
double measureMs(Fn &&fn)
{
    QElapsedTimer t;
    t.start();
    fn();
    return t.nsecsElapsed() / 1e6;
}

QString decodeMemoryType(uint smbiosType, uint legacyType)
{
    static const QHash<uint, QString> kTypes = {
        {20, "DDR"}, {21, "DDR2"}, {24, "DDR3"}, {26, "DDR4"},
        {27, "LPDDR"}, {28, "LPDDR2"}, {29, "LPDDR3"}, {30, "LPDDR4"},
        {34, "DDR5"}, {35, "LPDDR5"}
    };
    return kTypes.value(smbiosType, kTypes.value(legacyType, QStringLiteral("Невідомо")));
}

QString decodeDriveType(UINT type)
{
    static const QHash<UINT, QString> kDrives = {
        {DRIVE_FIXED, "Локальний диск"}, {DRIVE_REMOVABLE, "Знімний носій"},
        {DRIVE_REMOTE, "Мережевий диск"}, {DRIVE_CDROM, "Оптичний привід"},
        {DRIVE_RAMDISK, "RAM-диск"}
    };
    return kDrives.value(type, QStringLiteral("Інше"));
}

QString formatWmiDate(const QString &d)
{
    return d.size() >= 8 ? QStringLiteral("%1.%2.%3").arg(d.mid(6, 2), d.mid(4, 2), d.mid(0, 4)) : d;
}
quint32 readSmbiosMaxCpuMHz()
{
    constexpr DWORD kRsmbSignature = 0x52534D42; // 'RSMB' (Raw SMBIOS)
    const UINT size = GetSystemFirmwareTable(kRsmbSignature, 0, nullptr, 0);
    if (size <= 8) return 0;

    std::vector<BYTE> buf(size);
    if (GetSystemFirmwareTable(kRsmbSignature, 0, buf.data(), size) != size) return 0;

    size_t i = 8; // Пропускаємо 8-байтний заголовок RawSMBIOSData
    while (i + 4 <= buf.size()) {
        const BYTE type = buf[i];
        const BYTE len = buf[i + 1];
        if (len < 4 || i + len > buf.size()) break;

        if (type == 4 && len >= 0x16) {
            quint16 maxMHz = 0;
            std::memcpy(&maxMHz, &buf[i + 0x14], sizeof(maxMHz));
            if (maxMHz > 0) return maxMHz;
        }

        i += len;
        while (i + 1 < buf.size() && !(buf[i] == 0 && buf[i + 1] == 0)) {
            ++i;
        }
        i += 2;
    }
    return 0;
}

} // namespace

SystemSnapshot SystemInfoCollector::collectAll() const
{
    SystemSnapshot snap;
    snap.totalQueryTimeMs = measureMs([&] {
        WmiClient wmi;
        snap.wmiAvailable = wmi.connectToNamespace();
        if (!snap.wmiAvailable) snap.wmiError = wmi.lastError();

        snap.cpu = collectCpu(wmi);
        snap.ram = collectRam(wmi);
        snap.gpus = collectGpus(wmi, snap.gpuQueryTimeMs);
        snap.storage = collectStorage(wmi);
        snap.networkAdapters = collectNetwork(snap.networkQueryTimeMs);
        snap.osAndBoard = collectOsAndBoard(wmi);
    });
    return snap;
}

RamInfo SystemInfoCollector::collectLiveRam()
{
    RamInfo info;
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        info.totalGB = ms.ullTotalPhys / kBytesPerGB;
        info.availableGB = ms.ullAvailPhys / kBytesPerGB;
        info.usedGB = info.totalGB - info.availableGB;
        info.loadPercent = ms.dwMemoryLoad;
    }
    return info;
}

QString SystemInfoCollector::formatUptime(quint64 uptimeMs)
{
    const quint64 s = uptimeMs / 1000;
    const quint64 d = s / 86400, h = (s % 86400) / 3600, m = (s % 3600) / 60, sec = s % 60;
    return d > 0
               ? QStringLiteral("%1 дн. %2 год %3 хв %4 с").arg(d).arg(h).arg(m).arg(sec)
               : QStringLiteral("%1 год %2 хв %3 с").arg(h).arg(m).arg(sec);
}

CpuInfo SystemInfoCollector::collectCpu(const WmiClient &wmi) const
{
    CpuInfo info;
    info.queryTimeMs = measureMs([&] {
        unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
        if (__get_cpuid(0, &eax, &ebx, &ecx, &edx)) {
            char vendor[13] = {};
            std::memcpy(vendor + 0, &ebx, 4);
            std::memcpy(vendor + 4, &edx, 4);
            std::memcpy(vendor + 8, &ecx, 4);
            info.vendor = QString::fromLatin1(vendor).trimmed();
        }
        if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
            if (edx & (1u << 25)) info.instructionSets << "SSE";
            if (edx & (1u << 26)) info.instructionSets << "SSE2";
            if (ecx & (1u << 0))  info.instructionSets << "SSE3";
            if (ecx & (1u << 19)) info.instructionSets << "SSE4.1";
            if (ecx & (1u << 20)) info.instructionSets << "SSE4.2";
            if (ecx & (1u << 25)) info.instructionSets << "AES-NI";
            if (ecx & (1u << 28)) info.instructionSets << "AVX";
        }
        if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
            if (ebx & (1u << 5))  info.instructionSets << "AVX2";
            if (ebx & (1u << 16)) info.instructionSets << "AVX-512F";
        }

        if (__get_cpuid(0x16, &eax, &ebx, &ecx, &edx)) {
            info.turboClockMHz = ebx & 0xFFFFu;
        }

        if (__get_cpuid(0x16, &eax, &ebx, &ecx, &edx)) {
            info.turboClockMHz = ebx & 0xFFFFu;
        }
        if (info.turboClockMHz == 0) {
            info.turboClockMHz = readSmbiosMaxCpuMHz();
        }

        SYSTEM_INFO si{};
        GetNativeSystemInfo(&si);
        static const QHash<WORD, QString> kArch = {
            {PROCESSOR_ARCHITECTURE_AMD64, "x64 (AMD64)"},
            {PROCESSOR_ARCHITECTURE_ARM64, "ARM64"},
            {PROCESSOR_ARCHITECTURE_INTEL, "x86"}
        };
        info.architecture = kArch.value(si.wProcessorArchitecture, QStringLiteral("Невідомо"));
        info.logicalProcessors = static_cast<int>(si.dwNumberOfProcessors);

        if (wmi.isConnected()) {
            const auto row = wmi.queryFirst("Win32_Processor", {
                                                                   "Name", "SocketDesignation", "NumberOfCores", "NumberOfLogicalProcessors",
                                                                   "MaxClockSpeed", "L2CacheSize", "L3CacheSize"
                                                               });
            if (!row.isEmpty()) {
                info.name = row["Name"].toString();
                info.socket = row["SocketDesignation"].toString();
                info.physicalCores = row["NumberOfCores"].toInt();
                if (row["NumberOfLogicalProcessors"].toInt() > 0)
                    info.logicalProcessors = row["NumberOfLogicalProcessors"].toInt();
                info.maxClockMHz = row["MaxClockSpeed"].toUInt();
                info.l2CacheKB = row["L2CacheSize"].toUInt();
                info.l3CacheKB = row["L3CacheSize"].toUInt();
            }
        }
    });
    return info;
}

RamInfo SystemInfoCollector::collectRam(const WmiClient &wmi) const
{
    RamInfo info;
    info.queryTimeMs = measureMs([&] {
        info = collectLiveRam();
        if (!wmi.isConnected()) return;

        const auto rows = wmi.queryTable("Win32_PhysicalMemory", {
                                                                     "DeviceLocator", "Manufacturer", "PartNumber", "Capacity",
                                                                     "Speed", "SMBIOSMemoryType", "MemoryType"
                                                                 });
        for (const auto &row : rows) {
            info.modules.append({
                row["DeviceLocator"].toString(),
                row["Manufacturer"].toString(),
                row["PartNumber"].toString(),
                decodeMemoryType(row["SMBIOSMemoryType"].toUInt(), row["MemoryType"].toUInt()),
                row["Capacity"].toULongLong() / kBytesPerGB,
                row["Speed"].toUInt()
            });
        }
    });
    return info;
}

QList<GpuInfo> SystemInfoCollector::collectGpus(const WmiClient &wmi, double &elapsedMs) const
{
    QList<GpuInfo> gpus;
    elapsedMs = measureMs([&] {
        QString resolution = QStringLiteral("Невідомо");
        int refreshHz = 0;
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) {
            resolution = QStringLiteral("%1 x %2").arg(dm.dmPelsWidth).arg(dm.dmPelsHeight);
            refreshHz = static_cast<int>(dm.dmDisplayFrequency);
        }

        QHash<QString, QString> driverByName;
        if (wmi.isConnected()) {
            for (const auto &row : wmi.queryTable("Win32_VideoController", {"Name", "DriverVersion"}))
                driverByName.insert(row["Name"].toString(), row["DriverVersion"].toString());
        }

        IDXGIFactory1 *factory = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(kIID_IDXGIFactory1, reinterpret_cast<void **>(&factory))) && factory) {
            IDXGIAdapter1 *adapter = nullptr;
            for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
                DXGI_ADAPTER_DESC1 desc{};
                if (SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
                    const QString name = QString::fromWCharArray(desc.Description).trimmed();
                    gpus.append({
                        name,
                        driverByName.value(name, QStringLiteral("—")),
                        desc.DedicatedVideoMemory / kBytesPerMB,
                        resolution,
                        refreshHz
                    });
                }
                adapter->Release();
            }
            factory->Release();
        }

        if (gpus.isEmpty()) {
            for (auto it = driverByName.cbegin(); it != driverByName.cend(); ++it)
                gpus.append({it.key(), it.value(), 0.0, resolution, refreshHz});
        }
    });
    return gpus;
}

StorageInfo SystemInfoCollector::collectStorage(const WmiClient &wmi) const
{
    StorageInfo info;
    info.queryTimeMs = measureMs([&] {
        if (wmi.isConnected()) {
            for (const auto &row : wmi.queryTable("Win32_DiskDrive", {"Model", "InterfaceType", "Size", "Status"})) {
                info.physicalDisks.append({
                    row["Model"].toString(),
                    row["InterfaceType"].toString(),
                    row["Status"].toString(),
                    row["Size"].toULongLong() / kBytesPerGB
                });
            }
        }

        wchar_t drives[512] = {};
        const DWORD len = GetLogicalDriveStringsW(511, drives);
        if (len == 0 || len >= 512) return;

        for (const wchar_t *d = drives; *d != L'\0'; d += wcslen(d) + 1) {
            LogicalDiskInfo ld;
            ld.driveLetter = QString::fromWCharArray(d);
            ld.driveType = decodeDriveType(GetDriveTypeW(d));

            wchar_t vol[MAX_PATH + 1] = {}, fs[MAX_PATH + 1] = {};
            if (GetVolumeInformationW(d, vol, MAX_PATH, nullptr, nullptr, nullptr, fs, MAX_PATH)) {
                ld.volumeName = QString::fromWCharArray(vol);
                ld.fileSystem = QString::fromWCharArray(fs);
            }

            ULARGE_INTEGER avail{}, total{}, freeBytes{};
            if (GetDiskFreeSpaceExW(d, &avail, &total, &freeBytes) && total.QuadPart > 0) {
                ld.totalGB = total.QuadPart / kBytesPerGB;
                ld.freeGB = freeBytes.QuadPart / kBytesPerGB;
                ld.usedPercent = static_cast<int>(((ld.totalGB - ld.freeGB) / ld.totalGB) * 100.0 + 0.5);
            }
            info.logicalDisks.append(ld);
        }
    });
    return info;
}

QList<NetworkAdapterInfo> SystemInfoCollector::collectNetwork(double &elapsedMs) const
{
    QList<NetworkAdapterInfo> adapters;
    elapsedMs = measureMs([&] {
        ULONG bufSize = 16 * 1024;
        std::vector<BYTE> buffer(bufSize);
        auto *addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());

        ULONG ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr, addrs, &bufSize);
        if (ret == ERROR_BUFFER_OVERFLOW) {
            buffer.resize(bufSize);
            addrs = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
            ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_PREFIX, nullptr, addrs, &bufSize);
        }
        if (ret != NO_ERROR) return;

        for (auto *c = addrs; c; c = c->Next) {
            if (c->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;

            NetworkAdapterInfo na;
            na.name = QString::fromWCharArray(c->FriendlyName);
            na.description = QString::fromWCharArray(c->Description);
            na.status = (c->OperStatus == IfOperStatusUp) ? QStringLiteral("Підключено") : QStringLiteral("Відключено");
            na.speedMbps = (c->TransmitLinkSpeed == ~0ULL || c->OperStatus != IfOperStatusUp)
                               ? 0.0
                               : (c->TransmitLinkSpeed / 1e6);

            QStringList mac;
            for (ULONG i = 0; i < c->PhysicalAddressLength; ++i)
                mac << QStringLiteral("%1").arg(c->PhysicalAddress[i], 2, 16, QLatin1Char('0')).toUpper();
            na.macAddress = mac.join(QLatin1Char(':'));

            for (auto *u = c->FirstUnicastAddress; u; u = u->Next) {
                if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET) {
                    char ip[INET_ADDRSTRLEN] = {};
                    if (inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(u->Address.lpSockaddr)->sin_addr, ip, sizeof(ip)))
                        na.ipv4Addresses << QString::fromLatin1(ip);
                }
            }
            adapters.append(na);
        }
    });
    return adapters;
}

OsAndBoardInfo SystemInfoCollector::collectOsAndBoard(const WmiClient &wmi) const
{
    OsAndBoardInfo info;
    info.queryTimeMs = measureMs([&] {
        wchar_t comp[MAX_COMPUTERNAME_LENGTH + 1] = {};
        DWORD sz = MAX_COMPUTERNAME_LENGTH + 1;
        if (GetComputerNameW(comp, &sz)) info.computerName = QString::fromWCharArray(comp);
        info.uptimeFormatted = formatUptime(GetTickCount64());
        if (!wmi.isConnected()) return;

        const auto os = wmi.queryFirst("Win32_OperatingSystem", {"Caption", "Version", "BuildNumber", "OSArchitecture"});
        info.osName = os["Caption"].toString();
        info.osVersion = os["Version"].toString();
        info.osBuild = os["BuildNumber"].toString();
        info.osArchitecture = os["OSArchitecture"].toString();

        const auto board = wmi.queryFirst("Win32_BaseBoard", {"Manufacturer", "Product"});
        info.boardManufacturer = board["Manufacturer"].toString();
        info.boardProduct = board["Product"].toString();

        const auto bios = wmi.queryFirst("Win32_BIOS", {"Manufacturer", "SMBIOSBIOSVersion", "ReleaseDate"});
        info.biosManufacturer = bios["Manufacturer"].toString();
        info.biosVersion = bios["SMBIOSBIOSVersion"].toString();
        info.biosReleaseDate = formatWmiDate(bios["ReleaseDate"].toString());
    });
    return info;
}
