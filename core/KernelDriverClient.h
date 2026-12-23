#pragma once

#include <QString>
#include "SharedIoctl.h"

class KernelDriverClient
{
public:
    KernelDriverClient() = default;
    ~KernelDriverClient();

    // Пошук PcInfoDrv.sys поруч із .exe або в підпапці driver/
    static QString findDriverFile();

    // Підключення до вже запущеного драйвера (\\.\PcInfoDrv)
    bool connect(QString *errorOut = nullptr);
    void disconnect();
    bool isConnected() const;

    // Реєстрація та запуск служби драйвера через Windows SCM (потрібні права адміна)
    bool loadAndStart(const QString &sysPath, QString *errorOut = nullptr);
    bool stopAndRemove(QString *errorOut = nullptr);

    // Запит телеметрії Ring 0 через DeviceIoControl
    bool queryTelemetry(PCINFO_RING0_TELEMETRY &out, QString *errorOut = nullptr);

private:
    static QString formatWinError(DWORD code);

    HANDLE m_handle = INVALID_HANDLE_VALUE;
};
