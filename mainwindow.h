#pragma once

#include <QMainWindow>
#include "core/SystemInfoTypes.h"

class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTimer;
class QFrame;
class QResizeEvent;

class MainWindow : public QMainWindow
{
    Q_OBJECT

protected:
    void resizeEvent(QResizeEvent *event) override;

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void startAsyncScan();
    void updateLiveMetrics();
    void copyTableCell(int row, int col);

private:
    void setupUiLayout();
    QTableWidget *createInfoTable(const QStringList &headers);
    void populateKeyValueTable(QTableWidget *table, const QList<QPair<QString, QString>> &rows);
    void populateAllPages(const SystemSnapshot &snap);
    double readCpuUsagePercent();
    double readCurrentCpuFreqGHz();

    void *m_pdhQuery = nullptr;
    void *m_pdhCpuPerfCounter = nullptr;

    void setupAssistant();
    void updateAssistantContent(int pageIndex);
    void repositionAssistant();

    SystemSnapshot m_snapshot;
    bool m_isScanning = false;

    quint64 m_prevIdleTime = 0;
    quint64 m_prevKernelTime = 0;
    quint64 m_prevUserTime = 0;
    bool m_hasPrevCpuSample = false;

    QPushButton *m_refreshBtn = nullptr;
    QLabel *m_scanStatusLabel = nullptr;
    QListWidget *m_navList = nullptr;
    QStackedWidget *m_pages = nullptr;

    QProgressBar *m_cpuBar = nullptr;
    QProgressBar *m_ramBar = nullptr;
    QLabel *m_cpuLiveLabel = nullptr;
    QLabel *m_ramLiveLabel = nullptr;
    QLabel *m_uptimeLabel = nullptr;
    QProgressBar *m_ramPageBar = nullptr;
    QLabel *m_ramPageLabel = nullptr;

    QTableWidget *m_overviewTable = nullptr;
    QTableWidget *m_cpuTable = nullptr;
    QTableWidget *m_ramModulesTable = nullptr;
    QTableWidget *m_gpuTable = nullptr;
    QTableWidget *m_physDisksTable = nullptr;
    QTableWidget *m_logDisksTable = nullptr;
    QTableWidget *m_networkTable = nullptr;
    QTableWidget *m_osBoardTable = nullptr;
    QTableWidget *m_benchmarkTable = nullptr;

    QTimer *m_liveTimer = nullptr;
    QPushButton *m_assistantBtn = nullptr;
    QFrame *m_assistantBubble = nullptr;
    QLabel *m_assistantTitle = nullptr;
    QLabel *m_assistantText = nullptr;
};
