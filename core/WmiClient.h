#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

struct IWbemLocator;
struct IWbemServices;

class WmiClient
{
public:
    WmiClient() = default;
    ~WmiClient();

    WmiClient(const WmiClient &) = delete;
    WmiClient &operator=(const WmiClient &) = delete;

    bool connectToNamespace(const QString &ns = QStringLiteral("ROOT\\CIMV2"));
    bool isConnected() const { return m_services != nullptr; }
    QString lastError() const { return m_lastError; }

    QList<QVariantMap> query(const QString &wql, const QStringList &fields) const;
    QList<QVariantMap> queryTable(const QString &table, const QStringList &fields) const;
    QVariantMap queryFirst(const QString &table, const QStringList &fields) const;

private:
    void cleanup();
    bool fail(const char *stage, long hr);

    IWbemLocator *m_locator = nullptr;
    IWbemServices *m_services = nullptr;
    bool m_comInitializedByUs = false;
    mutable QString m_lastError;
};
