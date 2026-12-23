#pragma once

#include <QWidget>
#include <QTimer>
#include <atomic>
#include <thread>
#include <vector>

#include "core/KernelDriverClient.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QProgressBar;
class TelemetryGraphWidget;

class StressTestWidget : public QWidget
{
    Q_OBJECT

public:
    explicit StressTestWidget(QWidget *parent = nullptr);
    ~StressTestWidget() override;

private slots:
    void onConnectDriver();
    void onDisconnectDriver();
    void onToggleStressTest();
    void onTelemetryTick();

private:
    void setupUi();
    void startStressTest();
    void stopStressTest();
    void updateDriverUi(bool connected, const QString &message);
    void populateTelemetryTable(const PCINFO_RING0_TELEMETRY &t);
    TelemetryGraphWidget *m_graph = nullptr;
    int m_minTempC = 999;
    int m_maxTempC = -999;
    double m_maxWatts = 0.0;
    bool m_hasPrevRapl = false;
    UINT32 m_prevRaplEnergy = 0;
    qint64 m_prevRaplMs = 0;

    KernelDriverClient m_driver;
    QTimer m_timer;

    // Керування драйвером
    QLabel *m_driverStatusLabel = nullptr;
    QPushButton *m_btnConnectDrv = nullptr;
    QPushButton *m_btnDisconnectDrv = nullptr;

    // Керування стрес-тестом
    QCheckBox *m_chkCpu = nullptr;
    QSpinBox *m_spinThreads = nullptr;
    QCheckBox *m_chkRam = nullptr;
    QComboBox *m_comboRamMb = nullptr;
    QPushButton *m_btnToggleStress = nullptr;
    QLabel *m_stressStatusLabel = nullptr;
    QProgressBar *m_activityBar = nullptr;

    // Таблиця телеметрії Ring 0
    QTableWidget *m_telemetryTable = nullptr;

    // Робочі потоки стрес-тесту
    std::atomic<bool> m_running{false};
    std::atomic<quint64> m_ramVerifiedMb{0};
    std::atomic<quint64> m_ramErrors{0};
    std::atomic<double> m_ramBandwidthGbps{0.0};
    std::vector<std::thread> m_workers;
    qint64 m_stressStartMs = 0;
};
