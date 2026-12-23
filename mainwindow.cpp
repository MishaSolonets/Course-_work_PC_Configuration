#include "mainwindow.h"
#include "core/SystemInfoCollector.h"
#include "StressTestWidget.h"

#include <QClipboard>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMetaObject>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTableWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QIcon>
#include <QResizeEvent>

#include <windows.h>
#include <pdh.h>

namespace {

QString safeText(const QString &value)
{
    return value.trimmed().isEmpty() ? QStringLiteral("—") : value.trimmed();
}

quint64 fileTimeToUInt64(const FILETIME &ft)
{
    return (static_cast<quint64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

QWidget *wrapPage(const QString &title, const QString &subtitle, QWidget *content)
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);

    auto *titleLbl = new QLabel(title);
    titleLbl->setObjectName("pageTitle");
    layout->addWidget(titleLbl);

    if (!subtitle.isEmpty()) {
        auto *subLbl = new QLabel(subtitle);
        subLbl->setObjectName("pageSubtitle");
        layout->addWidget(subLbl);
    }

    layout->addWidget(content, 1);
    return page;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("Монітор конфігурації ПК"));
    resize(1080, 680);
    setMinimumSize(860, 560);

    setupUiLayout();

    if (PdhOpenQueryW(nullptr, 0, reinterpret_cast<PDH_HQUERY *>(&m_pdhQuery)) == ERROR_SUCCESS) {
        if (PdhAddEnglishCounterW(
                reinterpret_cast<PDH_HQUERY>(m_pdhQuery),
                L"\\Processor Information(_Total)\\% Processor Performance",
                0,
                reinterpret_cast<PDH_HCOUNTER *>(&m_pdhCpuPerfCounter)) == ERROR_SUCCESS) {
            PdhCollectQueryData(reinterpret_cast<PDH_HQUERY>(m_pdhQuery));
        }
    }

    m_liveTimer = new QTimer(this);
    m_liveTimer->setInterval(1000);
    connect(m_liveTimer, &QTimer::timeout, this, &MainWindow::updateLiveMetrics);
    m_liveTimer->start();

    updateLiveMetrics();
    startAsyncScan();
}

MainWindow::~MainWindow()
{
    if (m_pdhQuery) {
        PdhCloseQuery(reinterpret_cast<PDH_HQUERY>(m_pdhQuery));
    }
}

void MainWindow::setupUiLayout()
{
    auto *central = new QWidget(this);
    setCentralWidget(central);

    auto *rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // Верхня панель
    auto *topBar = new QFrame;
    topBar->setObjectName("topBar");
    auto *topLayout = new QHBoxLayout(topBar);
    topLayout->setContentsMargins(18, 10, 18, 10);

    auto *appTitle = new QLabel(QStringLiteral("Конфігурація комп'ютера"));
    appTitle->setObjectName("appTitle");

    m_scanStatusLabel = new QLabel(QStringLiteral("Готово"));
    m_scanStatusLabel->setObjectName("statusHint");

    m_refreshBtn = new QPushButton(QStringLiteral("Оновити дані"));
    m_refreshBtn->setObjectName("primaryBtn");
    m_refreshBtn->setCursor(Qt::PointingHandCursor);
    connect(m_refreshBtn, &QPushButton::clicked, this, &MainWindow::startAsyncScan);

    topLayout->addWidget(appTitle);
    topLayout->addStretch();
    topLayout->addWidget(m_scanStatusLabel);
    topLayout->addSpacing(12);
    topLayout->addWidget(m_refreshBtn);
    rootLayout->addWidget(topBar);

    // Бічне меню + сторінки
    auto *bodyLayout = new QHBoxLayout;
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(0);

    m_navList = new QListWidget;
    m_navList->setObjectName("navList");
    m_navList->setFixedWidth(210);
    m_navList->setIconSize(QSize(18, 18));

    const QList<QPair<QString, QString>> navItems = {
        {QStringLiteral("Огляд системи"),     QStringLiteral(":/assets/icons/summary.svg")},
        {QStringLiteral("Процесор (CPU)"),    QStringLiteral(":/assets/icons/cpu.svg")},
        {QStringLiteral("Пам'ять (RAM)"),     QStringLiteral(":/assets/icons/memory-stick.svg")},
        {QStringLiteral("Відеосистема (GPU)"),QStringLiteral(":/assets/icons/gpu.svg")},
        {QStringLiteral("Накопичувачі"),      QStringLiteral(":/assets/icons/hard-drive.svg")},
        {QStringLiteral("Мережеві адаптери"), QStringLiteral(":/assets/icons/network.svg")},
        {QStringLiteral("ОС та мат. плата"),  QStringLiteral(":/assets/icons/motherboard.svg")},
        {QStringLiteral("Бенчмарк API"),      QStringLiteral(":/assets/icons/file-text-sparkles.svg")}
    };

    for (const auto &item : navItems) {
        m_navList->addItem(new QListWidgetItem(QIcon(item.second), item.first));
    }

    m_pages = new QStackedWidget;
    connect(m_navList, &QListWidget::currentRowChanged, m_pages, &QStackedWidget::setCurrentIndex);

    // 0. Огляд системи
    {
        auto *content = new QWidget;
        auto *lay = new QVBoxLayout(content);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(14);

        auto *cardsFrame = new QFrame;
        cardsFrame->setObjectName("card");
        auto *grid = new QGridLayout(cardsFrame);
        grid->setContentsMargins(16, 14, 16, 14);
        grid->setHorizontalSpacing(18);
        grid->setVerticalSpacing(8);

        m_cpuLiveLabel = new QLabel(QStringLiteral("Завантаження CPU: 0%"));
        m_cpuBar = new QProgressBar;
        m_cpuBar->setRange(0, 100);
        m_cpuBar->setTextVisible(false);
        m_cpuBar->setFixedHeight(10);

        m_ramLiveLabel = new QLabel(QStringLiteral("Оперативна пам'ять: —"));
        m_ramBar = new QProgressBar;
        m_ramBar->setRange(0, 100);
        m_ramBar->setTextVisible(false);
        m_ramBar->setFixedHeight(10);

        m_uptimeLabel = new QLabel(QStringLiteral("Час роботи ОС: —"));
        m_uptimeLabel->setObjectName("pageSubtitle");

        grid->addWidget(m_cpuLiveLabel, 0, 0);
        grid->addWidget(m_ramLiveLabel, 0, 1);
        grid->addWidget(m_cpuBar, 1, 0);
        grid->addWidget(m_ramBar, 1, 1);
        grid->addWidget(m_uptimeLabel, 2, 0, 1, 2);

        m_overviewTable = createInfoTable({QStringLiteral("Компонент"), QStringLiteral("Конфігурація")});
        lay->addWidget(cardsFrame);
        lay->addWidget(m_overviewTable, 1);

        m_pages->addWidget(wrapPage(
            QStringLiteral("Огляд системи"),
            QStringLiteral("Зведена конфігурація апаратного та програмного забезпечення (подвійний клік по комірці — копіювати)"),
            content));
    }

    // 1. Процесор
    m_cpuTable = createInfoTable({QStringLiteral("Параметр"), QStringLiteral("Значення")});
    m_pages->addWidget(wrapPage(
        QStringLiteral("Процесор (CPU)"),
        QStringLiteral("Джерела даних: інструкція __cpuid, WinAPI (GetNativeSystemInfo), WMI (Win32_Processor)"),
        m_cpuTable));

    // 2. Пам'ять (RAM)
    {
        auto *content = new QWidget;
        auto *lay = new QVBoxLayout(content);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(12);

        auto *ramCard = new QFrame;
        ramCard->setObjectName("card");
        auto *cardLay = new QVBoxLayout(ramCard);
        cardLay->setContentsMargins(16, 12, 16, 12);
        m_ramPageLabel = new QLabel(QStringLiteral("Використання пам'яті: —"));
        m_ramPageBar = new QProgressBar;
        m_ramPageBar->setRange(0, 100);
        m_ramPageBar->setTextVisible(false);
        m_ramPageBar->setFixedHeight(10);
        cardLay->addWidget(m_ramPageLabel);
        cardLay->addWidget(m_ramPageBar);

        m_ramModulesTable = createInfoTable({
            QStringLiteral("Слот"), QStringLiteral("Виробник"), QStringLiteral("Тип"),
            QStringLiteral("Обсяг"), QStringLiteral("Частота"), QStringLiteral("Парт-номер")
        });
        lay->addWidget(ramCard);
        lay->addWidget(m_ramModulesTable, 1);

        m_pages->addWidget(wrapPage(
            QStringLiteral("Оперативна пам'ять (RAM)"),
            QStringLiteral("Джерела даних: WinAPI (GlobalMemoryStatusEx), WMI (Win32_PhysicalMemory)"),
            content));
    }

    // 3. Відеосистема
    m_gpuTable = createInfoTable({
        QStringLiteral("Відеоадаптер"), QStringLiteral("Виділена VRAM"),
        QStringLiteral("Версія драйвера"), QStringLiteral("Дисплей")
    });
    m_pages->addWidget(wrapPage(
        QStringLiteral("Відеосистема (GPU)"),
        QStringLiteral("Джерела даних: DXGI (IDXGIFactory1), WinAPI (EnumDisplaySettingsW), WMI (Win32_VideoController)"),
        m_gpuTable));

    // 4. Накопичувачі
    {
        auto *content = new QWidget;
        auto *lay = new QVBoxLayout(content);
        lay->setContentsMargins(0, 0, 0, 0);
        lay->setSpacing(10);

        auto *lblPhys = new QLabel(QStringLiteral("Фізичні накопичувачі"));
        lblPhys->setObjectName("sectionLabel");
        m_physDisksTable = createInfoTable({
            QStringLiteral("Модель"), QStringLiteral("Інтерфейс"),
            QStringLiteral("Обсяг"), QStringLiteral("Статус")
        });

        auto *lblLog = new QLabel(QStringLiteral("Логічні розділи"));
        lblLog->setObjectName("sectionLabel");
        m_logDisksTable = createInfoTable({
            QStringLiteral("Диск"), QStringLiteral("Мітка"), QStringLiteral("Тип"),
            QStringLiteral("ФС"), QStringLiteral("Загалом"), QStringLiteral("Вільно"), QStringLiteral("Зайнято")
        });

        lay->addWidget(lblPhys);
        lay->addWidget(m_physDisksTable, 1);
        lay->addWidget(lblLog);
        lay->addWidget(m_logDisksTable, 2);

        m_pages->addWidget(wrapPage(
            QStringLiteral("Накопичувачі та розділи"),
            QStringLiteral("Джерела даних: WMI (Win32_DiskDrive), WinAPI (GetLogicalDriveStringsW, GetDiskFreeSpaceExW)"),
            content));
    }

    // 5. Мережа
    m_networkTable = createInfoTable({
        QStringLiteral("Інтерфейс"), QStringLiteral("Статус"), QStringLiteral("IPv4"),
        QStringLiteral("MAC-адреса"), QStringLiteral("Швидкість"), QStringLiteral("Опис")
    });
    m_pages->addWidget(wrapPage(
        QStringLiteral("Мережеві адаптери"),
        QStringLiteral("Джерело даних: IP Helper API (GetAdaptersAddresses)"),
        m_networkTable));

    // 6. ОС та плата
    m_osBoardTable = createInfoTable({QStringLiteral("Параметр"), QStringLiteral("Значення")});
    m_pages->addWidget(wrapPage(
        QStringLiteral("Операційна система, плата та BIOS"),
        QStringLiteral("Джерела даних: WinAPI (GetComputerNameW, GetTickCount64), WMI (Win32_OperatingSystem, Win32_BaseBoard, Win32_BIOS)"),
        m_osBoardTable));

    // 7. Бенчмарк API
    m_benchmarkTable = createInfoTable({
        QStringLiteral("Підсистема"), QStringLiteral("Використані системні API"), QStringLiteral("Час опитування")
    });
    m_pages->addWidget(wrapPage(
        QStringLiteral("Бенчмарк системних інтерфейсів"),
        QStringLiteral("Фактичний час збору інформації кожним модулем під час останнього сканування"),
        m_benchmarkTable));

    bodyLayout->addWidget(m_navList);
    bodyLayout->addWidget(m_pages, 1);
    rootLayout->addLayout(bodyLayout, 1);

    setupAssistant();
    connect(m_navList, &QListWidget::currentRowChanged, this, &MainWindow::updateAssistantContent);

    m_navList->setCurrentRow(0);
    statusBar()->showMessage(QStringLiteral("Ініціалізація..."));

    auto *stressItem = new QListWidgetItem(QIcon(":/assets/icons/cpu.svg"), QStringLiteral("Стрес-тест"));
    m_navList->addItem(stressItem);
    m_pages->addWidget(new StressTestWidget(this));
}

QTableWidget *MainWindow::createInfoTable(const QStringList &headers)
{
    auto *table = new QTableWidget(0, headers.size());
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setSectionResizeMode(headers.size() > 2 ? QHeaderView::Stretch : QHeaderView::Interactive);
    table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    connect(table, &QTableWidget::cellDoubleClicked, this, &MainWindow::copyTableCell);

    return table;
}

void MainWindow::populateKeyValueTable(QTableWidget *table, const QList<QPair<QString, QString>> &rows)
{
    table->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        auto *keyItem = new QTableWidgetItem(rows[i].first);
        keyItem->setForeground(QColor("#94a3b8"));
        auto *valItem = new QTableWidgetItem(safeText(rows[i].second));
        table->setItem(i, 0, keyItem);
        table->setItem(i, 1, valItem);
    }
    table->setColumnWidth(0, 260);
    table->resizeRowsToContents();
}

void MainWindow::startAsyncScan()
{
    if (m_isScanning) return;
    m_isScanning = true;
    m_refreshBtn->setEnabled(false);
    m_scanStatusLabel->setText(QStringLiteral("Сканування системи..."));
    statusBar()->showMessage(QStringLiteral("Збір даних через WinAPI, WMI, DXGI та IP Helper API..."));

    QPointer<MainWindow> self(this);
    QThread *worker = QThread::create([self]() {
        SystemInfoCollector collector;
        SystemSnapshot snap = collector.collectAll();
        if (!self) return;
        QMetaObject::invokeMethod(self, [self, snap]() {
            if (!self) return;
            self->m_snapshot = snap;
            self->populateAllPages(snap);
            self->m_isScanning = false;
            self->m_refreshBtn->setEnabled(true);
            self->m_scanStatusLabel->setText(
                QStringLiteral("Оновлено за %1 мс").arg(snap.totalQueryTimeMs, 0, 'f', 1));
            self->statusBar()->showMessage(
                snap.wmiAvailable
                    ? QStringLiteral("Сканування завершено успішно (%1 мс)").arg(snap.totalQueryTimeMs, 0, 'f', 1)
                    : QStringLiteral("Увага: WMI недоступний (%1)").arg(snap.wmiError));
        }, Qt::QueuedConnection);
    });
    connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
}

void MainWindow::populateAllPages(const SystemSnapshot &s)
{
    // 0. Огляд
    QStringList gpuNames;
    for (const auto &g : s.gpus) {
        gpuNames << QStringLiteral("%1 (%2 МБ)").arg(g.name).arg(g.dedicatedVramMB, 0, 'f', 0);
    }
    populateKeyValueTable(m_overviewTable, {
                                               {QStringLiteral("Операційна система"), QStringLiteral("%1 (%2, збірка %3)").arg(safeText(s.osAndBoard.osName), safeText(s.osAndBoard.osArchitecture), safeText(s.osAndBoard.osBuild))},
                                               {QStringLiteral("Ім'я комп'ютера"), s.osAndBoard.computerName},
                                               {QStringLiteral("Процесор"), QStringLiteral("%1 (%2 ядер / %3 потоків)").arg(safeText(s.cpu.name)).arg(s.cpu.physicalCores).arg(s.cpu.logicalProcessors)},
                                               {QStringLiteral("Оперативна пам'ять"), QStringLiteral("%1 ГБ (%2 модулів)").arg(s.ram.totalGB, 0, 'f', 2).arg(s.ram.modules.size())},
                                               {QStringLiteral("Відеоадаптери"), gpuNames.join(QStringLiteral("; "))},
                                               {QStringLiteral("Материнська плата"), QStringLiteral("%1 %2").arg(s.osAndBoard.boardManufacturer, s.osAndBoard.boardProduct).trimmed()},
                                               {QStringLiteral("BIOS"), QStringLiteral("%1 (%2)").arg(safeText(s.osAndBoard.biosVersion), safeText(s.osAndBoard.biosReleaseDate))},
                                               {QStringLiteral("Накопичувачі"), QStringLiteral("Фізичних: %1 | Логічних розділів: %2").arg(s.storage.physicalDisks.size()).arg(s.storage.logicalDisks.size())}
                                           });

    // 1. CPU
    populateKeyValueTable(m_cpuTable, {
                                          {QStringLiteral("Назва процесора"), s.cpu.name},
                                          {QStringLiteral("Виробник (CPUID)"), s.cpu.vendor},
                                          {QStringLiteral("Архітектура"), s.cpu.architecture},
                                          {QStringLiteral("Сокет"), s.cpu.socket},
                                          {QStringLiteral("Фізичні ядра"), QString::number(s.cpu.physicalCores)},
                                          {QStringLiteral("Логічні процесори"), QString::number(s.cpu.logicalProcessors)},
                                          {QStringLiteral("Базова частота"), QStringLiteral("%1 МГц (%2 ГГц)").arg(s.cpu.maxClockMHz).arg(s.cpu.maxClockMHz / 1000.0, 0, 'f', 2)},
                                          {QStringLiteral("Макс. частота (Turbo)"), s.cpu.turboClockMHz > 0 ? QStringLiteral("%1 МГц (%2 ГГц)").arg(s.cpu.turboClockMHz).arg(s.cpu.turboClockMHz / 1000.0, 0, 'f', 2) : QStringLiteral("—")},
                                          {QStringLiteral("Кеш L2"), s.cpu.l2CacheKB > 0 ? QStringLiteral("%1 КБ").arg(s.cpu.l2CacheKB) : QStringLiteral("—")},
                                          {QStringLiteral("Кеш L3"), s.cpu.l3CacheKB > 0 ? QStringLiteral("%1 КБ").arg(s.cpu.l3CacheKB) : QStringLiteral("—")},
                                          {QStringLiteral("Набори інструкцій"), s.cpu.instructionSets.join(QStringLiteral(", "))}
                                      });

    // 2. RAM модулі
    m_ramModulesTable->setRowCount(s.ram.modules.size());
    for (int i = 0; i < s.ram.modules.size(); ++i) {
        const auto &m = s.ram.modules[i];
        m_ramModulesTable->setItem(i, 0, new QTableWidgetItem(safeText(m.slot)));
        m_ramModulesTable->setItem(i, 1, new QTableWidgetItem(safeText(m.manufacturer)));
        m_ramModulesTable->setItem(i, 2, new QTableWidgetItem(safeText(m.memoryType)));
        m_ramModulesTable->setItem(i, 3, new QTableWidgetItem(QStringLiteral("%1 ГБ").arg(m.capacityGB, 0, 'f', 1)));
        m_ramModulesTable->setItem(i, 4, new QTableWidgetItem(m.speedMHz > 0 ? QStringLiteral("%1 МГц").arg(m.speedMHz) : QStringLiteral("—")));
        m_ramModulesTable->setItem(i, 5, new QTableWidgetItem(safeText(m.partNumber)));
    }

    // 3. GPU
    m_gpuTable->setRowCount(s.gpus.size());
    for (int i = 0; i < s.gpus.size(); ++i) {
        const auto &g = s.gpus[i];
        const QString vramStr = g.dedicatedVramMB >= 1024.0
                                    ? QStringLiteral("%1 ГБ (%2 МБ)").arg(g.dedicatedVramMB / 1024.0, 0, 'f', 2).arg(g.dedicatedVramMB, 0, 'f', 0)
                                    : QStringLiteral("%1 МБ").arg(g.dedicatedVramMB, 0, 'f', 0);
        const QString dispStr = g.refreshRateHz > 0
                                    ? QStringLiteral("%1 @ %2 Гц").arg(g.currentResolution).arg(g.refreshRateHz)
                                    : g.currentResolution;

        m_gpuTable->setItem(i, 0, new QTableWidgetItem(safeText(g.name)));
        m_gpuTable->setItem(i, 1, new QTableWidgetItem(vramStr));
        m_gpuTable->setItem(i, 2, new QTableWidgetItem(safeText(g.driverVersion)));
        m_gpuTable->setItem(i, 3, new QTableWidgetItem(dispStr));
    }

    // 4. Диски
    m_physDisksTable->setRowCount(s.storage.physicalDisks.size());
    for (int i = 0; i < s.storage.physicalDisks.size(); ++i) {
        const auto &d = s.storage.physicalDisks[i];
        m_physDisksTable->setItem(i, 0, new QTableWidgetItem(safeText(d.model)));
        m_physDisksTable->setItem(i, 1, new QTableWidgetItem(safeText(d.interfaceType)));
        m_physDisksTable->setItem(i, 2, new QTableWidgetItem(QStringLiteral("%1 ГБ").arg(d.sizeGB, 0, 'f', 1)));
        m_physDisksTable->setItem(i, 3, new QTableWidgetItem(safeText(d.status)));
    }

    m_logDisksTable->setRowCount(s.storage.logicalDisks.size());
    for (int i = 0; i < s.storage.logicalDisks.size(); ++i) {
        const auto &ld = s.storage.logicalDisks[i];
        m_logDisksTable->setItem(i, 0, new QTableWidgetItem(ld.driveLetter));
        m_logDisksTable->setItem(i, 1, new QTableWidgetItem(safeText(ld.volumeName)));
        m_logDisksTable->setItem(i, 2, new QTableWidgetItem(ld.driveType));
        m_logDisksTable->setItem(i, 3, new QTableWidgetItem(safeText(ld.fileSystem)));
        m_logDisksTable->setItem(i, 4, new QTableWidgetItem(QStringLiteral("%1 ГБ").arg(ld.totalGB, 0, 'f', 1)));
        m_logDisksTable->setItem(i, 5, new QTableWidgetItem(QStringLiteral("%1 ГБ").arg(ld.freeGB, 0, 'f', 1)));
        m_logDisksTable->setItem(i, 6, new QTableWidgetItem(QStringLiteral("%1%").arg(ld.usedPercent)));
    }

    // 5. Мережа
    m_networkTable->setRowCount(s.networkAdapters.size());
    for (int i = 0; i < s.networkAdapters.size(); ++i) {
        const auto &na = s.networkAdapters[i];
        auto *statusItem = new QTableWidgetItem(na.status);
        statusItem->setForeground(na.status == QStringLiteral("Підключено") ? QColor("#4ade80") : QColor("#94a3b8"));
        m_networkTable->setItem(i, 0, new QTableWidgetItem(safeText(na.name)));
        m_networkTable->setItem(i, 1, statusItem);
        m_networkTable->setItem(i, 2, new QTableWidgetItem(safeText(na.ipv4Addresses.join(QStringLiteral(", ")))));
        m_networkTable->setItem(i, 3, new QTableWidgetItem(safeText(na.macAddress)));
        m_networkTable->setItem(i, 4, new QTableWidgetItem(na.speedMbps > 0 ? QStringLiteral("%1 Мбіт/с").arg(na.speedMbps, 0, 'f', 0) : QStringLiteral("—")));
        m_networkTable->setItem(i, 5, new QTableWidgetItem(safeText(na.description)));
    }

    // 6. ОС та плата
    populateKeyValueTable(m_osBoardTable, {
                                              {QStringLiteral("Операційна система"), s.osAndBoard.osName},
                                              {QStringLiteral("Версія ОС"), s.osAndBoard.osVersion},
                                              {QStringLiteral("Номер збірки (Build)"), s.osAndBoard.osBuild},
                                              {QStringLiteral("Розрядність ОС"), s.osAndBoard.osArchitecture},
                                              {QStringLiteral("Ім'я комп'ютера"), s.osAndBoard.computerName},
                                              {QStringLiteral("Виробник мат. плати"), s.osAndBoard.boardManufacturer},
                                              {QStringLiteral("Модель мат. плати"), s.osAndBoard.boardProduct},
                                              {QStringLiteral("Виробник BIOS"), s.osAndBoard.biosManufacturer},
                                              {QStringLiteral("Версія BIOS"), s.osAndBoard.biosVersion},
                                              {QStringLiteral("Дата релізу BIOS"), s.osAndBoard.biosReleaseDate}
                                          });

    // 7. Бенчмарк API
    const QList<QStringList> benchRows = {
        {QStringLiteral("Процесор (CPU)"), QStringLiteral("__cpuid + WinAPI + WMI"), QStringLiteral("%1 мс").arg(s.cpu.queryTimeMs, 0, 'f', 2)},
        {QStringLiteral("Оперативна пам'ять (RAM)"), QStringLiteral("WinAPI + WMI"), QStringLiteral("%1 мс").arg(s.ram.queryTimeMs, 0, 'f', 2)},
        {QStringLiteral("Відеосистема (GPU)"), QStringLiteral("DXGI + WinAPI + WMI"), QStringLiteral("%1 мс").arg(s.gpuQueryTimeMs, 0, 'f', 2)},
        {QStringLiteral("Накопичувачі"), QStringLiteral("WMI + WinAPI"), QStringLiteral("%1 мс").arg(s.storage.queryTimeMs, 0, 'f', 2)},
        {QStringLiteral("Мережеві адаптери"), QStringLiteral("IP Helper API (без WMI)"), QStringLiteral("%1 мс").arg(s.networkQueryTimeMs, 0, 'f', 2)},
        {QStringLiteral("ОС, мат. плата та BIOS"), QStringLiteral("WinAPI + WMI"), QStringLiteral("%1 мс").arg(s.osAndBoard.queryTimeMs, 0, 'f', 2)},
        {QStringLiteral("Разом (з ініціалізацією COM/WMI)"), QStringLiteral("Повний цикл опитування"), QStringLiteral("%1 мс").arg(s.totalQueryTimeMs, 0, 'f', 2)}
    };
    m_benchmarkTable->setRowCount(benchRows.size());
    for (int i = 0; i < benchRows.size(); ++i) {
        for (int c = 0; c < 3; ++c) {
            m_benchmarkTable->setItem(i, c, new QTableWidgetItem(benchRows[i][c]));
        }
    }
}

double MainWindow::readCpuUsagePercent()
{
    FILETIME idleFt{}, kernelFt{}, userFt{};
    if (!GetSystemTimes(&idleFt, &kernelFt, &userFt)) return 0.0;

    const quint64 idle = fileTimeToUInt64(idleFt);
    const quint64 kernel = fileTimeToUInt64(kernelFt);
    const quint64 user = fileTimeToUInt64(userFt);

    double percent = 0.0;
    if (m_hasPrevCpuSample) {
        const quint64 dIdle = idle - m_prevIdleTime;
        const quint64 dTotal = (kernel - m_prevKernelTime) + (user - m_prevUserTime);
        if (dTotal > 0 && dTotal >= dIdle) {
            percent = (static_cast<double>(dTotal - dIdle) / static_cast<double>(dTotal)) * 100.0;
        }
    }

    m_prevIdleTime = idle;
    m_prevKernelTime = kernel;
    m_prevUserTime = user;
    m_hasPrevCpuSample = true;
    return percent;
}

double MainWindow::readCurrentCpuFreqGHz()
{
    if (!m_pdhQuery || !m_pdhCpuPerfCounter || m_snapshot.cpu.maxClockMHz == 0) {
        return 0.0;
    }
    if (PdhCollectQueryData(reinterpret_cast<PDH_HQUERY>(m_pdhQuery)) != ERROR_SUCCESS) {
        return 0.0;
    }
    PDH_FMT_COUNTERVALUE val{};
    if (PdhGetFormattedCounterValue(
            reinterpret_cast<PDH_HCOUNTER>(m_pdhCpuPerfCounter),
            PDH_FMT_DOUBLE, nullptr, &val) != ERROR_SUCCESS) {
        return 0.0;
    }
    return (m_snapshot.cpu.maxClockMHz * (val.doubleValue / 100.0)) / 1000.0;
}

void MainWindow::updateLiveMetrics()
{
    const int cpuPct = static_cast<int>(readCpuUsagePercent() + 0.5);
    m_cpuBar->setValue(cpuPct);
    const double freqGHz = readCurrentCpuFreqGHz();
    m_cpuLiveLabel->setText(freqGHz > 0.0 ? QStringLiteral("Завантаження CPU: %1%  |  %2 ГГц").arg(cpuPct).arg(freqGHz, 0, 'f', 2) : QStringLiteral("Завантаження CPU: %1%").arg(cpuPct));

    const RamInfo ram = SystemInfoCollector::collectLiveRam();
    const QString ramText = QStringLiteral("Оперативна пам'ять: %1 / %2 ГБ (%3%)")
                                .arg(ram.usedGB, 0, 'f', 2)
                                .arg(ram.totalGB, 0, 'f', 2)
                                .arg(ram.loadPercent);

    m_ramBar->setValue(static_cast<int>(ram.loadPercent));
    m_ramLiveLabel->setText(ramText);
    m_ramPageBar->setValue(static_cast<int>(ram.loadPercent));
    m_ramPageLabel->setText(ramText);

    m_uptimeLabel->setText(QStringLiteral("Час безперервної роботи ОС: %1")
                               .arg(SystemInfoCollector::formatUptime(GetTickCount64())));
}

void MainWindow::copyTableCell(int row, int col)
{
    auto *table = qobject_cast<QTableWidget *>(sender());
    if (!table) return;
    if (auto *item = table->item(row, col)) {
        QGuiApplication::clipboard()->setText(item->text());
        statusBar()->showMessage(QStringLiteral("Скопійовано в буфер: %1").arg(item->text()), 2500);
    }
}
void MainWindow::setupAssistant()
{
    // Кругла кнопка-аватарка помічника, прив'язана до centralWidget (плаває поверх інтерфейсу)
    m_assistantBtn = new QPushButton(centralWidget());
    m_assistantBtn->setObjectName("assistantBtn");
    m_assistantBtn->setFixedSize(96, 96);
    m_assistantBtn->setIcon(QIcon(QStringLiteral(":/assets/assistant.png")));
    m_assistantBtn->setIconSize(QSize(86, 86));
    m_assistantBtn->setCursor(Qt::PointingHandCursor);
    m_assistantBtn->setToolTip(QStringLiteral("Натисніть, щоб відкрити або сховати підказку"));

    // Спливаюча картка-хмарка з описом поточного розділу
    m_assistantBubble = new QFrame(centralWidget());
    m_assistantBubble->setObjectName("assistantBubble");
    m_assistantBubble->setFixedWidth(300);
    m_assistantBubble->hide();

    auto *lay = new QVBoxLayout(m_assistantBubble);
    lay->setContentsMargins(14, 12, 14, 12);
    lay->setSpacing(6);

    m_assistantTitle = new QLabel;
    m_assistantTitle->setObjectName("assistantTitle");
    m_assistantTitle->setWordWrap(true);

    m_assistantText = new QLabel;
    m_assistantText->setObjectName("assistantText");
    m_assistantText->setWordWrap(true);

    lay->addWidget(m_assistantTitle);
    lay->addWidget(m_assistantText);
    connect(m_pages, &QStackedWidget::currentChanged, this, &MainWindow::updateAssistantContent);
    connect(m_assistantBtn, &QPushButton::clicked, this, [this]() {
        updateAssistantContent(m_pages->currentIndex());
        m_assistantBubble->setVisible(!m_assistantBubble->isVisible());
        repositionAssistant();
    });

    updateAssistantContent(0);
    repositionAssistant();
}

void MainWindow::updateAssistantContent(int pageIndex)
{
    static const QList<QPair<QString, QString>> kHelp = {
        {QStringLiteral("Огляд системи"),
         QStringLiteral("Тут зібрана коротка зведена конфігурація вашого ПК та живі індикатори CPU/RAM. Подвійний клік по будь-якому рядку копіює його в буфер обміну.")},
        {QStringLiteral("Процесор (CPU)"),
         QStringLiteral("Відображає модель, ядра, кеш-пам'ять, набори інструкцій (SSE/AVX) та базову й Turbo-частоту, зчитані через __cpuid, SMBIOS і WMI.")},
        {QStringLiteral("Оперативна пам'ять (RAM)"),
         QStringLiteral("Показує поточне використання пам'яті та деталі кожної фізичної планки: слот, виробника, стандарт DDR і тактову частоту.")},
        {QStringLiteral("Відеосистема (GPU)"),
         QStringLiteral("Перелік усіх відеоадаптерів (вбудованих і дискретних) із точним обсягом VRAM через DXGI, версією драйвера та частотою дисплея.")},
        {QStringLiteral("Накопичувачі"),
         QStringLiteral("Угорі - фізичні диски (SSD/HDD/NVMe), нижче - логічні розділи з файловою системою та залишком вільного місця.")},
        {QStringLiteral("Мережеві адаптери"),
         QStringLiteral("Список мережевих інтерфейсів (Wi-Fi, Ethernet, віртуальні), їхній статус, IPv4, MAC-адреса та швидкість каналу.")},
        {QStringLiteral("ОС та материнська плата"),
         QStringLiteral("Версія і білд Windows, мережеве ім'я комп'ютера, модель материнської плати та версія прошивки BIOS/UEFI.")},
        {QStringLiteral("Бенчмарк системних API"),
         QStringLiteral("Показує фактичний час опитування кожної підсистеми в мілісекундах - зручно порівнювати швидкість WinAPI, DXGI, IP Helper API та WMI.")},
        {QStringLiteral("Стрес-тест (Ring 0)"),
         QStringLiteral("Ця вкладка дозволяє навантажити ЦП і перевірити ОЗП на помилки, а наш драйвер ядра PcInfoDrv.sys у реальному часі зчитує температуру ядер, споживання у ватах (RAPL), напругу Vcore та статус тротлінгу.")}
    };

    if (pageIndex < 0 || pageIndex >= kHelp.size()) return;
    m_assistantTitle->setText(kHelp[pageIndex].first);
    m_assistantText->setText(kHelp[pageIndex].second);
    repositionAssistant();
}

void MainWindow::repositionAssistant()
{
    if (!m_assistantBtn || !centralWidget()) return;
    const QRect area = centralWidget()->rect();
    const int margin = 16;

    // Помічник у лівому нижньому кутку під бічним меню (по центру панелі 210 px)
    const int navWidth = m_navList ? m_navList->width() : 210;
    const int btnX = (navWidth - m_assistantBtn->width()) / 2;
    const int btnY = area.bottom() - m_assistantBtn->height() - margin;
    m_assistantBtn->move(btnX, btnY);
    m_assistantBtn->raise();

    // Хмарка-підказка з'являється праворуч від аватарки
    if (m_assistantBubble && m_assistantBubble->isVisible()) {
        m_assistantBubble->adjustSize();
        m_assistantBubble->move(navWidth + 12,
                                area.bottom() - m_assistantBubble->height() - margin);
        m_assistantBubble->raise();
    }
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    repositionAssistant();
}
