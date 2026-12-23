#include <ntddk.h>
#pragma warning(push)
#pragma warning(disable: 4392)
#include <intrin.h>
#pragma warning(pop)
#include "SharedIoctl.h"
 
#define MSR_IA32_THERM_STATUS        0x19C
#define MSR_IA32_TEMPERATURE_TARGET  0x1A2
#define MSR_IA32_EFER                0xC0000080
#define MSR_IA32_PERF_STATUS         0x198
#define MSR_INTEL_RAPL_POWER_UNIT    0x606
#define MSR_INTEL_PKG_ENERGY_STATUS  0x611
#define MSR_AMD_PWR_UNIT             0xC0010299
#define MSR_AMD_PKG_ENERGY_STAT      0xC001029B

DRIVER_INITIALIZE DriverEntry;
DRIVER_UNLOAD     DriverUnload;

_Dispatch_type_(IRP_MJ_CREATE)
_Dispatch_type_(IRP_MJ_CLOSE)
DRIVER_DISPATCH   DispatchCreateClose;

_Dispatch_type_(IRP_MJ_DEVICE_CONTROL)
DRIVER_DISPATCH   DispatchDeviceControl;

// Безпечне читання MSR у Ring 0 із перехопленням винятку #GP
static BOOLEAN SafeReadMsr(UINT32 msrIndex, UINT64* outValue)
{
    __try {
        *outValue = __readmsr(msrIndex);
        return TRUE;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        *outValue = 0;
        return FALSE;
    }
}

// Збір телеметрії процесора та фізичної пам'яті з режиму ядра
// Збір телеметрії процесора та фізичної пам'яті з режиму ядра
static VOID CollectRing0Telemetry(PPCINFO_RING0_TELEMETRY out)
{
    int cpuInfo[4] = { 0 };
    PPHYSICAL_MEMORY_RANGE ranges = NULL;

    RtlZeroMemory(out, sizeof(*out));

    // 1. Базові прапорці режимів ЦП та ядра
    out->cr0 = __readcr0();
    out->cr4 = __readcr4();
    out->pageSize = PAGE_SIZE;
    out->activeProcessors = KeQueryActiveProcessorCountEx(ALL_PROCESSOR_GROUPS);
    SafeReadMsr(MSR_IA32_EFER, &out->ia32Efer);

    // 2. Фізична пам'ять із менеджера пам'яті ядра
    ranges = MmGetPhysicalMemoryRanges();
    if (ranges != NULL) {
        for (ULONG i = 0; ; ++i) {
            if (ranges[i].BaseAddress.QuadPart == 0 &&
                ranges[i].NumberOfBytes.QuadPart == 0) {
                break;
            }
            out->physicalRangeCount++;
            out->totalPhysicalBytes += (UINT64)ranges[i].NumberOfBytes.QuadPart;
        }
        ExFreePool(ranges);
    }

    // 3. Визначення виробника ЦП
    __cpuid(cpuInfo, 0);
    const BOOLEAN isIntel =
        (cpuInfo[1] == 0x756e6547 &&  // "Genu"
            cpuInfo[3] == 0x49656e69 &&  // "ineI"
            cpuInfo[2] == 0x6c65746e);   // "ntel"

    const BOOLEAN isAmd =
        (cpuInfo[1] == 0x68747541 &&  // "Auth"
            cpuInfo[3] == 0x69746e65 &&  // "enti"
            cpuInfo[2] == 0x444d4163);   // "cAMD"

    if (isIntel) {
        // 3а. Температура по ядрах + тротлінг (Intel DTS)
        __cpuid(cpuInfo, 6);
        if ((cpuInfo[0] & 1) != 0) {
            UINT64 tempTarget = 0;
            INT32 tjMax = 100;
            if (SafeReadMsr(MSR_IA32_TEMPERATURE_TARGET, &tempTarget)) {
                INT32 rawTj = (INT32)((tempTarget >> 16) & 0xFFULL);
                if (rawTj >= 60 && rawTj <= 125) {
                    tjMax = rawTj;
                }
            }

            ULONG limit = out->activeProcessors;
            if (limit > PCINFO_MAX_CORES) {
                limit = PCINFO_MAX_CORES;
            }

            INT32 maxTemp = -100;
            for (ULONG idx = 0; idx < limit; ++idx) {
                PROCESSOR_NUMBER procNum;
                if (!NT_SUCCESS(KeGetProcessorNumberFromIndex(idx, &procNum))) {
                    continue;
                }

                GROUP_AFFINITY aff = { 0 };
                GROUP_AFFINITY oldAff = { 0 };
                aff.Group = procNum.Group;
                aff.Mask = ((KAFFINITY)1ULL) << procNum.Number;

                KeSetSystemGroupAffinityThread(&aff, &oldAff);
                UINT64 thermStatus = 0;
                BOOLEAN ok = SafeReadMsr(MSR_IA32_THERM_STATUS, &thermStatus);
                KeRevertToUserGroupAffinityThread(&oldAff);

                if (ok && ((thermStatus >> 31) & 1ULL) != 0) {
                    INT32 readout = (INT32)((thermStatus >> 16) & 0x7FULL);
                    INT32 tC = tjMax - readout;
                    out->coreTempsC[out->coreTempCount++] = tC;
                    if (tC > maxTemp) {
                        maxTemp = tC;
                    }
                    if ((thermStatus & 1ULL) != 0) {
                        out->thermalThrottling = 1;
                    }
                    if (((thermStatus >> 2) & 1ULL) != 0) {
                        out->prochotActive = 1;
                    }
                }
            }

            if (out->coreTempCount > 0) {
                out->tjMaxC = tjMax;
                out->cpuTempC = maxTemp;
                out->tempSupported = 1;
            }
        }

        // 3б. Споживання ЦП у ватах (Intel RAPL)
        UINT64 raplUnit = 0, raplEnergy = 0;
        if (SafeReadMsr(MSR_INTEL_RAPL_POWER_UNIT, &raplUnit) &&
            SafeReadMsr(MSR_INTEL_PKG_ENERGY_STATUS, &raplEnergy)) {
            UINT8 esu = (UINT8)((raplUnit >> 8) & 0x1FULL);
            if (esu > 0 && esu <= 31 && raplEnergy != 0) {
                out->raplEnergyUnitShift = esu;
                out->raplEnergyRaw = (UINT32)(raplEnergy & 0xFFFFFFFFULL);
                out->raplSupported = 1;
            }
        }

        // 3в. Напруга ядра Vcore (Intel Haswell+)
        UINT64 perfStatus = 0;
        if (SafeReadMsr(MSR_IA32_PERF_STATUS, &perfStatus)) {
            UINT32 rawV = (UINT32)((perfStatus >> 32) & 0xFFFFULL);
            UINT32 mv = (rawV * 1000U) / 8192U;
            if (mv >= 400U && mv <= 1700U) {
                out->vcoreMv = mv;
                out->vcoreSupported = 1;
            }
        }
    }
    else if (isAmd) {
        __cpuid(cpuInfo, 1);
        UINT32 baseFam = ((UINT32)cpuInfo[0] >> 8) & 0xFU;
        UINT32 extFam = ((UINT32)cpuInfo[0] >> 20) & 0xFFU;
        UINT32 family = (baseFam == 0xFU) ? (baseFam + extFam) : baseFam;

        if (family >= 0x17U) {
            // Температура AMD Ryzen (PCI SMN)
            __try {
                __outdword(0xCF8, 0x80000000U);
                UINT32 hostBridge = __indword(0xCFC);
                if ((hostBridge & 0xFFFFU) == 0x1022U) {
                    __outdword(0xCF8, 0x80000060U);
                    __outdword(0xCFC, 0x00059800U);
                    __outdword(0xCF8, 0x80000064U);
                    UINT32 smnVal = __indword(0xCFC);

                    if (smnVal != 0 && smnVal != 0xFFFFFFFFU) {
                        INT32 tempC = (INT32)(((smnVal >> 21) & 0x7FFU) / 8U);
                        if ((smnVal & (1U << 19)) != 0) {
                            tempC -= 49;
                        }
                        if (tempC > 0 && tempC < 125) {
                            out->cpuTempC = tempC;
                            out->tjMaxC = 95;
                            out->tempSupported = 1;
                            out->thermalThrottling = (tempC >= 95) ? 1 : 0;
                        }
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                out->tempSupported = 0;
            }

            // Споживання AMD Ryzen у ватах (RAPL)
            UINT64 raplUnit = 0, raplEnergy = 0;
            if (SafeReadMsr(MSR_AMD_PWR_UNIT, &raplUnit) &&
                SafeReadMsr(MSR_AMD_PKG_ENERGY_STAT, &raplEnergy)) {
                UINT8 esu = (UINT8)((raplUnit >> 8) & 0x1FULL);
                if (esu > 0 && esu <= 31 && raplEnergy != 0) {
                    out->raplEnergyUnitShift = esu;
                    out->raplEnergyRaw = (UINT32)(raplEnergy & 0xFFFFFFFFULL);
                    out->raplSupported = 1;
                }
            }
        }
    }
}

NTSTATUS DispatchCreateClose(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);

    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

NTSTATUS DispatchDeviceControl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);

    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    ULONG_PTR bytesReturned = 0;

    if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_PCINFO_GET_TELEMETRY) {
        if (stack->Parameters.DeviceIoControl.OutputBufferLength < sizeof(PCINFO_RING0_TELEMETRY)) {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        else {
            PPCINFO_RING0_TELEMETRY outBuf =
                (PPCINFO_RING0_TELEMETRY)Irp->AssociatedIrp.SystemBuffer;
            CollectRing0Telemetry(outBuf);
            bytesReturned = sizeof(PCINFO_RING0_TELEMETRY);
            status = STATUS_SUCCESS;
        }
    }

    Irp->IoStatus.Status = status;
    Irp->IoStatus.Information = bytesReturned;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

VOID DriverUnload(PDRIVER_OBJECT DriverObject)
{
    UNICODE_STRING symLink;
    RtlInitUnicodeString(&symLink, PCINFO_SYMLINK_NAME);
    IoDeleteSymbolicLink(&symLink);

    if (DriverObject->DeviceObject != NULL) {
        IoDeleteDevice(DriverObject->DeviceObject);
    }

    KdPrint(("PcInfoDrv: Driver unloaded\n"));
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    UNREFERENCED_PARAMETER(RegistryPath);

    UNICODE_STRING devName;
    UNICODE_STRING symLink;
    PDEVICE_OBJECT deviceObject = NULL;
    NTSTATUS status;

    RtlInitUnicodeString(&devName, PCINFO_DEVICE_NAME);
    RtlInitUnicodeString(&symLink, PCINFO_SYMLINK_NAME);

    status = IoCreateDevice(
        DriverObject,
        0,
        &devName,
        FILE_DEVICE_UNKNOWN,
        FILE_DEVICE_SECURE_OPEN,
        FALSE,
        &deviceObject
    );
    if (!NT_SUCCESS(status)) {
        KdPrint(("PcInfoDrv: IoCreateDevice failed (0x%08X)\n", status));
        return status;
    }

    status = IoCreateSymbolicLink(&symLink, &devName);
    if (!NT_SUCCESS(status)) {
        KdPrint(("PcInfoDrv: IoCreateSymbolicLink failed (0x%08X)\n", status));
        IoDeleteDevice(deviceObject);
        return status;
    }

    DriverObject->MajorFunction[IRP_MJ_CREATE] = DispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = DispatchCreateClose;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = DispatchDeviceControl;
    DriverObject->DriverUnload = DriverUnload;

    KdPrint(("PcInfoDrv: Driver loaded successfully\n"));
    return STATUS_SUCCESS;
}