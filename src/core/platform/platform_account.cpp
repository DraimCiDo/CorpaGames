#include "platform_account.h"

#include "download_completion_outbox.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUuid>
#include <QUrlQuery>

#include <algorithm>
#include <initializer_list>
#include <limits>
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

QByteArray encodedForm(std::initializer_list<std::pair<QString, QString>> form)
{
    QByteArray result;
    for (const auto& [key, value] : form) {
        if (!result.isEmpty())
            result.append('&');
        result.append(QUrl::toPercentEncoding(key)).append('=').append(QUrl::toPercentEncoding(value));
    }
    return result;
}

void replyToBrowser(QTcpSocket* socket, bool received, const QString& message)
{
    const QByteArray body = message.toUtf8();
    const QByteArray status = received ? QByteArrayLiteral("200 OK") : QByteArrayLiteral("400 Bad Request");
    socket->write("HTTP/1.1 " + status + "\r\nContent-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\n"
                  "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
    socket->disconnectFromHost();
}

}

PlatformAccount::PlatformAccount(PlatformAccountConfig config, std::function<bool(const QUrl&)> openBrowser,
                                 DownloadCompletionOutbox* outbox, QObject* parent)
    : QObject(parent), m_config(std::move(config)), m_openBrowser(std::move(openBrowser)), m_outbox(outbox)
{
    m_configured = validEndpoint(m_config.apiUrl) && validEndpoint(m_config.authorizationUrl)
        && validEndpoint(m_config.tokenUrl) && !m_config.clientId.trimmed().isEmpty();
    m_listener.setMaxPendingConnections(4);
    connect(&m_listener, &QTcpServer::newConnection, this, [this]() {
        while (auto* socket = m_listener.nextPendingConnection()) {
            socket->setReadBufferSize(8193);
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(5000, socket, [socket]() { socket->disconnectFromHost(); });
            const QString expectedState = m_state;
            connect(socket, &QTcpSocket::readyRead, this, [this, socket, expectedState]() {
                receiveCallback(socket, expectedState);
            });
            if (socket->bytesAvailable() > 0)
                receiveCallback(socket, expectedState);
        }
    });
    m_uploadTimer.setInterval(15000);
    connect(&m_uploadTimer, &QTimer::timeout, this, &PlatformAccount::uploadDownloadCompletions);
    m_tokenTimer.setSingleShot(true);
    connect(&m_tokenTimer, &QTimer::timeout, this, [this]() { reset(tr("The CorpaGames session expired. Sign in again.")); });
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this]() { reset(tr("The sign-in request expired")); });
}

void PlatformAccount::signIn()
{
    if (!configured() || busy() || signedIn())
        return;
    if (!m_listener.listen(QHostAddress::LocalHost, 0)) {
        reset(tr("Could not start the local sign-in callback"));
        return;
    }
    m_error.clear();
    m_busy = true;
    m_state = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_verifier = QUuid::createUuid().toString(QUuid::WithoutBraces) + QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_redirectUri = QStringLiteral("http://127.0.0.1:%1/oauth/callback").arg(m_listener.serverPort());
    const QByteArray challenge = QCryptographicHash::hash(m_verifier.toLatin1(), QCryptographicHash::Sha256)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QUrl authorization = m_config.authorizationUrl;
    authorization.setQuery(QString::fromLatin1(encodedForm({
        {QStringLiteral("response_type"), QStringLiteral("code")},
        {QStringLiteral("client_id"), m_config.clientId},
        {QStringLiteral("scope"), QStringLiteral("openid profile downloads:write")},
        {QStringLiteral("redirect_uri"), m_redirectUri},
        {QStringLiteral("state"), m_state},
        {QStringLiteral("code_challenge"), QString::fromLatin1(challenge)},
        {QStringLiteral("code_challenge_method"), QStringLiteral("S256")},
    })), QUrl::StrictMode);
    m_timeout.start(180000);
    emit stateChanged();
    if (!m_openBrowser(authorization))
        reset(tr("Could not open the sign-in page"));
}

void PlatformAccount::receiveCallback(QTcpSocket* socket, const QString& expectedState)
{
    constexpr qint64 headerLimit = 8192;
    if (socket->bytesAvailable() > headerLimit) {
        replyToBrowser(socket, false, tr("Invalid sign-in callback"));
        return;
    }
    const QByteArray header = socket->peek(headerLimit);
    if (!header.contains("\r\n\r\n"))
        return;
    socket->readAll();
    const auto request = header.left(header.indexOf("\r\n")).split(' ');
    const QUrl target = request.size() == 3 && request.first() == "GET" ? QUrl::fromEncoded(request[1], QUrl::StrictMode) : QUrl();
    const QUrlQuery values(target);
    const auto states = values.allQueryItemValues(QStringLiteral("state"), QUrl::FullyDecoded);
    if (expectedState.isEmpty() || expectedState != m_state || !m_listener.isListening()
        || !target.isValid() || !target.isRelative() || !target.host().isEmpty()
        || target.path() != QLatin1String("/oauth/callback") || states.size() != 1 || states.first() != m_state) {
        replyToBrowser(socket, false, tr("Invalid sign-in callback"));
        return;
    }
    const auto codes = values.allQueryItemValues(QStringLiteral("code"), QUrl::FullyDecoded);
    if (values.hasQueryItem(QStringLiteral("error")) || codes.size() != 1 || codes.first().isEmpty()
        || codes.first().size() > 2048) {
        replyToBrowser(socket, false, tr("Sign-in was cancelled or declined"));
        reset(tr("Sign-in was cancelled or declined"));
        return;
    }
    m_listener.close();
    replyToBrowser(socket, true, tr("Return to CorpaGames to complete sign-in"));
    exchangeCode(codes.first());
}

void PlatformAccount::exchangeCode(const QString& code)
{
    const QByteArray body = encodedForm({
        {QStringLiteral("grant_type"), QStringLiteral("authorization_code")},
        {QStringLiteral("client_id"), m_config.clientId},
        {QStringLiteral("redirect_uri"), m_redirectUri},
        {QStringLiteral("code"), code},
        {QStringLiteral("code_verifier"), m_verifier},
    });
    m_state.clear();
    m_verifier.clear();
    m_redirectUri.clear();
    QNetworkRequest request(m_config.tokenUrl);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    sendRequest(request, "POST", body, tr("Could not exchange the sign-in code"), [this](const QByteArray& response) {
        provisionProfile(response);
    });
}

void PlatformAccount::provisionProfile(const QByteArray& response)
{
    const auto tokens = QJsonDocument::fromJson(response).object();
    static const QRegularExpression bearerFormat(QStringLiteral("\\A[A-Za-z0-9._~+/-]+=*\\z"));
    const QString token = tokens.value(QStringLiteral("access_token")).toString();
    if (tokens.value(QStringLiteral("token_type")).toString().compare(QLatin1String("Bearer"), Qt::CaseInsensitive) != 0
        || token.size() > 16384 || !bearerFormat.match(token).hasMatch()) {
        reset(tr("The sign-in provider returned an invalid token"));
        return;
    }
    m_accessToken = token.toLatin1();
    const int expiresIn = tokens.value(QStringLiteral("expires_in")).toInt();
    if (expiresIn > 0)
        m_tokenTimer.start(std::min(expiresIn, std::numeric_limits<int>::max() / 1000) * 1000);
    sendRequest(authenticatedRequest(QStringLiteral("/v1/me")), "PUT", "{}",
                tr("Could not load the CorpaGames profile"), [this](const QByteArray& profileJson) {
        const auto profile = QJsonDocument::fromJson(profileJson).object();
        const QUuid id(profile.value(QStringLiteral("profileId")).toString());
        if (id.isNull()) {
            reset(tr("Could not load the CorpaGames profile"));
            return;
        }
        m_timeout.stop();
        m_profileId = id.toString(QUuid::WithoutBraces);
        m_displayName = profile.value(QStringLiteral("displayName")).toString();
        m_busy = false;
        emit stateChanged();
        if (m_outbox) {
            m_uploadTimer.start();
            uploadDownloadCompletions();
        }
    });
}

QNetworkRequest PlatformAccount::authenticatedRequest(const QString& route) const
{
    QUrl endpoint = m_config.apiUrl;
    QString path = endpoint.path();
    if (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    endpoint.setPath(path + route);
    QNetworkRequest request(endpoint);
    request.setRawHeader("Authorization", "Bearer " + m_accessToken);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(10000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    return request;
}

void PlatformAccount::uploadDownloadCompletions()
{
    if (!signedIn() || !m_outbox || m_uploadReply)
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
    auto* reply = m_network.post(authenticatedRequest(QStringLiteral("/v1/download-completions")), json);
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
            m_uploadTimer.stop();
        } else if (status == 204 && reply->error() == QNetworkReply::NoError) {
            for (const auto& event : pending) {
                if (!m_outbox->acknowledge(event.id))
                    qWarning("Could not acknowledge completed download");
            }
        }
    });
}

void PlatformAccount::sendRequest(QNetworkRequest request, const QByteArray& method, const QByteArray& body,
                                  const QString& failure, std::function<void(const QByteArray&)> onSuccess)
{
    request.setTransferTimeout(10000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto* reply = m_network.sendCustomRequest(request, method, body);
    m_request = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, failure, onSuccess = std::move(onSuccess)]() {
        reply->deleteLater();
        if (m_request != reply)
            return;
        m_request.clear();
        if (reply->error() != QNetworkReply::NoError || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200
            || reply->bytesAvailable() > 65536) {
            reset(failure);
            return;
        }
        onSuccess(reply->readAll());
    });
}

void PlatformAccount::signOut()
{
    reset();
}

void PlatformAccount::reset(const QString& failure)
{
    m_timeout.stop();
    m_uploadTimer.stop();
    m_tokenTimer.stop();
    m_listener.close();
    auto upload = m_uploadReply;
    m_uploadReply.clear();
    if (upload)
        upload->abort();
    auto reply = m_request;
    m_request.clear();
    if (reply)
        reply->abort();
    m_state.clear();
    m_verifier.clear();
    m_redirectUri.clear();
    m_accessToken.clear();
    m_profileId.clear();
    m_displayName.clear();
    m_busy = false;
    m_error = failure;
    emit stateChanged();
}

}
