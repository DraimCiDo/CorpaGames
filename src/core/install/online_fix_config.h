#pragma once
#include <QByteArray>
#include <QString>

namespace arachnel::core {
bool isOfflineMicrosoftStoreInstall(const QString& installPath);
bool isMicrosoftStoreOnlineFixConfig(const QByteArray& config);
QByteArray patchOnlineFixSteamConfig(const QByteArray& config, const QString& realAppId);
}
