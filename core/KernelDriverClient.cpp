#include "KernelDriverClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <winsvc.h>

static constexpr wchar_t kServiceName[] = L"PcInfoDrv";

KernelDriverClient::~KernelDriverClient()
{
    disconnect();
}

QString KernelDriverClient::findDriverFile()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + "/PcInfoDrv.sys",
        appDir + "/driver/PcInfoDrv.sys"
    };

    for (const QString &path : candidates) {
        if (QFileInfo::exists(path)) {
            return QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
        }
    }
    return {};
}

bool KernelDriverClient::connect(QString *errorOut)
{
    if (isConnected()) {
        return true;
    }

    m_handle = CreateFileW(
        PCINFO_USER_DEVICE_PATH,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
        );

    if (m_handle == INVALID_HANDLE_VALUE) {
        if (errorOut) {
            *errorOut = formatWinError(GetLastError());
        }
        return false;
    }
    return true;
}

void KernelDriverClient::disconnect()
{
    if (m_handle != INVALID_HANDLE_VALUE) {
        CloseHandle(m_handle);
        m_handle = INVALID_HANDLE_VALUE;
    }
}

bool KernelDriverClient::isConnected() const
{
    return m_handle != INVALID_HANDLE_VALUE;
}

bool KernelDriverClient::loadAndStart(const QString &sysPath, QString *errorOut)
{
    if (sysPath.isEmpty() || !QFileInfo::exists(sysPath)) {
        if (errorOut) {
            *errorOut = QStringLiteral("Файл PcInfoDrv.sys не знайдено поруч із програмою (або в папці driver/).");
        }
        return false;
    }

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!scm) {
        if (errorOut) {
            *errorOut = formatWinError(GetLastError());
        }
        return false;
    }

    const std::wstring widePath = QDir::toNativeSeparators(sysPath).toStdWString();
    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_ALL_ACCESS);
    if (!svc) {
        svc = CreateServiceW(
            scm,
            kServiceName,
            L"PC Configuration Ring-0 Telemetry Driver",
            SERVICE_ALL_ACCESS,
            SERVICE_KERNEL_DRIVER,
            SERVICE_DEMAND_START,
            SERVICE_ERROR_NORMAL,
            widePath.c_str(),
            nullptr, nullptr, nullptr, nullptr, nullptr
            );
    }

    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(scm);
        if (errorOut) {
            *errorOut = formatWinError(err);
        }
        return false;
    }

    bool ok = true;
    if (!StartServiceW(svc, 0, nullptr)) {
        const DWORD err = GetLastError();
        if (err != ERROR_SERVICE_ALREADY_RUNNING) {
            ok = false;
            if (errorOut) {
                *errorOut = formatWinError(err);
            }
        }
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);

    if (!ok) {
        return false;
    }
    return connect(errorOut);
}

bool KernelDriverClient::stopAndRemove(QString *errorOut)
{
    // Спочатку закриваємо дескриптор, щоб драйвер зміг коректно вивантажитись
    disconnect();

    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!scm) {
        if (errorOut) {
            *errorOut = formatWinError(GetLastError());
        }
        return false;
    }

    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_ALL_ACCESS);
    if (!svc) {
        CloseServiceHandle(scm);
        return true; // Служби вже немає
    }

    SERVICE_STATUS status{};
    ControlService(svc, SERVICE_CONTROL_STOP, &status);
    DeleteService(svc);

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return true;
}

bool KernelDriverClient::queryTelemetry(PCINFO_RING0_TELEMETRY &out, QString *errorOut)
{
    if (!isConnected() && !connect(errorOut)) {
        return false;
    }

    DWORD bytesReturned = 0;
    const BOOL ok = DeviceIoControl(
        m_handle,
        IOCTL_PCINFO_GET_TELEMETRY,
        nullptr, 0,
        &out, static_cast<DWORD>(sizeof(out)),
        &bytesReturned,
        nullptr
        );

    if (!ok || bytesReturned < sizeof(out)) {
        const DWORD err = GetLastError();
        disconnect();
        if (errorOut) {
            *errorOut = formatWinError(err);
        }
        return false;
    }
    return true;
}

QString KernelDriverClient::formatWinError(DWORD code)
{
    switch (code) {
    case ERROR_ACCESS_DENIED:
        return QStringLiteral("Недостатньо прав: запустіть програму від імені адміністратора.");
    case ERROR_FILE_NOT_FOUND:
        return QStringLiteral("Драйвер PcInfoDrv не запущено в системі.");
    case 577: // ERROR_INVALID_IMAGE_HASH
        return QStringLiteral("Windows заблокувала підпис драйвера (потрібен режим bcdedit /set testsigning on).");
    default:
        return QStringLiteral("Системна помилка Windows (код %1).").arg(code);
    }
}
