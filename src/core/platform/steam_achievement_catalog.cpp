#include "steam_achievement_catalog.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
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

bool validAppId(const QString& appId)
{
    bool ok = false;
    const uint id = appId.toUInt(&ok);
    return ok && id && QString::number(id) == appId;
}

bool validRarity(const QJsonObject& data)
{
    const auto timestamp = QDateTime::fromString(data.value(QStringLiteral("rarityUpdatedAt")).toString(), Qt::ISODateWithMs);
    const auto age = timestamp.secsTo(QDateTime::currentDateTimeUtc());
    return data.value(QStringLiteral("rarity")).isObject() && timestamp.isValid() && age >= -300 && age < retainSeconds;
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
    if (!validSnapshot(cache) && !validRarity(cache))
        return {};
    if (validSnapshot(cache))
        cache.insert(QStringLiteral("status"), QStringLiteral("stale"));
    else
        cache.remove(QStringLiteral("achievements"));
    if (!validRarity(cache))
        cache.remove(QStringLiteral("rarity"));
    return cache;
}

QVariantMap SteamAchievementCatalog::load(const QString& appId, const QString& language)
{
    if (!validAppId(appId)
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
                auto data = QJsonDocument::fromJson(reply->readAll()).object();
                if (!validRarity(data)) {
                    if (validRarity(cached)) {
                        data.insert(QStringLiteral("rarity"), cached.value(QStringLiteral("rarity")));
                        data.insert(QStringLiteral("rarityUpdatedAt"), cached.value(QStringLiteral("rarityUpdatedAt")));
                    } else {
                        data.remove(QStringLiteral("rarity"));
                        data.remove(QStringLiteral("rarityUpdatedAt"));
                    }
                }
                if (validSnapshot(data) || validRarity(data)) {
                    if (!validSnapshot(data) && validSnapshot(cached)
                        && data.value(QStringLiteral("status")).toString() != QLatin1String("not_supported")) {
                        data.insert(QStringLiteral("status"), QStringLiteral("stale"));
                        data.insert(QStringLiteral("achievements"), cached.value(QStringLiteral("achievements")));
                        data.insert(QStringLiteral("updatedAt"), cached.value(QStringLiteral("updatedAt")));
                    }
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

void SteamAchievementCatalog::setAccountRequests(std::function<QNetworkRequest(const QString&, bool)> request,
                                                 std::function<QByteArray()> sessionToken)
{
    m_accountRequest = std::move(request);
    m_sessionToken = std::move(sessionToken);
}

void SteamAchievementCatalog::compare(const QString& appId)
{
    if (!m_sessionToken || m_sessionToken().isEmpty() || !validAppId(appId))
        return;
    const auto route = QStringLiteral("/v1/me/achievement-progress/steam/") + appId;
    observeComparison(m_network.get(m_accountRequest(route, false)), appId, false);
}

void SteamAchievementCatalog::share(const QString& appId, const QStringList& ids, bool enabled)
{
    if (!m_sessionToken || m_sessionToken().isEmpty() || !validAppId(appId))
        return;
    const auto request = m_accountRequest(QStringLiteral("/v1/me/achievement-progress/steam/") + appId, enabled);
    const auto data = QJsonDocument(QJsonObject{{QStringLiteral("unlockedIds"), QJsonArray::fromStringList(ids)}})
        .toJson(QJsonDocument::Compact);
    auto* reply = enabled ? m_network.put(request, data) : m_network.deleteResource(request);
    observeComparison(reply, appId, true);
}

void SteamAchievementCatalog::observeComparison(QNetworkReply* reply, const QString& appId, bool write)
{
    const auto token = m_sessionToken();
    connect(reply, &QNetworkReply::finished, this, [this, reply, appId, token, write]() {
        reply->deleteLater();
        if (token != m_sessionToken())
            return;
        if (reply->error() != QNetworkReply::NoError) {
            emit comparisonChanged(appId, status(QStringLiteral("unavailable")));
        } else if (write) {
            compare(appId);
        } else {
            emit comparisonChanged(appId, QJsonDocument::fromJson(reply->readAll()).object().toVariantMap());
        }
    });
}

} // namespace arachnel::core
