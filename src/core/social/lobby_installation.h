#pragma once

#include <QString>
#include <QUrl>
#include <QVariantList>

namespace arachnel::core {

QUrl steamLobbyJoinUrl(const QString& invitation, const QString& expectedAppId);

QVariantList matchLobbyInstallations(const QString& gameId, const QVariantList& records,
                                    const QVariantList& games, const QString& platform);

}
