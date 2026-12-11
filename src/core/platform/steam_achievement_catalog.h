#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QSet>
#include <QUrl>
#include <QVariantMap>
#include <functional>

namespace arachnel::core {

class SteamAchievementCatalog : public QObject
{
    Q_OBJECT

public:
    SteamAchievementCatalog(const QUrl& apiBase, const QString& cacheRoot, QObject* parent = nullptr);
    Q_INVOKABLE QVariantMap load(const QString& appId, const QString& language);
    void setAccountRequests(std::function<QNetworkRequest(const QString&, bool)> request,
                            std::function<QByteArray()> sessionToken);
    Q_INVOKABLE void compare(const QString& appId);
    Q_INVOKABLE void share(const QString& appId, const QStringList& ids, bool enabled);

signals:
    void catalogChanged(const QString& appId, const QString& language, const QVariantMap& catalog);
    void comparisonChanged(const QString& appId, const QVariantMap& comparison);

private:
    QJsonObject cachedCatalog(const QString& filePath) const;
    void observeComparison(QNetworkReply* reply, const QString& appId, bool write);

    QUrl m_apiBase;
    QString m_cacheRoot;
    QNetworkAccessManager m_network;
    QSet<QString> m_pending;
    std::function<QNetworkRequest(const QString&, bool)> m_accountRequest;
    std::function<QByteArray()> m_sessionToken;
};

} // namespace arachnel::core
