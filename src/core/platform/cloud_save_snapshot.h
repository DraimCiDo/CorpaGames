#pragma once

#include <QJsonArray>
#include <QString>
#include <QStringList>

namespace arachnel::core {

struct SaveSnapshot {
    QString status;
    QJsonArray files;
};

SaveSnapshot captureCloudSave(const QString& directory, const QStringList& patterns);

} // namespace arachnel::core
