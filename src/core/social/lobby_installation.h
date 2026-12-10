#pragma once

#include <QString>
#include <QVariantList>

namespace arachnel::core {

QVariantList matchLobbyInstallations(const QString& gameId, const QVariantList& records,
                                    const QVariantList& games, const QString& platform);

}
