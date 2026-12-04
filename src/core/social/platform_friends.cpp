#include "platform_friends.h"

#include "platform_account.h"
#include "platform_chat.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringList>
#include <QUuid>

namespace arachnel::core {

PlatformFriends::PlatformFriends(PlatformAccount* account, QObject* parent)
    : QObject(parent), m_account(account), m_chat(new PlatformChat(account, this))
{
    m_timer.setInterval(15'000);
    connect(&m_timer, &QTimer::timeout, this, [this]() {
        connectNotifications();
        refresh();
    });
    connect(&m_notifications, &QWebSocket::connected, this, &PlatformFriends::syncChat);
    connect(&m_notifications, &QWebSocket::textMessageReceived, this, [this](const QString& message) {
        const auto data = QJsonDocument::fromJson(message.toUtf8()).object();
        if (data.value("type").toString() == QLatin1String("chat_changed"))
            syncChat();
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
    m_error.clear();
    m_notice.clear();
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

    const QString value = input.trimmed();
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
    m_error.clear();
    m_notice.clear();
    if (id.isNull() || id.toString(QUuid::WithoutBraces) == m_owner) {
        m_error = tr("Enter another user's profile ID or a profile link from this server.");
        emit changed();
        return;
    }

    const auto path = QStringLiteral("/v1/me/friends/") + id.toString(QUuid::WithoutBraces);
    observe(m_network.get(m_account->apiRequest(path, false)), Request::Lookup);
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

    m_error.clear();
    m_notice.clear();
    const QString path = QStringLiteral("/v1/me/friends/") + id.toString(QUuid::WithoutBraces);
    QJsonObject command{{QStringLiteral("action"), action}};
    if (!relationship.isNull())
        command.insert(QStringLiteral("relationshipId"), relationship.toString(QUuid::WithoutBraces));
    observe(m_network.post(m_account->apiRequest(path), QJsonDocument(command).toJson(QJsonDocument::Compact)),
            Request::Change);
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
        } else if (type == Request::Change && status == 204) {
            m_found.clear();
            m_notice = tr("Contacts updated.");
        } else if (status == 404) {
            m_error = type == Request::Lookup ? tr("This profile is unavailable.") : tr("This contact or request is unavailable.");
        } else if (status == 409 && data.value("status").toString() == QLatin1String("incoming_exists")) {
            m_error = tr("This user already sent you a request.");
        } else {
            m_error = tr("Could not update CorpaGames contacts.");
        }

        emit changed();
        if (type == Request::Change || m_refreshPending) {
            m_refreshPending = false;
            refresh();
        }
    });
    emit changed();
}

}
