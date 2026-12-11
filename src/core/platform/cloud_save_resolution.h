#pragma once

#include <QNetworkRequest>
#include <QString>
#include <functional>

class QNetworkAccessManager;
class QObject;

namespace arachnel::core {

struct CloudSaveResolution {
    QString sourceRevision;
    QString generation;
    QString head;
    QString device;
};

struct CloudSaveResolutionResult {
    QString status;
    QString revision;
};

void resolveCloudSaveVersion(QNetworkAccessManager& network, QNetworkRequest request,
                             const QString& scope, const CloudSaveResolution& selection,
                             QObject* context, std::function<void(CloudSaveResolutionResult)> complete);

}
