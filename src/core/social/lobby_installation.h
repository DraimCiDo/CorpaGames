#pragma once

#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

namespace arachnel::core {

bool lobbySetupCompatible(const QVariantMap& record, const QVariantMap& selected);
QString lobbyOfferStatus(const QVariantList& records, const QString& mode, const QString& sourceId,
                         const QString& entryId, const QString& version, const QString& platform);

QUrl steamLobbyJoinUrl(const QString& invitation, const QString& expectedAppId);

QVariantList matchLobbyInstallations(const QString& gameId, const QVariantList& records,
                                    const QVariantList& games, const QString& platform);

}
