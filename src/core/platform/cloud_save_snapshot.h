#pragma once

#include <QJsonArray>
#include <QString>
#include <QStringList>

class QFile;

namespace arachnel::core {

struct SaveSnapshot {
    QString status;
    QJsonArray files;
};

bool openCloudSaveFile(QFile& file, const QString& path);
QJsonArray cloudSaveUploadFiles(const QJsonArray& files, const QJsonArray& baseManifest);
SaveSnapshot captureCloudSave(const QString& directory, const QStringList& patterns);

} // namespace arachnel::core
