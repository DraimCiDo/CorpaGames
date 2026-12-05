#include "platform_account.h"

#include <QJsonDocument>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSharedPointer>
#include <QUuid>

namespace arachnel::core {
namespace {

struct AccountExport {
    explicit AccountExport(const QString& path, const QString& owner) : file(path), profileId(owner) {}
    QSaveFile file;
    QString profileId;
    QByteArray pending;
    qint64 records = 0;
    bool header = false;
    bool complete = false;
    bool failed = false;

    bool reject() { failed = true; return false; }

    bool append(const QByteArray& data)
    {
        if (failed || file.write(data) != data.size())
            return reject();
        pending.append(data);
        qsizetype newline;
        while ((newline = pending.indexOf('\n')) >= 0) {
            if (newline > 2 * 1024 * 1024 || complete)
                return reject();
            const auto document = QJsonDocument::fromJson(pending.first(newline));
            pending.remove(0, newline + 1);
            if (!document.isObject())
                return reject();
            const auto row = document.object();
            const auto kind = row.value("kind").toString();
            if (!header) {
                if (kind != QLatin1String("header") || row.value("format").toString() != QLatin1String("corpagames-account")
                    || row.value("version").toInt() != 1 || row.value("profileId").toString() != profileId)
                    return reject();
                header = true;
            } else if (kind == QLatin1String("end")) {
                if (row.value("records").toInteger(-1) != records)
                    return reject();
                complete = true;
            } else {
                if (kind.isEmpty() || kind == QLatin1String("header") || !row.value("data").isObject())
                    return reject();
                ++records;
            }
        }
        if (pending.size() > 2 * 1024 * 1024)
            return reject();
        return true;
    }
};

}

void PlatformAccount::exportAccount(const QUrl& destination)
{
    if (!signedIn() || busy() || securityBusy())
        return;
    m_securityNotice.clear();
    m_securityError.clear();
    if (!destination.isLocalFile() || destination.toLocalFile().isEmpty()) {
        m_securityError = tr("Choose a local file for the account export.");
        emit securityChanged();
        return;
    }
    auto state = QSharedPointer<AccountExport>::create(destination.toLocalFile(), m_profileId);
    if (!state->file.open(QIODevice::WriteOnly)
        || !state->file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        m_securityError = tr("Could not create the account export file.");
        emit securityChanged();
        return;
    }
    auto request = apiRequest(QStringLiteral("/v1/me/export"), false);
    request.setTransferTimeout(120000);
    auto* reply = m_network.get(request);
    reply->setReadBufferSize(256 * 1024);
    m_dataRequest = reply;
    const auto consume = [this, reply, state]() {
        if (m_dataRequest != reply || state->failed)
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200)
            return;
        if (!reply->header(QNetworkRequest::ContentTypeHeader).toString().startsWith(QLatin1String("application/x-ndjson"))
            || !state->append(reply->readAll())) {
            state->failed = true;
            reply->abort();
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, consume);
    connect(reply, &QNetworkReply::finished, this, [this, reply, state, consume]() {
        reply->deleteLater();
        if (m_dataRequest != reply)
            return;
        consume();
        m_dataRequest.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        if (reply->error() == QNetworkReply::NoError && status == 200 && state->header && state->complete
            && !state->failed && state->pending.isEmpty() && state->file.commit()) {
            m_securityNotice = tr("Account export saved.");
        } else {
            state->file.cancelWriting();
            m_securityError = tr("Could not save a complete account export. The destination file was preserved.");
        }
        emit securityChanged();
    });
    emit securityChanged();
}

void PlatformAccount::deleteAccount(const QString& profileId, const QString& password)
{
    if (!signedIn() || busy() || securityBusy())
        return;
    m_securityNotice.clear();
    m_securityError.clear();
    if (profileId != m_profileId) {
        m_securityError = tr("The account changed. Open the deletion confirmation again.");
        emit securityChanged();
        return;
    }
    auto* reply = m_network.sendCustomRequest(apiRequest(QStringLiteral("/v1/me")), "DELETE",
        QJsonDocument(QJsonObject{{"profileId", profileId}, {"password", password}}).toJson(QJsonDocument::Compact));
    m_dataRequest = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (m_dataRequest != reply)
            return;
        m_dataRequest.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 204 && reply->error() == QNetworkReply::NoError) {
            reset();
            m_securityNotice = tr("Account deleted. Local game installations were preserved.");
        } else if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        } else if (status == 403) {
            m_securityError = tr("The password is incorrect. The account was preserved.");
        } else if (status == 409) {
            m_securityError = tr("Could not confirm this account. Sign in with its CorpaGames password.");
        } else if (status == 429) {
            m_securityError = tr("Too many account requests. Wait before trying again.");
        } else {
            m_securityError = tr("Could not delete the account. Check its status before trying again.");
        }
        emit securityChanged();
    });
    emit securityChanged();
}

}
