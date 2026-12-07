#include "WmiClient.h"

#include <windows.h>
#include <wbemidl.h>
#include <oleauto.h>

#include <string>

namespace {

QVariant variantToQVariant(const VARIANT &vt)
{
    if (vt.vt == VT_NULL || vt.vt == VT_EMPTY) return {};
    if (vt.vt == VT_BSTR && vt.bstrVal) return QString::fromWCharArray(vt.bstrVal).trimmed();

    if (vt.vt == (VT_ARRAY | VT_BSTR) && vt.parray) {
        QStringList list;
        LONG lBound = 0, uBound = -1;
        if (SUCCEEDED(SafeArrayGetLBound(vt.parray, 1, &lBound)) &&
            SUCCEEDED(SafeArrayGetUBound(vt.parray, 1, &uBound))) {
            for (LONG i = lBound; i <= uBound; ++i) {
                BSTR item = nullptr;
                if (SUCCEEDED(SafeArrayGetElement(vt.parray, &i, &item)) && item) {
                    list.append(QString::fromWCharArray(item).trimmed());
                    SysFreeString(item);
                }
            }
        }
        return list;
    }

    switch (vt.vt) {
    case VT_BOOL: return vt.boolVal != VARIANT_FALSE;
    case VT_I1:   return static_cast<int>(vt.cVal);
    case VT_I2:   return static_cast<int>(vt.iVal);
    case VT_I4:   return static_cast<int>(vt.lVal);
    case VT_INT:  return vt.intVal;
    case VT_I8:   return static_cast<qint64>(vt.llVal);
    case VT_UI1:  return static_cast<uint>(vt.bVal);
    case VT_UI2:  return static_cast<uint>(vt.uiVal);
    case VT_UI4:  return static_cast<uint>(vt.ulVal);
    case VT_UINT: return vt.uintVal;
    case VT_UI8:  return static_cast<quint64>(vt.ullVal);
    case VT_R4:   return static_cast<double>(vt.fltVal);
    case VT_R8:   return vt.dblVal;
    default:      return {};
    }
}

} // namespace

WmiClient::~WmiClient() { cleanup(); }

void WmiClient::cleanup()
{
    if (m_services) { m_services->Release(); m_services = nullptr; }
    if (m_locator)  { m_locator->Release();  m_locator = nullptr; }
    if (m_comInitializedByUs) { CoUninitialize(); m_comInitializedByUs = false; }
}

bool WmiClient::fail(const char *stage, long hr)
{
    m_lastError = QStringLiteral("%1 failed (0x%2)")
    .arg(QLatin1String(stage))
        .arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
    cleanup();
    return false;
}

bool WmiClient::connectToNamespace(const QString &ns)
{
    cleanup();
    m_lastError.clear();

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (hr == S_OK || hr == S_FALSE) {
        m_comInitializedByUs = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        return fail("CoInitializeEx", hr);
    }

    hr = CoInitializeSecurity(nullptr, -1, nullptr, nullptr,
                              RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                              nullptr, EOAC_NONE, nullptr);
    if (FAILED(hr) && hr != RPC_E_TOO_LATE) return fail("CoInitializeSecurity", hr);

    hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                          IID_IWbemLocator, reinterpret_cast<void **>(&m_locator));
    if (FAILED(hr)) return fail("CoCreateInstance", hr);

    std::wstring wNs = ns.toStdWString();
    BSTR bstrNs = SysAllocString(wNs.c_str());
    hr = m_locator->ConnectServer(bstrNs, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &m_services);
    SysFreeString(bstrNs);
    if (FAILED(hr)) return fail("ConnectServer", hr);

    hr = CoSetProxyBlanket(m_services, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                           RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    if (FAILED(hr)) return fail("CoSetProxyBlanket", hr);

    return true;
}

QList<QVariantMap> WmiClient::query(const QString &wql, const QStringList &fields) const
{
    QList<QVariantMap> results;
    if (!m_services) {
        m_lastError = QStringLiteral("WMI is not connected.");
        return results;
    }

    IEnumWbemClassObject *enumerator = nullptr;
    BSTR bstrLang = SysAllocString(L"WQL");
    std::wstring wQuery = wql.toStdWString();
    BSTR bstrQuery = SysAllocString(wQuery.c_str());

    HRESULT hr = m_services->ExecQuery(
        bstrLang, bstrQuery, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator);
    SysFreeString(bstrLang);
    SysFreeString(bstrQuery);

    if (FAILED(hr) || !enumerator) {
        m_lastError = QStringLiteral("ExecQuery failed (0x%1)").arg(static_cast<quint32>(hr), 8, 16, QLatin1Char('0'));
        return results;
    }

    IWbemClassObject *obj = nullptr;
    ULONG returned = 0;
    while (enumerator->Next(WBEM_INFINITE, 1, &obj, &returned) == S_OK && returned > 0) {
        QVariantMap row;
        for (const QString &field : fields) {
            VARIANT vt;
            VariantInit(&vt);
            std::wstring wField = field.toStdWString();
            if (SUCCEEDED(obj->Get(wField.c_str(), 0, &vt, nullptr, nullptr))) {
                row.insert(field, variantToQVariant(vt));
            }
            VariantClear(&vt);
        }
        results.append(row);
        obj->Release();
    }

    enumerator->Release();
    return results;
}

QList<QVariantMap> WmiClient::queryTable(const QString &table, const QStringList &fields) const
{
    return query(QStringLiteral("SELECT %1 FROM %2").arg(fields.join(QStringLiteral(", ")), table), fields);
}

QVariantMap WmiClient::queryFirst(const QString &table, const QStringList &fields) const
{
    const auto rows = queryTable(table, fields);
    return rows.isEmpty() ? QVariantMap{} : rows.first();
}
