#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QtGlobal>

struct CpuInfo
{
    QString name;
    QString vendor;
    QString architecture;
    QString socket;
    int physicalCores = 0;
    int logicalProcessors = 0;
    quint32 maxClockMHz = 0;
    quint32 turboClockMHz = 0;
    quint32 l2CacheKB = 0;
    quint32 l3CacheKB = 0;
    QStringList instructionSets;
    double queryTimeMs = 0.0;
};

struct MemoryModuleInfo
{
    QString slot;
    QString manufacturer;
    QString partNumber;
    QString memoryType;
    double capacityGB = 0.0;
    quint32 speedMHz = 0;
};

struct RamInfo
{
    double totalGB = 0.0;
    double usedGB = 0.0;
    double availableGB = 0.0;
    quint32 loadPercent = 0;
    QList<MemoryModuleInfo> modules;
    double queryTimeMs = 0.0;
};

struct GpuInfo
{
    QString name;
    QString driverVersion;
    double dedicatedVramMB = 0.0;
    QString currentResolution;
    int refreshRateHz = 0;
};

struct PhysicalDiskInfo
{
    QString model;
    QString interfaceType;
    QString status;
    double sizeGB = 0.0;
};

struct LogicalDiskInfo
{
    QString driveLetter;
    QString volumeName;
    QString fileSystem;
    QString driveType;
    double totalGB = 0.0;
    double freeGB = 0.0;
    int usedPercent = 0;
};

struct StorageInfo
{
    QList<PhysicalDiskInfo> physicalDisks;
    QList<LogicalDiskInfo> logicalDisks;
    double queryTimeMs = 0.0;
};

struct NetworkAdapterInfo
{
    QString name;
    QString description;
    QString macAddress;
    QStringList ipv4Addresses;
    QString status;
    double speedMbps = 0.0;
};

struct OsAndBoardInfo
{
    QString osName;
    QString osVersion;
    QString osBuild;
    QString osArchitecture;
    QString computerName;
    QString uptimeFormatted;
    QString boardManufacturer;
    QString boardProduct;
    QString biosManufacturer;
    QString biosVersion;
    QString biosReleaseDate;
    double queryTimeMs = 0.0;
};

struct SystemSnapshot
{
    CpuInfo cpu;
    RamInfo ram;
    QList<GpuInfo> gpus;
    double gpuQueryTimeMs = 0.0;
    StorageInfo storage;
    QList<NetworkAdapterInfo> networkAdapters;
    double networkQueryTimeMs = 0.0;
    OsAndBoardInfo osAndBoard;
    double totalQueryTimeMs = 0.0;
    bool wmiAvailable = false;
    QString wmiError;
};
