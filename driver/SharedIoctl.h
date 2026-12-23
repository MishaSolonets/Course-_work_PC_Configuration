#pragma once

#ifdef _KERNEL_MODE
#include <ntddk.h>
#else
#include <windows.h>
#include <winioctl.h>
#endif

#define PCINFO_DEVICE_NAME      L"\\Device\\PcInfoDrv"
#define PCINFO_SYMLINK_NAME     L"\\DosDevices\\PcInfoDrv"
#define PCINFO_USER_DEVICE_PATH L"\\\\.\\PcInfoDrv"

#define PCINFO_MAX_CORES 32

#define IOCTL_PCINFO_GET_TELEMETRY \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

#pragma pack(push, 8)
typedef struct _PCINFO_RING0_TELEMETRY {
    UINT64 cr0;
    UINT64 cr4;
    UINT64 ia32Efer;
    UINT64 totalPhysicalBytes;
    UINT32 physicalRangeCount;
    UINT32 activeProcessors;
    UINT32 pageSize;
    UINT32 raplEnergyRaw;                 // Сирий лічильник енергії RAPL
    INT32  cpuTempC;                      // Загальна / максимальна температура ЦП (°C)
    INT32  tjMaxC;                        // Максимально допустима TjMax (°C)
    UINT32 vcoreMv;                       // Напруга ядра в мВ (якщо підтримується)
    UINT32 coreTempCount;                 // Кількість зчитаних ядер/потоків
    INT32  coreTempsC[PCINFO_MAX_CORES];  // Температура по кожному ядру (°C)
    UINT8  tempSupported;                 // 1 — температура доступна
    UINT8  thermalThrottling;             // 1 — активний тепловий тротлінг
    UINT8  prochotActive;                 // 1 — активний сигнал PROCHOT#
    UINT8  raplSupported;                 // 1 — RAPL (Вт) доступний
    UINT8  raplEnergyUnitShift;           // Ступінь двійки для одиниці енергії (1 / 2^ESU Дж)
    UINT8  vcoreSupported;                // 1 — Vcore доступний
    UINT8  reserved[2];                   // Вирівнювання до 8 байтів (усього 200 байтів)
} PCINFO_RING0_TELEMETRY, * PPCINFO_RING0_TELEMETRY;
#pragma pack(pop)