#include "platform_account.h"

#include "download_completion_outbox.h"
#include "play_time_store.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUuid>
#include <QSysInfo>

#include <utility>

namespace arachnel::core {
namespace {

bool validEndpoint(const QUrl& url)
{
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return false;
    return url.scheme() == QStringLiteral("https")
        || (url.scheme() == QStringLiteral("http") && QHostAddress(url.host()).isLoopback());
}

}

PlatformAccount::PlatformAccount(QUrl apiUrl, DownloadCompletionOutbox* outbox, QObject* parent)
    : QObject(parent), m_apiUrl(std::move(apiUrl)), m_outbox(outbox), m_configured(validEndpoint(m_apiUrl))
{
    m_uploadTimer.setInterval(15000);
    connect(&m_uploadTimer, &QTimer::timeout, this, &PlatformAccount::uploadDownloadCompletions);
    connect(&m_uploadTimer, &QTimer::timeout, this, &PlatformAccount::uploadPlayTime);
    m_presenceTimer.setInterval(30'000);
    connect(&m_presenceTimer, &QTimer::timeout, this, &PlatformAccount::publishPresence);
    m_tokenTimer.setSingleShot(true);
    connect(&m_tokenTimer, &QTimer::timeout, this, [this]() { reset(tr("The CorpaGames session expired. Sign in again.")); });
}

QUrl PlatformAccount::publicProfileUrl() const
{
    return publicProfile() ? profileUrl() : QUrl();
}

QUrl PlatformAccount::profileUrl() const
{
    if (!signedIn() || m_profileVisibility == QLatin1String("private"))
        return {};
    QUrl url = m_apiUrl;
    url.setPath(QStringLiteral("/u/") + m_profileId);
    return url;
}

void PlatformAccount::signIn(const QString& email, const QString& password)
{
    authenticate(QStringLiteral("/v1/auth/login"), {{"email", email.trimmed()}, {"password", password}}, false);
}

void PlatformAccount::registerAccount(const QString& email, const QString& password, const QString& displayName)
{
    QJsonObject input{{"email", email.trimmed()}, {"password", password}};
    if (!displayName.trimmed().isEmpty())
        input.insert(QStringLiteral("displayName"), displayName.trimmed());
    authenticate(QStringLiteral("/v1/auth/register"), input, true);
}

void PlatformAccount::authenticate(const QString& route, const QJsonObject& input, bool registration)
{
    if (!configured() || busy() || signedIn() || securityBusy())
        return;
    auto sessionInput = input;
    sessionInput.insert(QStringLiteral("deviceName"), QSysInfo::prettyProductName().left(80));
    m_error.clear();
    m_busy = true;
    auto* reply = m_network.post(apiRequest(route), QJsonDocument(sessionInput).toJson(QJsonDocument::Compact));
    m_request = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, registration]() {
        reply->deleteLater();
        if (m_request != reply)
            return;
        m_request.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == (registration ? 201 : 200) && reply->error() == QNetworkReply::NoError
            && reply->bytesAvailable() <= 65536) {
            startSession(reply->readAll());
        } else if (status == 401) {
            reset(tr("Email or password is incorrect."));
        } else if (status == 409) {
            reset(tr("Could not register this email."));
        } else if (status == 400) {
            reset(tr("Enter a valid email and a password of 12 to 128 characters."));
        } else if (status == 429) {
            reset(tr("Too many attempts. Try again shortly."));
        } else {
            reset(tr("Could not connect to CorpaGames."));
        }
    });
    emit stateChanged();
}

void PlatformAccount::startSession(const QByteArray& response)
{
    const auto session = QJsonDocument::fromJson(response).object();
    const auto profile = session.value(QStringLiteral("profile")).toObject();
    const QUuid id(profile.value(QStringLiteral("profileId")).toString());
    const QString token = session.value(QStringLiteral("accessToken")).toString();
    const int expires = session.value(QStringLiteral("expiresIn")).toInt();
    static const QRegularExpression tokenFormat(QStringLiteral("\\Acg_[A-Za-z0-9_-]{43}\\z"));
    if (id.isNull() || expires <= 0 || expires > 86400 || !tokenFormat.match(token).hasMatch()) {
        reset(tr("Could not load the CorpaGames profile"));
        return;
    }
    m_emailVerified = session.value(QStringLiteral("emailVerified")).toBool();
    m_securityNotice.clear();
    m_securityError.clear();
    emit securityChanged();
    m_accessToken = token.toLatin1();
    m_profileId = id.toString(QUuid::WithoutBraces);
    m_displayName = profile.value(QStringLiteral("displayName")).toString();
    const auto visibility = profile.value(QStringLiteral("visibility")).toString();
    m_profileVisibility = visibility == QLatin1String("public") || visibility == QLatin1String("friends")
        ? visibility : QStringLiteral("private");
    m_busy = false;
    m_downloadUploadsAllowed = true;
    m_tokenTimer.start(expires * 1000);
    emit stateChanged();
    if (signedIn()) {
        m_presenceTimer.start();
        publishPresence();
    }
    if ((m_outbox || m_playTime) && signedIn()) {
        m_uploadTimer.start();
        uploadDownloadCompletions();
        uploadPlayTime();
    }
}

QNetworkRequest PlatformAccount::apiRequest(const QString& route, bool json) const
{
    QUrl endpoint = m_apiUrl;
    QString path = endpoint.path();
    if (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    endpoint.setPath(path + route);
    QNetworkRequest request(endpoint);
    if (!m_accessToken.isEmpty())
        request.setRawHeader("Authorization", "Bearer " + m_accessToken);
    if (json)
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(10000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    return request;
}

void PlatformAccount::uploadDownloadCompletions()
{
    if (!signedIn() || !m_outbox || !m_downloadUploadsAllowed || m_uploadReply)
        return;
    const auto pending = m_outbox->pending(100);
    if (pending.isEmpty())
        return;
    QJsonArray events;
    for (const auto& event : pending) {
        events.append(QJsonObject{{QStringLiteral("id"), event.id},
                                 {QStringLiteral("occurredAt"), event.occurredAt.toString(Qt::ISODateWithMs)}});
    }
    const auto json = QJsonDocument(QJsonObject{{QStringLiteral("events"), events}}).toJson(QJsonDocument::Compact);
    auto* reply = m_network.post(apiRequest(QStringLiteral("/v1/download-completions")), json);
    m_uploadReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, pending]() {
        reply->deleteLater();
        if (m_uploadReply != reply)
            return;
        m_uploadReply.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
        } else if (status == 403) {
            m_downloadUploadsAllowed = false;
        } else if (status == 204 && reply->error() == QNetworkReply::NoError) {
            for (const auto& event : pending) {
                if (!m_outbox->acknowledge(event.id))
                    qWarning("Could not acknowledge completed download");
            }
        }
    });
}

void PlatformAccount::uploadPlayTime()
{
    if (!signedIn() || !m_playTime || m_playTimeReply)
        return;

    for (const QString& gameId : m_playTime->unmapped(m_profileId))
        emit playTimeIdentityNeeded(gameId);
    const auto pending = m_playTime->pending(m_profileId);
    if (pending.isEmpty())
        return;

    QJsonArray intervals;
    for (const auto& event : pending) {
        const auto& interval = event.interval;
        intervals.append(QJsonObject{
            {QStringLiteral("sessionId"), interval.sessionId.toString(QUuid::WithoutBraces)},
            {QStringLiteral("ordinal"), interval.ordinal},
            {QStringLiteral("gameId"), event.platformGameId},
            {QStringLiteral("startedAtMs"), interval.startedAtMs},
            {QStringLiteral("durationMs"), interval.durationMs},
        });
    }
    const auto body = QJsonDocument(QJsonObject{{QStringLiteral("intervals"), intervals}}).toJson(QJsonDocument::Compact);
    auto* reply = m_network.post(apiRequest(QStringLiteral("/v1/me/play-time")), body);
    m_playTimeReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, pending]() {
        reply->deleteLater();
        if (m_playTimeReply != reply)
            return;

        m_playTimeReply.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
        } else if (status == 204 && reply->error() == QNetworkReply::NoError) {
            for (const auto& event : pending) {
                if (!m_playTime->acknowledge(event.interval))
                    qWarning("Could not acknowledge play time");
            }
        } else if (status == 422) {
            for (const auto& event : pending)
                m_playTime->invalidateMapping(event);
        }
    });
}

void PlatformAccount::setPresenceGame(const QString& gameId)
{
    const QUuid id(gameId);
    const QString canonical = id.isNull() ? QString() : id.toString(QUuid::WithoutBraces);
    if (m_presenceGameId == canonical)
        return;

    m_presenceGameId = canonical;
    publishPresence();
}

void PlatformAccount::publishPresence()
{
    if (!signedIn() || m_presenceReply)
        return;

    const QString gameId = m_presenceGameId;
    const QJsonObject presence{{QStringLiteral("gameId"),
                                gameId.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(gameId)}};
    auto* reply = m_network.put(apiRequest(QStringLiteral("/v1/me/launcher-presence")),
                                QJsonDocument(presence).toJson(QJsonDocument::Compact));
    m_presenceReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, gameId]() {
        reply->deleteLater();
        if (m_presenceReply != reply)
            return;

        m_presenceReply.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        if (status == 422 && m_presenceGameId == gameId) {
            m_presenceGameId.clear();
            return;
        }
        if (m_presenceGameId != gameId)
            publishPresence();
    });
    if (gameId.isEmpty())
        emit presenceGameIdentityNeeded();
}

void PlatformAccount::setPublicProfile(bool isPublic)
{
    setProfileVisibility(isPublic ? QStringLiteral("public") : QStringLiteral("private"));
}

void PlatformAccount::setProfileVisibility(const QString& visibility)
{
    if (!signedIn() || busy() || m_profileVisibility == visibility)
        return;
    if (visibility != QLatin1String("public") && visibility != QLatin1String("friends") && visibility != QLatin1String("private"))
        return;

    updateProfile({{"visibility", visibility}});
}

void PlatformAccount::setDisplayName(const QString& name)
{
    if (!signedIn() || busy())
        return;
    const auto value = name.normalized(QString::NormalizationForm_C).trimmed();
    static const QRegularExpression invalid(QStringLiteral("[\\p{Cc}\\p{Cs}\\x{202a}-\\x{202e}\\x{2066}-\\x{2069}]"));
    if (value.isEmpty() || value.toUcs4().size() > 64 || invalid.match(value).hasMatch()) {
        m_error = tr("Enter a nickname of 1–64 characters without control characters.");
        emit stateChanged();
        return;
    }
    updateProfile({{"displayName", value}});
}

void PlatformAccount::updateProfile(const QJsonObject& patch)
{
    m_busy = true;
    m_error.clear();
    auto* reply = m_network.sendCustomRequest(apiRequest(QStringLiteral("/v1/me/profile")), "PATCH",
                                               QJsonDocument(patch).toJson(QJsonDocument::Compact));
    m_request = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (m_request != reply)
            return;
        m_request.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        if (status == 200 && reply->error() == QNetworkReply::NoError && reply->bytesAvailable() <= 65536) {
            const auto profile = QJsonDocument::fromJson(reply->readAll()).object();
            const auto visibility = profile.value(QStringLiteral("visibility")).toString();
            if (profile.value(QStringLiteral("profileId")).toString() == m_profileId
                && (visibility == QLatin1String("public") || visibility == QLatin1String("friends") || visibility == QLatin1String("private"))) {
                m_profileVisibility = visibility;
                m_displayName = profile.value(QStringLiteral("displayName")).toString();
            } else
                m_error = tr("Could not update profile.");
        } else {
            m_error = tr("Could not update profile.");
        }
        m_busy = false;
        emit stateChanged();
    });
    emit stateChanged();
}

void PlatformAccount::signOut()
{
    if (signedIn()) {
        auto* revocation = m_network.deleteResource(apiRequest(QStringLiteral("/v1/auth/session"), false));
        connect(revocation, &QNetworkReply::finished, revocation, &QObject::deleteLater);
    }
    reset();
}

void PlatformAccount::refreshEmailStatus() { emailRequest(EmailOperation::Status); }
void PlatformAccount::requestEmailVerification() { emailRequest(EmailOperation::RequestVerify); }
void PlatformAccount::confirmEmail(const QString& code)
{
    emailRequest(EmailOperation::ConfirmVerify, {{"code", code.trimmed()}});
}
void PlatformAccount::requestPasswordReset(const QString& email)
{
    emailRequest(EmailOperation::RequestReset, {{"email", email.trimmed()}});
}
void PlatformAccount::resetPassword(const QString& code, const QString& password)
{
    emailRequest(EmailOperation::ResetPassword, {{"code", code.trimmed()}, {"password", password}});
}

void PlatformAccount::emailRequest(EmailOperation operation, const QJsonObject& body)
{
    if (!configured() || busy() || securityBusy())
        return;
    const bool resetOperation = operation == EmailOperation::RequestReset || operation == EmailOperation::ResetPassword;
    if (resetOperation == signedIn())
        return;
    QString path;
    switch (operation) {
    case EmailOperation::Status: path = QStringLiteral("/v1/auth/email"); break;
    case EmailOperation::RequestVerify: path = QStringLiteral("/v1/auth/email/request"); break;
    case EmailOperation::ConfirmVerify: path = QStringLiteral("/v1/auth/email/confirm"); break;
    case EmailOperation::RequestReset: path = QStringLiteral("/v1/auth/password-reset/request"); break;
    case EmailOperation::ResetPassword: path = QStringLiteral("/v1/auth/password-reset"); break;
    }
    m_securityError.clear();
    m_securityNotice.clear();
    auto* reply = operation == EmailOperation::Status ? m_network.get(apiRequest(path))
        : m_network.post(apiRequest(path), QJsonDocument(body).toJson(QJsonDocument::Compact));
    m_securityRequest = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, operation, resetOperation]() {
        reply->deleteLater();
        if (m_securityRequest != reply)
            return;
        m_securityRequest.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 && !resetOperation) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
            if (operation == EmailOperation::Status) {
                if (reply->bytesAvailable() <= 65536) {
                    const auto response = QJsonDocument::fromJson(reply->readAll()).object();
                    if (response.value("emailVerified").isBool())
                        m_emailVerified = response.value("emailVerified").toBool();
                    else m_securityError = tr("Could not load email status. Try again.");
                } else m_securityError = tr("Could not load email status. Try again.");
            } else if (operation == EmailOperation::ConfirmVerify) {
                m_emailVerified = true;
                m_securityNotice = tr("Email confirmed.");
            } else if (operation == EmailOperation::ResetPassword) {
                reset();
                m_securityNotice = tr("Password changed. Sign in with your new password. All previous sessions were signed out.");
            } else {
                m_securityNotice = tr("If the email can receive this request, a code has been sent. Check your inbox and spam folder.");
            }
        } else if (status == 400) {
            m_securityError = tr("Check the email, password and code. Codes can expire or be used only once.");
        } else if (status == 429) {
            m_securityError = tr("Too many requests. Wait before trying again.");
        } else if (status == 503) {
            m_securityError = tr("Email delivery is unavailable. Try again later.");
        } else {
            m_securityError = tr("Could not complete the account request. Try again.");
        }
        emit securityChanged();
    });
    emit securityChanged();
}

void PlatformAccount::refreshDevices()
{
    requestDevices("GET", QStringLiteral("/v1/auth/sessions"));
}

void PlatformAccount::revokeDevice(const QString& sessionId)
{
    const QUuid id(sessionId);
    if (!id.isNull())
        requestDevices("DELETE", QStringLiteral("/v1/auth/sessions/") + id.toString(QUuid::WithoutBraces),
                       id.toString(QUuid::WithoutBraces));
}

void PlatformAccount::revokeOtherDevices()
{
    requestDevices("DELETE", QStringLiteral("/v1/auth/sessions"));
}

void PlatformAccount::requestDevices(const QByteArray& method, const QString& path, const QString& revokeId)
{
    if (!signedIn() || m_deviceRequest)
        return;
    m_devicesError.clear();
    auto* reply = m_network.sendCustomRequest(apiRequest(path, false), method);
    m_deviceRequest = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, method, revokeId]() {
        reply->deleteLater();
        if (m_deviceRequest != reply)
            return;
        m_deviceRequest.clear();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        if (reply->error() == QNetworkReply::NoError && method == "GET" && status == 200
            && reply->bytesAvailable() <= 1024 * 1024) {
            const auto response = QJsonDocument::fromJson(reply->readAll()).object();
            if (response.value("sessions").isArray()) {
                m_devices = response.value("sessions").toArray().toVariantList();
            } else {
                m_devicesError = tr("Could not load signed-in devices. Try again.");
            }
        } else if (reply->error() == QNetworkReply::NoError && method == "DELETE" && status == 204) {
            for (const auto& device : std::as_const(m_devices)) {
                const auto entry = device.toMap();
                if (entry.value("id").toString() == revokeId && entry.value("current").toBool()) {
                    reset();
                    return;
                }
            }
            refreshDevices();
        } else {
            m_devicesError = tr("Could not update signed-in devices. Try again.");
        }
        emit devicesChanged();
    });
    emit devicesChanged();
}

void PlatformAccount::reset(const QString& failure)
{
    m_uploadTimer.stop();
    m_presenceTimer.stop();
    m_tokenTimer.stop();
    auto upload = m_uploadReply;
    m_uploadReply.clear();
    if (upload)
        upload->abort();
    auto playTime = m_playTimeReply;
    m_playTimeReply.clear();
    if (playTime)
        playTime->abort();
    auto presence = m_presenceReply;
    m_presenceReply.clear();
    if (presence)
        presence->abort();
    auto reply = m_request;
    m_request.clear();
    if (reply)
        reply->abort();
    auto dataRequest = m_dataRequest;
    m_dataRequest.clear();
    if (dataRequest)
        dataRequest->abort();
    auto securityRequest = m_securityRequest;
    m_securityRequest.clear();
    if (securityRequest)
        securityRequest->abort();
    auto customizationRequest = m_customizationRequest;
    m_customizationRequest.clear();
    if (customizationRequest) customizationRequest->abort();
    m_customization.clear();
    m_customizationError.clear();
    emit customizationChanged();
    m_emailVerified = false;
    m_securityNotice.clear();
    m_securityError.clear();
    emit securityChanged();
    auto deviceRequest = m_deviceRequest;
    m_deviceRequest.clear();
    if (deviceRequest)
        deviceRequest->abort();
    m_devices.clear();
    m_providers.clear();
    emit providersChanged();
    m_devicesError.clear();
    emit devicesChanged();
    m_accessToken.clear();
    m_profileId.clear();
    m_profileVisibility = QStringLiteral("private");
    m_displayName.clear();
    m_busy = false;
    m_error = failure;
    emit stateChanged();
}

}
