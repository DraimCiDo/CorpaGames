#include "library_platform_identity.h"

#include "library_store.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUuid>

#include <utility>

namespace arachnel::core {

LibraryPlatformIdentity::LibraryPlatformIdentity(QUrl apiBaseUrl, LibraryStore& store, LibraryModel& model, QObject* parent)
    : QObject(parent), m_apiBaseUrl(std::move(apiBaseUrl)), m_store(store), m_model(model)
{
}

bool LibraryPlatformIdentity::isConfigured() const
{
    const QString host = m_apiBaseUrl.host();
    const bool local = host == QStringLiteral("localhost") || QHostAddress(host).isLoopback();
    return m_apiBaseUrl.isValid() && !host.isEmpty() && m_apiBaseUrl.userInfo().isEmpty()
        && !m_apiBaseUrl.hasQuery() && !m_apiBaseUrl.hasFragment()
        && (m_apiBaseUrl.scheme() == QStringLiteral("https")
            || (local && m_apiBaseUrl.scheme() == QStringLiteral("http")));
}

void LibraryPlatformIdentity::refresh(const QString& gameId)
{
    if (!isConfigured() || gameId.isEmpty() || m_pending.contains(gameId))
        return;

    const LibraryGame* game = m_store.gameById(gameId);
    static const QRegularExpression sourceNamespace(QStringLiteral("\\A[a-z][a-z0-9_-]{0,31}\\z"));
    if (!game || game->isLocalImport() || !sourceNamespace.match(game->sourceId).hasMatch()
        || game->id.isEmpty() || game->id.size() > 200
        || game->id == QStringLiteral(".") || game->id == QStringLiteral(".."))
        return;

    const QString sourceId = game->sourceId;
    const QString externalId = game->id;
    QUrl lookupUrl = m_apiBaseUrl;
    QString basePath = lookupUrl.path(QUrl::FullyEncoded);
    if (basePath.endsWith(QLatin1Char('/')))
        basePath.chop(1);
    lookupUrl.setPath(basePath + QStringLiteral("/v1/catalog/references/%1/%2")
                                     .arg(sourceId, QString::fromLatin1(QUrl::toPercentEncoding(externalId))),
                      QUrl::StrictMode);
    QNetworkRequest request(lookupUrl);
    request.setTransferTimeout(3000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto* reply = m_network.get(request);
    m_pending.insert(gameId);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gameId, sourceId, externalId]() {
        m_pending.remove(gameId);
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        const auto data = QJsonDocument::fromJson(reply->readAll()).object();
        const QUuid id(data.value(QStringLiteral("id")).toString());
        const LibraryGame* current = m_store.gameById(gameId);
        if (id.isNull() || !current || current->id != externalId || current->sourceId != sourceId)
            return;
        const QString canonicalId = id.toString(QUuid::WithoutBraces);
        if (current->platformGameId != canonicalId) {
            LibraryGame updated = *current;
            updated.platformGameId = canonicalId;
            m_store.upsertGame(updated);
            m_model.replaceGame(updated);
        }
        emit identityResolved(gameId, canonicalId);
    });
}

}
