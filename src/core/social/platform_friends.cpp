#include "platform_friends.h"

#include "platform_account.h"
#include "platform_chat.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStringList>
#include <QUuid>

namespace arachnel::core {

PlatformFriends::PlatformFriends(PlatformAccount* account, QObject* parent)
    : QObject(parent), m_account(account), m_chat(new PlatformChat(account, this))
{
    m_profileTimer.setInterval(15000);
    connect(&m_profileTimer, &QTimer::timeout, this, &PlatformFriends::refreshProfile);
    m_timer.setInterval(15'000);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        connectNotifications();
        refresh();
    });
    connect(&m_notifications, &QWebSocket::connected, this, &PlatformFriends::syncChat);
    connect(&m_notifications, &QWebSocket::connected, this, &PlatformFriends::lobbyInvitationsChanged);
    connect(&m_notifications, &QWebSocket::connected, this, &PlatformFriends::lobbiesChanged);
    connect(&m_notifications, &QWebSocket::textMessageReceived, this, [this](const QString& message) {
        const auto data = QJsonDocument::fromJson(message.toUtf8()).object();
        if (data.value("type").toString() == QLatin1String("chat_changed"))
            syncChat();
        else if (data.value("type").toString() == QLatin1String("lobby_invitations_changed"))
            emit lobbyInvitationsChanged();
        else if (data.value("type").toString() == QLatin1String("lobbies_changed"))
            emit lobbiesChanged();
    });
    m_notifications.setMaxAllowedIncomingFrameSize(256);
    m_notifications.setMaxAllowedIncomingMessageSize(256);
    connect(account, &PlatformAccount::stateChanged, this, &PlatformFriends::accountChanged);
    accountChanged();
}

QObject* PlatformFriends::chat() const
{
    return m_chat;
}

void PlatformFriends::openChat(const QString& profileId)
{
    for (const auto& entry : m_contacts) {
        const auto contact = entry.toMap();
        if (contact.value("profileId").toString() == profileId && contact.value("relation").toString() == QLatin1String("friend")) {
            m_chat->open(profileId);
            return;
        }
    }
}

void PlatformFriends::accountChanged()
{
    const QString owner = m_account ? m_account->profileId() : QString();
    if (owner == m_owner)
        return;

    m_owner = owner;
    closeProfile();
    m_timer.stop();
    m_notifications.abort();
    m_refreshPending = false;
    auto request = m_request;
    m_request.clear();
    if (request)
        request->abort();
    if (!m_contacts.isEmpty()) {
        m_contacts.clear();
        emit contactsChanged();
    }
    m_found.clear();
    m_searchResults.clear();
    m_error.clear();
    m_notice.clear();
    m_transferCode.clear();
    m_loaded = false;
    emit changed();

    if (!m_owner.isEmpty()) {
        m_timer.start();
        connectNotifications();
        refresh();
    }
}

void PlatformFriends::connectNotifications()
{
    if (!m_account || m_owner.isEmpty() || m_notifications.state() != QAbstractSocket::UnconnectedState)
        return;

    auto request = m_account->apiRequest(QStringLiteral("/v1/me/chat-notifications"), false);
    auto url = request.url();
    url.setScheme(url.scheme() == QLatin1String("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
    request.setUrl(url);
    m_notifications.open(request);
}

void PlatformFriends::syncChat()
{
    m_chat->invalidate();
    if (busy())
        m_refreshPending = true;
    else
        refresh();
}

void PlatformFriends::refresh()
{
    if (!m_account || m_owner.isEmpty() || busy())
        return;

    observe(m_network.get(m_account->apiRequest(QStringLiteral("/v1/me/friends"), false)), Request::List);
}

void PlatformFriends::lookup(const QString& input)
{
    if (!m_account || m_owner.isEmpty() || busy())
        return;

    const QString value = input.normalized(QString::NormalizationForm_C).trimmed();
    QUuid id(value);
    if (id.isNull()) {
        const QUrl url(value);
        const QUrl origin = m_account->m_apiUrl;
        const int standardPort = origin.scheme() == QLatin1String("https") ? 443 : 80;
        const QString path = url.path();
        if (url.scheme() == origin.scheme() && url.host() == origin.host()
            && url.port(standardPort) == origin.port(standardPort)
            && url.userInfo().isEmpty() && path.startsWith(QLatin1String("/u/")) && path.count('/') == 2)
            id = QUuid(path.mid(3));
    }

    m_found.clear();
    m_searchResults.clear();
    m_error.clear();
    m_notice.clear();
    static const QRegularExpression invalidName(QStringLiteral("[\\p{Cc}\\p{Cs}\\x{202a}-\\x{202e}\\x{2066}-\\x{2069}]"));
    if (id.toString(QUuid::WithoutBraces) == m_owner
        || (id.isNull() && (value.toUcs4().size() < 2 || value.toUcs4().size() > 64
            || value.contains(QLatin1String("://")) || invalidName.match(value).hasMatch()))) {
        m_error = tr("Enter a nickname (2–64 characters), another user's profile ID or a profile link from this server.");
        emit changed();
        return;
    }

    if (id.isNull()) {
        auto request = m_account->apiRequest(QStringLiteral("/v1/me/friends/search"), false);
        auto url = request.url();
        url.setQuery(QStringLiteral("q=") + QString::fromLatin1(QUrl::toPercentEncoding(value)), QUrl::StrictMode);
        request.setUrl(url);
        observe(m_network.get(request), Request::Search);
        return;
    }

    const auto path = QStringLiteral("/v1/me/friends/") + id.toString(QUuid::WithoutBraces);
    observe(m_network.get(m_account->apiRequest(path, false)), Request::Lookup);
}

void PlatformFriends::openProfile(const QString& profileId)
{
    closeProfile();
    const QUuid id(profileId);
    if (m_owner.isEmpty() || id.isNull())
        return;
    m_viewedProfile = id.toString(QUuid::WithoutBraces);
    m_profileTimer.start();
    refreshProfile();
}

void PlatformFriends::closeProfile()
{
    m_profileTimer.stop();
    const auto request = m_profileRequest;
    m_profileRequest.clear();
    if (request)
        request->abort();
    m_viewedProfile.clear();
    m_profile.clear();
    m_profileError.clear();
    emit profileChanged();
}

void PlatformFriends::refreshProfile()
{
    if (!m_account || m_owner.isEmpty() || m_viewedProfile.isEmpty() || profileBusy())
        return;
    auto* reply = m_network.get(m_account->apiRequest(QStringLiteral("/v1/profiles/") + m_viewedProfile, false));
    m_profileRequest = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (m_profileRequest != reply)
            return;
        m_profileRequest.clear();
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            m_account->reset(PlatformAccount::tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        const auto data = QJsonDocument::fromJson(reply->readAll()).object();
        m_profile.clear();
        m_profileError.clear();
        if (status == 200 && data.value("profileId").toString() == m_viewedProfile)
            m_profile = data.toVariantMap();
        else
            m_profileError = status == 404 ? tr("This profile is unavailable.") : tr("Could not load profile. Try again.");
        emit profileChanged();
    });
    emit profileChanged();
}

void PlatformFriends::change(const QString& profileId, const QString& action, const QString& relationshipId)
{
    if (!m_account || m_owner.isEmpty() || busy())
        return;

    const QUuid id(profileId);
    static const QStringList actions{QStringLiteral("request"), QStringLiteral("accept"),
                                     QStringLiteral("remove"), QStringLiteral("block"), QStringLiteral("unblock")};
    const QUuid relationship(relationshipId);
    if (id.isNull() || !actions.contains(action)
        || ((action == QLatin1String("accept") || action == QLatin1String("remove")) && relationship.isNull()))
        return;

    const QString path = QStringLiteral("/v1/me/friends/") + id.toString(QUuid::WithoutBraces);
    QJsonObject command{{QStringLiteral("action"), action}};
    if (!relationship.isNull())
        command.insert(QStringLiteral("relationshipId"), relationship.toString(QUuid::WithoutBraces));
    post(path, command, Request::Change);
}

void PlatformFriends::post(const QString& path, const QJsonObject& data, Request type)
{
    if (!m_account || m_owner.isEmpty() || busy())
        return;

    m_error.clear();
    m_notice.clear();
    observe(m_network.post(m_account->apiRequest(path), QJsonDocument(data).toJson(QJsonDocument::Compact)), type);
}

void PlatformFriends::reportProfile(const QString& profileId, const QString& reason)
{
    const QUuid id(profileId);
    if (id.isNull() || id.toString(QUuid::WithoutBraces) == m_owner)
        return;

    post(QStringLiteral("/v1/me/profile-reports/") + id.toString(QUuid::WithoutBraces),
         {{"reason", reason}, {"clientId", QUuid::createUuid().toString(QUuid::WithoutBraces)}}, Request::Report);
}

void PlatformFriends::issueTransfer(const QString& ownKey, const QString& peerKey)
{
    if (busy())
        return;
    m_transferCode.clear();
    post(QStringLiteral("/v1/me/contact-transfers"), {{"ownKey", ownKey}, {"peerKey", peerKey}}, Request::IssueTransfer);
}

void PlatformFriends::redeemTransfer(const QString& ownKey, const QString& peerKey, const QString& code)
{
    static const QRegularExpression codePattern(QStringLiteral("\\A[A-Za-z0-9_-]{24}\\z"));
    const QString token = code.trimmed();
    if (busy() || !codePattern.match(token).hasMatch())
        return;
    post(QStringLiteral("/v1/me/contact-transfers/redeem"),
         {{"ownKey", ownKey}, {"peerKey", peerKey}, {"code", token}}, Request::RedeemTransfer);
}

void PlatformFriends::clearTransfer()
{
    m_transferCode.clear();
    m_error.clear();
    m_notice.clear();
    emit changed();
}

QUrl PlatformFriends::profileUrl(const QString& profileId) const
{
    const QUuid id(profileId);
    if (!m_account || !m_account->configured() || id.isNull())
        return {};
    QUrl url = m_account->m_apiUrl;
    url.setPath(QStringLiteral("/u/") + id.toString(QUuid::WithoutBraces));
    return url;
}

void PlatformFriends::observe(QNetworkReply* reply, Request type)
{
    m_request = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, type]() {
        reply->deleteLater();
        if (m_request != reply)
            return;
        m_request.clear();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto data = QJsonDocument::fromJson(reply->readAll()).object();
        if (status == 401 && m_account) {
            m_account->reset(PlatformAccount::tr("The CorpaGames session expired. Sign in again."));
            return;
        }

        if (type == Request::List) {
            const auto contacts = data.value(QStringLiteral("contacts"));
            if (status == 200 && contacts.isArray()) {
                const auto updated = contacts.toVariant().toList();
                if (updated != m_contacts) {
                    m_contacts = updated;
                    emit contactsChanged();
                }
                m_loaded = true;
            } else {
                m_loaded = false;
            }
        } else if (type == Request::Lookup && status == 200 && !QUuid(data.value("profileId").toString()).isNull()) {
            m_found = data.toVariantMap();
            m_searchResults = {m_found};
        } else if (type == Request::Search && status == 200 && data.value("profiles").isArray()) {
            m_searchResults = data.value("profiles").toVariant().toList();
            if (m_searchResults.isEmpty())
                m_notice = tr("No public profiles found.");
            else if (data.value("truncated").toBool())
                m_notice = tr("Showing the first 20 profiles. Enter more of the nickname to narrow the search.");
        } else if (type == Request::Search) {
            m_error = status == 429 ? tr("Too many searches. Try again in a minute.")
                                    : tr("Could not search profiles. Try again.");
        } else if (type == Request::Report) {
            if (status == 204)
                m_notice = tr("Profile reported.");
            else if (status == 429)
                m_error = tr("Daily report limit reached. Try again later.");
            else
                m_error = tr("Could not report this profile.");
        } else if (type == Request::IssueTransfer) {
            m_transferCode = status == 200 ? data.value("code").toString() : QString();
            if (m_transferCode.isEmpty())
                m_error = tr("Could not create a transfer code.");
        } else if (type == Request::RedeemTransfer) {
            if (status == 204)
                m_notice = tr("Contact transferred. Open Account friends to see your friend.");
            else if (status == 404)
                m_error = tr("This code is expired, unavailable, or belongs to a different contact.");
            else
                m_error = tr("Could not transfer this contact.");
        } else if (type == Request::Change && status == 204) {
            m_found.clear();
            m_searchResults.clear();
            m_notice = tr("Contacts updated.");
        } else if (status == 404) {
            m_error = type == Request::Lookup ? tr("This profile is unavailable.") : tr("This contact or request is unavailable.");
        } else if (status == 409 && data.value("status").toString() == QLatin1String("incoming_exists")) {
            m_error = tr("This user already sent you a request.");
        } else {
            m_error = tr("Could not update CorpaGames contacts.");
        }

        emit changed();
        if (type == Request::Change || (type == Request::RedeemTransfer && status == 204) || m_refreshPending) {
            m_refreshPending = false;
            refresh();
        }
    });
    emit changed();
}

}
