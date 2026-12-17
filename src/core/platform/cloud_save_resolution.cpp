#include "cloud_save_resolution.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSettings>
#include <QTimer>
#include <QUuid>
#include <memory>

namespace arachnel::core {

void resolveCloudSaveVersion(QNetworkAccessManager& network, QNetworkRequest request,
                             const QString& scope, const CloudSaveResolution& selection,
                             QObject* context, std::function<void(CloudSaveResolutionResult)> complete)
{
    const auto source = QUuid(selection.sourceRevision);
    const auto generation = QUuid(selection.generation);
    const auto head = QUuid(selection.head);
    if (scope.isEmpty() || source.isNull() || head.isNull() || selection.device.trimmed().isEmpty()
        || (!selection.generation.isEmpty() && generation.isNull())) {
        complete({QStringLiteral("selection_failed"), {}});
        return;
    }
    const QJsonObject body{
        {QStringLiteral("sourceRevision"), source.toString(QUuid::WithoutBraces)},
        {QStringLiteral("generation"), generation.isNull() ? QJsonValue(QJsonValue::Null) : generation.toString(QUuid::WithoutBraces)},
        {QStringLiteral("baseRevision"), head.toString(QUuid::WithoutBraces)},
        {QStringLiteral("device"), selection.device},
    };
    const auto bytes = QJsonDocument(body).toJson(QJsonDocument::Compact);
    const auto fingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    QSettings settings;
    settings.beginGroup(scope);
    QString id = settings.value(QStringLiteral("resolutionFingerprint")).toByteArray() == fingerprint
        ? settings.value(QStringLiteral("resolutionId")).toString() : QString();
    if (QUuid(id).isNull())
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    settings.setValue(QStringLiteral("resolutionFingerprint"), fingerprint);
    settings.setValue(QStringLiteral("resolutionId"), id);
    settings.setValue(QStringLiteral("automaticPaused"), true);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        complete({QStringLiteral("selection_failed"), {}});
        return;
    }
    auto url = request.url();
    url.setPath(url.path() + QStringLiteral("/restores/") + id);
    request.setUrl(url);
    request.setTransferTimeout(30000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto* reply = network.put(request, bytes);
    constexpr qsizetype limit = 16 * 1024;
    reply->setReadBufferSize(limit + 1);
    auto contents = std::make_shared<QByteArray>();
    const auto read = [reply, contents]() {
        if (reply->bytesAvailable() > limit - contents->size()) {
            if (reply->isRunning())
                reply->abort();
            return false;
        }
        contents->append(reply->readAll());
        return true;
    };
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [read]() { read(); });
    QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    QObject::connect(reply, &QNetworkReply::finished, context, [reply, contents, read, id, scope, complete]() {
        const auto validSize = read();
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto response = QJsonDocument::fromJson(*contents).object();
        const auto status = response.value(QStringLiteral("status")).toString();
        if (validSize && code == 200 && reply->error() == QNetworkReply::NoError
            && status == QLatin1String("published")
            && response.value(QStringLiteral("revision")).toObject().value(QStringLiteral("id")).toString() == id) {
            if (response.value(QStringLiteral("head")).toString() != id) {
                complete({QStringLiteral("selection_conflict"), {}});
                return;
            }
            QSettings settings;
            settings.beginGroup(scope);
            settings.remove(QStringLiteral("resolutionId"));
            settings.remove(QStringLiteral("resolutionFingerprint"));
            complete({QStringLiteral("selected"), id});
            return;
        }
        complete({code == 409 ? QStringLiteral("selection_conflict")
            : code == 404 ? QStringLiteral("selection_missing")
            : code == 413 ? QStringLiteral("selection_limit") : QStringLiteral("selection_failed"), {}});
    });
    QTimer::singleShot(30000, reply, [reply]() {
        if (reply->isRunning())
            reply->abort();
    });
}

}
