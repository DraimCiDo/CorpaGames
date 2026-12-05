#include "steam_achievement_catalog.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QUrlQuery>

namespace arachnel::core {
namespace {

constexpr qint64 maxCatalogBytes = 24 * 1024 * 1024;
constexpr qint64 retainSeconds = 7 * 24 * 60 * 60;

QVariantMap status(const QString& code)
{
    return {{QStringLiteral("status"), code}};
}

bool validSnapshot(const QJsonObject& data)
{
    const auto code = data.value(QStringLiteral("status")).toString();
    const auto updated = QDateTime::fromString(data.value(QStringLiteral("updatedAt")).toString(), Qt::ISODateWithMs);
    const auto age = updated.secsTo(QDateTime::currentDateTimeUtc());
    return (code == QLatin1String("available") || code == QLatin1String("stale"))
        && data.value(QStringLiteral("achievements")).isArray() && updated.isValid()
        && age >= -300 && age < retainSeconds;
}

} // namespace

SteamAchievementCatalog::SteamAchievementCatalog(const QUrl& apiBase, const QString& cacheRoot, QObject* parent)
    : QObject(parent)
{
    const auto host = apiBase.host();
    const bool local = host == QLatin1String("localhost") || QHostAddress(host).isLoopback();
    if (!apiBase.isValid() || host.isEmpty() || !apiBase.userInfo().isEmpty()
        || apiBase.hasQuery() || apiBase.hasFragment()
        || (apiBase.scheme() != QLatin1String("https") && !(local && apiBase.scheme() == QLatin1String("http"))))
        return;
    m_apiBase = apiBase;
    if (!cacheRoot.isEmpty()) {
        const auto key = QCryptographicHash::hash(apiBase.toEncoded(), QCryptographicHash::Sha256).toHex();
        m_cacheRoot = QDir(cacheRoot).filePath(QStringLiteral("steam-achievements/") + QString::fromLatin1(key));
    }
}

QJsonObject SteamAchievementCatalog::cachedCatalog(const QString& filePath) const
{
    if (filePath.isEmpty())
        return {};
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxCatalogBytes)
        return {};
    QJsonObject cache = QJsonDocument::fromJson(file.readAll()).object();
    if (!validSnapshot(cache))
        return {};
    cache.insert(QStringLiteral("status"), QStringLiteral("stale"));
    return cache;
}

QVariantMap SteamAchievementCatalog::load(const QString& appId, const QString& language)
{
    bool ok = false;
    const uint id = appId.toUInt(&ok);
    if (!ok || id == 0 || QString::number(id) != appId
        || (language != QLatin1String("english") && language != QLatin1String("russian")))
        return status(QStringLiteral("not_supported"));
    if (m_apiBase.isEmpty())
        return status(QStringLiteral("unavailable"));

    const QString key = appId + u'-' + language;
    const QString filePath = m_cacheRoot.isEmpty() ? QString() : QDir(m_cacheRoot).filePath(key + QStringLiteral(".json"));
    const QJsonObject cached = cachedCatalog(filePath);
    if (!m_pending.contains(key)) {
        QUrl url = m_apiBase;
        QString path = url.path(QUrl::FullyEncoded);
        if (path.endsWith(u'/'))
            path.chop(1);
        url.setPath(path + QStringLiteral("/v1/achievements/steam/") + appId, QUrl::StrictMode);
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("lang"), language);
        url.setQuery(query);
        QNetworkRequest request(url);
        request.setTransferTimeout(6000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        auto* reply = m_network.get(request);
        m_pending.insert(key);
        connect(reply, &QNetworkReply::finished, this, [this, reply, appId, language, key, filePath, cached]() {
            m_pending.remove(key);
            reply->deleteLater();
            if (reply->error() == QNetworkReply::NoError
                && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
                && reply->bytesAvailable() <= maxCatalogBytes) {
                const auto data = QJsonDocument::fromJson(reply->readAll()).object();
                if (validSnapshot(data)) {
                    if (!filePath.isEmpty() && QDir().mkpath(m_cacheRoot)) {
                        QSaveFile file(filePath);
                        const auto json = QJsonDocument(data).toJson(QJsonDocument::Compact);
                        if (file.open(QIODevice::WriteOnly) && file.write(json) == json.size())
                            file.commit();
                    }
                    emit catalogChanged(appId, language, data.toVariantMap());
                    return;
                }
                if (data.value(QStringLiteral("status")).toString() == QLatin1String("not_supported")) {
                    if (!filePath.isEmpty())
                        QFile::remove(filePath);
                    emit catalogChanged(appId, language, status(QStringLiteral("not_supported")));
                    return;
                }
            }
            emit catalogChanged(appId, language,
                                cached.isEmpty() ? status(QStringLiteral("unavailable")) : cached.toVariantMap());
        });
    }
    return cached.isEmpty() ? status(QStringLiteral("loading")) : cached.toVariantMap();
}

} // namespace arachnel::core
