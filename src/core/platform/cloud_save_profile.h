#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QList>
#include <optional>

namespace arachnel::core {

struct SaveProfile {
    QString gameId;
    QString source;
    QString entry;
    QString version;
    QString runtime;
    QString launchOption;
    QString slot;
    QString root;
    QString directory;
    QStringList patterns;
};

struct SaveInstallation {
    QString gameId;
    QString source;
    QString entry;
    QString version;
    QString runtime;
    QString launchOption;
};

bool cloudSaveCryptoAvailable();
std::optional<QList<SaveProfile>> parseVerifiedSaveProfiles(const QByteArray& envelope, const QByteArray& publicKey);
QList<SaveProfile> verifiedSaveProfiles(const QByteArray& envelope, const QByteArray& publicKey);
const SaveProfile* selectSaveProfile(const QList<SaveProfile>& profiles, const SaveInstallation& installation);
bool portableSavePath(const QString& path);
QString checkedSaveDirectory(const QString& anchor, const QString& relative, bool allowMissingLeaf = false);
bool cloudSavePlainEntry(const QString& path);

} // namespace arachnel::core
