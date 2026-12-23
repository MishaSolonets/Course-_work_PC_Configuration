#include "StressTestWidget.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>
#include <cstdint>
#include <QProgressBar>
#include <QPainter>
#include <QPainterPath>

namespace {
QString hex64(UINT64 v)
{
    return QStringLiteral("0x%1").arg(v, 16, 16, QLatin1Char('0')).toUpper();
}
} // namespace

class TelemetryGraphWidget : public QWidget
{
public:
    explicit TelemetryGraphWidget(QWidget *parent = nullptr) : QWidget(parent)
    {
        setMinimumHeight(145);
    }

    void pushSample(double tempC, bool hasTemp, double watts, bool hasWatts)
    {
        m_temps.push_back(hasTemp ? tempC : -1.0);
        m_watts.push_back(hasWatts ? watts : -1.0);
        if (m_temps.size() > 60) {
            m_temps.removeFirst();
            m_watts.removeFirst();
        }
        update();
    }

    void clear()
    {
        m_temps.clear();
        m_watts.clear();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QRectF r = rect().adjusted(1, 1, -1, -1);
        p.setPen(QPen(QColor("#1E293B"), 1));
        p.setBrush(QColor("#0F172A"));
        p.drawRoundedRect(r, 10, 10);

        // Легенда зверху
        p.setFont(QFont("Segoe UI", 9, QFont::DemiBold));
        p.setPen(QColor("#F97316"));
        p.drawText(QRectF(14, 6, 170, 20), Qt::AlignVCenter, QStringLiteral("● Температура (°C)"));
        p.setPen(QColor("#38BDF8"));
        p.drawText(QRectF(185, 6, 170, 20), Qt::AlignVCenter, QStringLiteral("● Потужність (Вт)"));
        p.setPen(QColor("#64748B"));
        p.drawText(QRectF(r.right() - 140, 6, 126, 20), Qt::AlignVCenter | Qt::AlignRight,
                   QStringLiteral("Останні 60 с"));

        const QRectF plot(42, 30, r.width() - 84, r.height() - 42);
        if (plot.width() <= 10 || plot.height() <= 10) {
            return;
        }

        // Сітка та підписи шкал
        p.setFont(QFont("Segoe UI", 8));
        double maxW = 50.0;
        for (double w : m_watts) {
            if (w > maxW) maxW = std::ceil(w / 10.0) * 10.0;
        }

        for (int i = 0; i <= 4; ++i) {
            const double y = plot.top() + (plot.height() * i) / 4.0;
            p.setPen(QPen(QColor("#1E293B"), 1, Qt::DashLine));
            p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

            const int tLbl = 100 - i * 25;
            const int wLbl = static_cast<int>(maxW * (4 - i) / 4.0);
            p.setPen(QColor("#94A3B8"));
            p.drawText(QRectF(4, y - 8, 34, 16), Qt::AlignRight | Qt::AlignVCenter,
                       QStringLiteral("%1°").arg(tLbl));
            p.drawText(QRectF(plot.right() + 4, y - 8, 36, 16), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1Вт").arg(wLbl));
        }

        if (m_temps.size() < 2) {
            p.setPen(QColor("#64748B"));
            p.drawText(plot, Qt::AlignCenter,
                       QStringLiteral("Очікування телеметрії Ring 0 для побудови графіка..."));
            return;
        }

        auto drawSeries = [&](const QVector<double> &vals, double maxVal, const QColor &color, bool fill) {
            QPainterPath linePath;
            bool started = false;
            const int n = vals.size();
            const double stepX = plot.width() / 59.0;
            const double offsetX = plot.right() - (n - 1) * stepX;

            QPointF firstPt, lastPt;
            for (int i = 0; i < n; ++i) {
                if (vals[i] < 0.0) {
                    started = false;
                    continue;
                }
                const double clamped = qBound(0.0, vals[i], maxVal);
                const double x = offsetX + i * stepX;
                const double y = plot.bottom() - (clamped / maxVal) * plot.height();
                if (!started) {
                    linePath.moveTo(x, y);
                    firstPt = QPointF(x, y);
                    started = true;
                } else {
                    linePath.lineTo(x, y);
                }
                lastPt = QPointF(x, y);
            }

            if (started) {
                if (fill) {
                    QPainterPath fillPath = linePath;
                    fillPath.lineTo(lastPt.x(), plot.bottom());
                    fillPath.lineTo(firstPt.x(), plot.bottom());
                    fillPath.closeSubpath();
                    QColor fillCol = color;
                    fillCol.setAlpha(35);
                    p.fillPath(fillPath, fillCol);
                }
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(color, 2.0));
                p.drawPath(linePath);
                p.drawPath(linePath);
            }
        };

        drawSeries(m_temps, 100.0, QColor("#F97316"), true);
        drawSeries(m_watts, maxW, QColor("#38BDF8"), false);
    }

private:
    QVector<double> m_temps;
    QVector<double> m_watts;
};

StressTestWidget::StressTestWidget(QWidget *parent)
    : QWidget(parent)
{
    setupUi();

    // Пробуємо підключитися, якщо драйвер уже запущено в системі (sc start)
    QString err;
    if (m_driver.connect(&err)) {
        updateDriverUi(true, QStringLiteral("Драйвер PcInfoDrv підключено"));
    } else {
        updateDriverUi(false, QStringLiteral("Драйвер не підключено — натисніть «Підключити драйвер»"));
    }

    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &StressTestWidget::onTelemetryTick);
    m_timer.start();
    onTelemetryTick();
}

StressTestWidget::~StressTestWidget()
{
    m_timer.stop();
    stopStressTest();
    if (m_driver.isConnected()) {
        m_driver.stopAndRemove();
    }
}

void StressTestWidget::setupUi()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(14);

    auto *title = new QLabel(QStringLiteral("Стрес-тест та телеметрія ядра"), this);
    title->setObjectName(QStringLiteral("pageTitle"));
    auto *subtitle = new QLabel(
        QStringLiteral("Навантаження ЦП і ОЗП у режимі користувача з контролем апаратних регістрів і датчиків через драйвер PcInfoDrv.sys"),
        this);
    subtitle->setObjectName(QStringLiteral("pageSubtitle"));
    subtitle->setWordWrap(true);
    root->addWidget(title);
    root->addWidget(subtitle);

    // --- Картка 1: Керування драйвером ---
    auto *drvCard = new QFrame(this);
    drvCard->setObjectName(QStringLiteral("card"));
    auto *drvLay = new QHBoxLayout(drvCard);
    drvLay->setContentsMargins(16, 12, 16, 12);
    drvLay->setSpacing(10);

    m_driverStatusLabel = new QLabel(drvCard);
    m_driverStatusLabel->setWordWrap(true);
    m_btnConnectDrv = new QPushButton(QStringLiteral("Підключити драйвер"), drvCard);
    m_btnDisconnectDrv = new QPushButton(QStringLiteral("Відключити драйвер"), drvCard);

    drvLay->addWidget(m_driverStatusLabel, 1);
    drvLay->addWidget(m_btnConnectDrv);
    drvLay->addWidget(m_btnDisconnectDrv);
    root->addWidget(drvCard);

    connect(m_btnConnectDrv, &QPushButton::clicked, this, &StressTestWidget::onConnectDriver);
    connect(m_btnDisconnectDrv, &QPushButton::clicked, this, &StressTestWidget::onDisconnectDriver);

    // --- Картка 2: Налаштування стрес-тесту ---
    auto *stressCard = new QFrame(this);
    stressCard->setObjectName(QStringLiteral("card"));
    auto *stressLay = new QVBoxLayout(stressCard);
    stressLay->setContentsMargins(16, 12, 16, 12);
    stressLay->setSpacing(10);

    auto *controlsRow = new QHBoxLayout();
    controlsRow->setSpacing(12);

    const int maxThreads = qMax(1, static_cast<int>(std::thread::hardware_concurrency()));
    m_chkCpu = new QCheckBox(QStringLiteral("Навантаження ЦП (потоків):"), stressCard);
    m_chkCpu->setChecked(true);
    m_spinThreads = new QSpinBox(stressCard);
    m_spinThreads->setRange(1, maxThreads);
    m_spinThreads->setValue(maxThreads);

    m_chkRam = new QCheckBox(QStringLiteral("Тест ОЗП (блок):"), stressCard);
    m_chkRam->setChecked(true);
    m_comboRamMb = new QComboBox(stressCard);
    m_comboRamMb->addItem(QStringLiteral("256 МБ"), 256);
    m_comboRamMb->addItem(QStringLiteral("512 МБ"), 512);
    m_comboRamMb->addItem(QStringLiteral("1024 МБ"), 1024);
    m_comboRamMb->addItem(QStringLiteral("2048 МБ"), 2048);
    m_comboRamMb->addItem(QStringLiteral("4096 МБ"), 4096);
    m_comboRamMb->setCurrentIndex(1);

    m_btnToggleStress = new QPushButton(QStringLiteral("Запустити стрес-тест"), stressCard);
    m_btnToggleStress->setObjectName(QStringLiteral("primaryBtn"));

    controlsRow->addWidget(m_chkCpu);
    controlsRow->addWidget(m_spinThreads);
    controlsRow->addSpacing(12);
    controlsRow->addWidget(m_chkRam);
    controlsRow->addWidget(m_comboRamMb);
    controlsRow->addStretch(1);
    controlsRow->addWidget(m_btnToggleStress);

    m_stressStatusLabel = new QLabel(QStringLiteral("Стан стрес-тесту: очікування запуску"), stressCard);

    stressLay->addLayout(controlsRow);
    stressLay->addWidget(m_stressStatusLabel);
    m_activityBar = new QProgressBar(stressCard);
    m_activityBar->setRange(0, 0);        // режим нескінченної анімації
    m_activityBar->setTextVisible(false);
    m_activityBar->setFixedHeight(5);
    m_activityBar->setVisible(false);
    m_activityBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #1E293B; border: none; border-radius: 2px; }"
        "QProgressBar::chunk { background-color: #3B82F6; border-radius: 2px; }"));
    stressLay->addWidget(m_activityBar);
    root->addWidget(stressCard);

    connect(m_btnToggleStress, &QPushButton::clicked, this, &StressTestWidget::onToggleStressTest);

    // --- Таблиця телеметрії Ring 0 ---
    m_telemetryTable = new QTableWidget(0, 2, this);
    m_telemetryTable->setHorizontalHeaderLabels({QStringLiteral("Параметр Ring 0"), QStringLiteral("Значення")});
    m_telemetryTable->verticalHeader()->setVisible(false);
    m_telemetryTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_telemetryTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_telemetryTable->setAlternatingRowColors(true);
    m_telemetryTable->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_telemetryTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_telemetryTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    root->addWidget(m_telemetryTable, 3);

    m_graph = new TelemetryGraphWidget(this);
    root->addWidget(m_graph, 2);
}

void StressTestWidget::onConnectDriver()
{
    QString err;
    // Спочатку пробуємо підключитися до вже запущеного драйвера
    if (m_driver.connect(&err)) {
        updateDriverUi(true, QStringLiteral("Драйвер PcInfoDrv підключено (Ring 0)"));
        onTelemetryTick();
        return;
    }

    // Якщо не запущений — пробуємо завантажити PcInfoDrv.sys поруч із .exe
    const QString sysPath = KernelDriverClient::findDriverFile();
    if (m_driver.loadAndStart(sysPath, &err)) {
        updateDriverUi(true, QStringLiteral("Драйвер PcInfoDrv завантажено та підключено (Ring 0)"));
        onTelemetryTick();
    } else {
        updateDriverUi(false, err);
    }
}

void StressTestWidget::onDisconnectDriver()
{
    QString err;
    if (m_driver.stopAndRemove(&err)) {
        updateDriverUi(false, QStringLiteral("Драйвер PcInfoDrv зупинено та вивантажено"));
    } else {
        m_driver.disconnect();
        updateDriverUi(false, QStringLiteral("Відключено (") + err + QStringLiteral(")"));
    }
    m_telemetryTable->setRowCount(0);
    m_hasPrevRapl = false;
    m_minTempC = 999;
    m_maxTempC = -999;
    m_maxWatts = 0.0;
    if (m_graph) m_graph->clear();
}

void StressTestWidget::onToggleStressTest()
{
    if (m_running.load()) {
        stopStressTest();
    } else {
        startStressTest();
    }
}

void StressTestWidget::startStressTest()
{
    if (!m_chkCpu->isChecked() && !m_chkRam->isChecked()) {
        m_stressStatusLabel->setText(QStringLiteral("Оберіть хоча б один режим: ЦП або ОЗП."));
        m_btnToggleStress->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: #DC2626; color: #FFFFFF; border: none; }"
            "QPushButton:hover { background-color: #B91C1C; }"));
        m_activityBar->setVisible(true);
        m_minTempC = 999;
        m_maxTempC = -999;
        m_maxWatts = 0.0;
        return;
    }

    m_running.store(true);
    m_ramVerifiedMb.store(0);
    m_ramErrors.store(0);
    m_ramBandwidthGbps.store(0.0);
    m_stressStartMs = QDateTime::currentMSecsSinceEpoch();

    m_chkCpu->setEnabled(false);
    m_spinThreads->setEnabled(false);
    m_chkRam->setEnabled(false);
    m_comboRamMb->setEnabled(false);
    m_btnToggleStress->setText(QStringLiteral("Зупинити стрес-тест"));

    if (m_chkCpu->isChecked()) {
        const int count = m_spinThreads->value();
        for (int i = 0; i < count; ++i) {
            m_workers.emplace_back([this, i]() {
                volatile double acc = 1.0001 + i * 0.01;
                while (m_running.load(std::memory_order_relaxed)) {
                    for (int k = 0; k < 50000; ++k) {
                        acc = std::sin(acc) * std::cos(acc) + 1.000001;
                    }
                }
            });
        }
    }

    if (m_chkRam->isChecked()) {
        const int blockMb = m_comboRamMb->currentData().toInt();
        m_workers.emplace_back([this, blockMb]() {
            const size_t totalBytes = static_cast<size_t>(blockMb) * 1024ULL * 1024ULL;
            const size_t count64 = totalBytes / sizeof(uint64_t);
            std::vector<uint64_t> buf;
            try {
                buf.resize(count64);
            } catch (...) {
                m_ramErrors.fetch_add(1);
                return;
            }

            uint64_t pattern = 0xAA55AA55AA55AA55ULL;
            QElapsedTimer passTimer;
            while (m_running.load(std::memory_order_relaxed)) {
                passTimer.restart();
                for (size_t i = 0; i < count64 && m_running.load(std::memory_order_relaxed); ++i) {
                    buf[i] = pattern;
                }
                quint64 errs = 0;
                for (size_t i = 0; i < count64 && m_running.load(std::memory_order_relaxed); ++i) {
                    if (buf[i] != pattern) {
                        ++errs;
                    }
                }
                if (!m_running.load(std::memory_order_relaxed)) {
                    break;
                }
                const double sec = passTimer.nsecsElapsed() / 1e9;
                if (sec > 0.0) {
                    // Запис + читання = 2 * totalBytes
                    const double gbps = (2.0 * static_cast<double>(totalBytes)) / (1e9 * sec);
                    m_ramBandwidthGbps.store(gbps);
                }
                m_ramVerifiedMb.fetch_add(static_cast<quint64>(blockMb));
                if (errs > 0) {
                    m_ramErrors.fetch_add(errs);
                }
                pattern = ~pattern;
            }
        });
    }
}

void StressTestWidget::stopStressTest()
{
    const bool wasRunning = m_running.exchange(false);
    for (auto &t : m_workers) {
        if (t.joinable()) {
            t.join();
        }
    }
    m_workers.clear();

    if (m_chkCpu) {
        m_chkCpu->setEnabled(true);
        m_spinThreads->setEnabled(true);
        m_chkRam->setEnabled(true);
        m_comboRamMb->setEnabled(true);
        m_btnToggleStress->setText(QStringLiteral("Запустити стрес-тест"));
        m_btnToggleStress->setStyleSheet(QString());
        if (m_activityBar) {
            m_activityBar->setVisible(false);
        }

        if (wasRunning && m_stressStartMs > 0) {
            const qint64 elapsedSec = (QDateTime::currentMSecsSinceEpoch() - m_stressStartMs) / 1000;
            QString summary = QStringLiteral("Стрес-тест зупинено (%1:%2)")
                                  .arg(elapsedSec / 60, 2, 10, QLatin1Char('0'))
                                  .arg(elapsedSec % 60, 2, 10, QLatin1Char('0'));
            if (m_chkRam->isChecked()) {
                summary += QStringLiteral("  |  ОЗП: %1 ГБ/с, перевірено %2 МБ, помилок: %3")
                               .arg(m_ramBandwidthGbps.load(), 0, 'f', 2)
                               .arg(m_ramVerifiedMb.load())
                               .arg(m_ramErrors.load());
            }
            m_stressStatusLabel->setText(summary);
        }
    }
}

void StressTestWidget::onTelemetryTick()
{
    if (m_running.load()) {
        const qint64 elapsedSec = (QDateTime::currentMSecsSinceEpoch() - m_stressStartMs) / 1000;
        QString status = QStringLiteral("Стрес-тест активний (%1:%2)")
                             .arg(elapsedSec / 60, 2, 10, QLatin1Char('0'))
                             .arg(elapsedSec % 60, 2, 10, QLatin1Char('0'));
        if (m_chkRam->isChecked()) {
            status += QStringLiteral("  |  ОЗП: %1 ГБ/с, перевірено %2 МБ, помилок: %3")
                          .arg(m_ramBandwidthGbps.load(), 0, 'f', 2)
                          .arg(m_ramVerifiedMb.load())
                          .arg(m_ramErrors.load());
        }
        m_stressStatusLabel->setText(status);
    }

    if (!m_driver.isConnected()) {
        return;
    }

    PCINFO_RING0_TELEMETRY t{};
    QString err;
    if (m_driver.queryTelemetry(t, &err)) {
        populateTelemetryTable(t);
    } else {
        updateDriverUi(false, QStringLiteral("Зв'язок із драйвером втрачено: ") + err);
    }
}

void StressTestWidget::updateDriverUi(bool connected, const QString &message)
{
    m_driverStatusLabel->setText(message);
    m_driverStatusLabel->setStyleSheet(
        connected ? QStringLiteral("color: #34D399; font-weight: 600;")
                  : QStringLiteral("color: #FBBF24; font-weight: 600;"));
    m_btnConnectDrv->setEnabled(!connected);
    m_btnDisconnectDrv->setEnabled(connected);
}

void StressTestWidget::populateTelemetryTable(const PCINFO_RING0_TELEMETRY &t)
{
    // 1. Температура ЦП
    QString tempStr = QStringLiteral("Не підтримується (віртуальна машина)");
    if (t.tempSupported) {
        if (t.cpuTempC < m_minTempC) m_minTempC = t.cpuTempC;
        if (t.cpuTempC > m_maxTempC) m_maxTempC = t.cpuTempC;
        tempStr = QStringLiteral("%1 °C (мін: %2 °C, пік: %3 °C, TjMax: %4 °C)")
                      .arg(t.cpuTempC)
                      .arg(m_minTempC)
                      .arg(m_maxTempC)
                      .arg(t.tjMaxC);
    }
    // 2. Температура по ядрах (Intel)
    QString perCoreStr = QStringLiteral("Доступно лише загальне значення пакета");
    if (t.coreTempCount > 0) {
        QStringList parts;
        for (UINT32 i = 0; i < t.coreTempCount && i < PCINFO_MAX_CORES; ++i) {
            parts << QStringLiteral("#%1: %2 °C").arg(i).arg(t.coreTempsC[i]);
        }
        perCoreStr = parts.join(QStringLiteral("  |  "));
    }

    // 3. Споживання ЦП у ватах (RAPL)
    QString powerStr = QStringLiteral("Не підтримується (віртуальна машина)");
    double currentWatts = -1.0;
    if (t.raplSupported) {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (m_hasPrevRapl && nowMs > m_prevRaplMs) {
            const UINT32 deltaRaw = t.raplEnergyRaw - m_prevRaplEnergy;
            const double joules = static_cast<double>(deltaRaw) /
                                  static_cast<double>(1ULL << t.raplEnergyUnitShift);
            const double dtSec = static_cast<double>(nowMs - m_prevRaplMs) / 1000.0;
            const double watts = joules / dtSec;
            if (watts >= 0.0 && watts < 500.0) {
                currentWatts = watts;
                if (watts > m_maxWatts) m_maxWatts = watts;
                powerStr = QStringLiteral("%1 Вт (пік: %2 Вт)")
                               .arg(watts, 0, 'f', 1)
                               .arg(m_maxWatts, 0, 'f', 1);
            } else {
                powerStr = QStringLiteral("Вимірювання...");
            }
        } else {
            powerStr = QStringLiteral("Вимірювання...");
        }
        m_prevRaplEnergy = t.raplEnergyRaw;
        m_prevRaplMs = nowMs;
        m_hasPrevRapl = true;
    }

    if (m_graph) {
        m_graph->pushSample(
            t.tempSupported ? static_cast<double>(t.cpuTempC) : -1.0,
            t.tempSupported != 0,
            currentWatts,
            currentWatts >= 0.0
            );
    }

    // 4. Напруга ядра (Vcore)
    const QString vcoreStr = t.vcoreSupported
                                 ? QStringLiteral("%1 В").arg(static_cast<double>(t.vcoreMv) / 1000.0, 0, 'f', 3)
                                 : QStringLiteral("Н/Д");

    // 5. Тротлінг
    const QString throttleStr = !t.tempSupported
                                    ? QStringLiteral("Н/Д")
                                    : (t.thermalThrottling || t.prochotActive
                                           ? QStringLiteral("УВАГА: зафіксовано перегрів / тротлінг!")
                                           : QStringLiteral("Норма (тротлінг відсутній)"));

    // 6. Апаратні режими захисту ЦП (людиночитано замість довгих hex)
    QStringList features;
    if (t.ia32Efer & (1ULL << 10)) features << QStringLiteral("64-bit Long Mode");
    if (t.ia32Efer & (1ULL << 11)) features << QStringLiteral("NX/DEP");
    if (t.cr0 & (1ULL << 16))      features << QStringLiteral("WP");
    if (t.cr4 & (1ULL << 5))       features << QStringLiteral("PAE");
    if (t.cr4 & (1ULL << 20))      features << QStringLiteral("SMEP");
    if (t.cr4 & (1ULL << 21))      features << QStringLiteral("SMAP");
    if (t.cr4 & (1ULL << 13))      features << QStringLiteral("VMX");

    const double physGb = static_cast<double>(t.totalPhysicalBytes) / (1024.0 * 1024.0 * 1024.0);

    const QList<QPair<QString, QString>> rows = {
        {QStringLiteral("Температура ЦП (Ring 0)"), tempStr},
        {QStringLiteral("Температура по потоках / ядрах"), perCoreStr},
        {QStringLiteral("Споживання ЦП (RAPL)"), powerStr},
        {QStringLiteral("Напруга ядра (Vcore)"), vcoreStr},
        {QStringLiteral("Стан теплового тротлінгу (PROCHOT#)"), throttleStr},
        {QStringLiteral("Апаратні режими ЦП (CR0 / CR4 / EFER)"), features.join(QStringLiteral(", "))},
        {QStringLiteral("Фізична пам'ять ядра (MmGetPhysicalMemoryRanges)"),
         QStringLiteral("%1 ГБ (%2 діапазонів, сторінка %3 КБ)")
             .arg(physGb, 0, 'f', 2)
             .arg(t.physicalRangeCount)
             .arg(t.pageSize / 1024)},
        {QStringLiteral("Активні процесори в ядрі"),
         QStringLiteral("%1 лог. процесорів").arg(t.activeProcessors)}
    };

    m_telemetryTable->setRowCount(rows.size());
    for (int r = 0; r < rows.size(); ++r) {
        auto *valItem = new QTableWidgetItem(rows[r].second);
        if (r == 0 && t.tempSupported) {
            if (t.cpuTempC >= 85) {
                valItem->setForeground(QColor(QStringLiteral("#F87171")));
            } else if (t.cpuTempC >= 70) {
                valItem->setForeground(QColor(QStringLiteral("#FBBF24")));
            } else {
                valItem->setForeground(QColor(QStringLiteral("#34D399")));
            }
        } else if (r == 4 && t.tempSupported) {
            valItem->setForeground(
                (t.thermalThrottling || t.prochotActive)
                    ? QColor(QStringLiteral("#F87171"))
                    : QColor(QStringLiteral("#34D399")));
        }
        m_telemetryTable->setItem(r, 0, new QTableWidgetItem(rows[r].first));
        m_telemetryTable->setItem(r, 1, valItem);
    }
}
