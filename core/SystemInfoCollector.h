#pragma once

#include "SystemInfoTypes.h"

class WmiClient;

class SystemInfoCollector
{
public:
    SystemSnapshot collectAll() const;

    static RamInfo collectLiveRam();
    static QString formatUptime(quint64 uptimeMs);

private:
    CpuInfo collectCpu(const WmiClient &wmi) const;
    RamInfo collectRam(const WmiClient &wmi) const;
    QList<GpuInfo> collectGpus(const WmiClient &wmi, double &elapsedMs) const;
    StorageInfo collectStorage(const WmiClient &wmi) const;
    QList<NetworkAdapterInfo> collectNetwork(double &elapsedMs) const;
    OsAndBoardInfo collectOsAndBoard(const WmiClient &wmi) const;
};
