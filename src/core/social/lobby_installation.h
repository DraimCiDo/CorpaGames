#pragma once

#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

namespace arachnel::core {

bool lobbySetupCompatible(const QVariantMap& record, const QVariantMap& selected);

QUrl steamLobbyJoinUrl(const QString& invitation, const QString& expectedAppId);

QVariantList matchLobbyInstallations(const QString& gameId, const QVariantList& records,
                                    const QVariantList& games, const QString& platform);

}
