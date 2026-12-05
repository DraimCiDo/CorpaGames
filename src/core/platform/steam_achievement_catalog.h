#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QUrl>
#include <QVariantMap>

namespace arachnel::core {

class SteamAchievementCatalog : public QObject
{
    Q_OBJECT

public:
    SteamAchievementCatalog(const QUrl& apiBase, const QString& cacheRoot, QObject* parent = nullptr);
    Q_INVOKABLE QVariantMap load(const QString& appId, const QString& language);

signals:
    void catalogChanged(const QString& appId, const QString& language, const QVariantMap& catalog);

private:
    QJsonObject cachedCatalog(const QString& filePath) const;

    QUrl m_apiBase;
    QString m_cacheRoot;
    QNetworkAccessManager m_network;
    QSet<QString> m_pending;
};

} // namespace arachnel::core
