#include "platform_chat.h"

#include "platform_account.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUuid>

namespace arachnel::core {
namespace {

QString messageId(const QVariant& message)
{
    return message.toMap().value(QStringLiteral("id")).toString();
}

}

PlatformChat::PlatformChat(PlatformAccount* account, QObject* parent)
    : QObject(parent), m_account(account), m_owner(account->profileId())
{
    m_timer.setInterval(5'000);
    connect(&m_timer, &QTimer::timeout, this, &PlatformChat::refresh);
    connect(account, &PlatformAccount::stateChanged, this, [this, account]() {
        if (m_owner == account->profileId())
            return;
        m_owner = account->profileId();
        m_pending.clear();
        close();
    });
}

void PlatformChat::open(const QString& profileId)
{
    const QUuid id(profileId);
    if (!m_account || m_owner.isEmpty() || id.isNull())
        return;

    close();
    m_peer = id.toString(QUuid::WithoutBraces);
    m_timer.start();
    refresh();
}

void PlatformChat::close()
{
    m_timer.stop();
    auto request = m_request;
    m_request.clear();
    if (request)
        request->abort();
    m_refreshPending = false;
    m_peer.clear();
    m_messages.clear();
    emit messagesChanged();
    m_error.clear();
    m_reportStatus.clear();
    m_lastRead.clear();
    m_readThrough.clear();
    m_loaded = false;
    m_hasOlder = false;
    emit changed();
}

QString PlatformChat::path() const
{
    return QStringLiteral("/v1/me/friends/") + m_peer + QStringLiteral("/messages");
}

void PlatformChat::invalidate()
{
    if (busy())
        m_refreshPending = true;
    else
        refresh();
}

void PlatformChat::refresh()
{
    if (!m_account || m_peer.isEmpty() || busy() || !m_timer.isActive())
        return;
    m_refreshPending = false;
    if (!m_loaded) {
        fetch(Request::Latest, {});
        return;
    }

    const QString after = m_messages.isEmpty() ? QStringLiteral("0") : messageId(m_messages.constLast());
    fetch(Request::CatchUp, QStringLiteral("after=") + after);
}

void PlatformChat::loadOlder()
{
    if (!m_account || !m_hasOlder || busy() || m_messages.isEmpty())
        return;
    fetch(Request::Older, QStringLiteral("before=") + messageId(m_messages.constFirst()));
}

void PlatformChat::fetch(Request type, const QString& query)
{
    // apiRequest sets the URL path, so apply the query separately.
    auto request = m_account->apiRequest(path(), false);
    auto url = request.url();
    url.setQuery(query);
    request.setUrl(url);
    observe(m_network.get(request), type);
}

void PlatformChat::send(const QString& text)
{
    const QString body = text.trimmed();
    if (busy() || !m_loaded || !m_timer.isActive() || body.isEmpty() || body.size() > 2000 || m_pending.contains(m_peer))
        return;

    m_pending.insert(m_peer, {QUuid::createUuid().toString(QUuid::WithoutBraces), body});
    retry();
}

void PlatformChat::retry()
{
    if (!m_account || busy() || !m_timer.isActive() || !m_pending.contains(m_peer))
        return;

    const Draft draft = m_pending.value(m_peer);
    const QJsonObject data{{QStringLiteral("clientId"), draft.id}, {QStringLiteral("body"), draft.text}};
    observe(m_network.post(m_account->apiRequest(path()), QJsonDocument(data).toJson(QJsonDocument::Compact)),
            Request::Send);
}

void PlatformChat::discard()
{
    if (!busy() && m_pending.remove(m_peer)) {
        m_error.clear();
        emit changed();
    }
}

void PlatformChat::reportMessage(const QString& id, const QString& reason)
{
    if (!m_account || !m_loaded || busy() || id.toLongLong() <= 0)
        return;

    m_reportStatus.clear();
    const QJsonObject data{{QStringLiteral("reason"), reason}};
    const QString route = QStringLiteral("/v1/me/chat-reports/") + QString::number(id.toLongLong());
    observe(m_network.post(m_account->apiRequest(route), QJsonDocument(data).toJson(QJsonDocument::Compact)),
            Request::Report);
}

void PlatformChat::markRead()
{
    if (m_messages.isEmpty() || messageId(m_messages.constLast()).toLongLong() <= m_lastRead.toLongLong())
        return;

    m_readThrough = messageId(m_messages.constLast());
    const QJsonObject data{{QStringLiteral("through"), m_readThrough}};
    observe(m_network.put(m_account->apiRequest(path() + QStringLiteral("/read")),
                          QJsonDocument(data).toJson(QJsonDocument::Compact)), Request::MarkRead);
}

void PlatformChat::applyPage(const QJsonObject& data, Request type)
{
    const auto page = data.value(QStringLiteral("messages")).toArray();
    const auto messages = page.toVariantList();
    const bool older = type == Request::Older;
    const bool more = data.value(QStringLiteral("hasMore")).toBool();
    m_lastRead = data.value(QStringLiteral("lastReadId")).toString();
    if (type != Request::CatchUp)
        m_hasOlder = more;
    if (older)
        m_messages = messages + m_messages;
    else
        m_messages.append(messages);
    m_loaded = true;
    emit changed();
    if (!messages.isEmpty()) {
        emit messagesChanged();
        emit pageAdded(static_cast<int>(messages.size()), older);
    }

    if (type == Request::CatchUp && more && !messages.isEmpty())
        refresh();
    else if (!older)
        markRead();
}

void PlatformChat::observe(QNetworkReply* reply, Request type)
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

        if (type == Request::Report) {
            if (status == 204)
                m_reportStatus = tr("Message reported.");
            else if (status == 429)
                m_reportStatus = tr("Daily report limit reached. Try again later.");
            else
                m_reportStatus = tr("Could not report this message.");
        } else if (status == 404) {
            m_timer.stop();
            m_pending.remove(m_peer);
            m_messages.clear();
            emit messagesChanged();
            m_loaded = false;
            m_hasOlder = false;
            m_error = tr("This conversation is unavailable.");
        } else if (type == Request::Send && (status == 200 || status == 201)) {
            m_pending.remove(m_peer);
            m_error.clear();
            refresh();
        } else if (type == Request::Send) {
            if (status == 403 && data.value("status").toString() == QLatin1String("chat_suspended"))
                m_error = tr("Sending messages is temporarily suspended for this account.");
            else if (status == 429)
                m_error = tr("Too many messages. Try again in a minute.");
            else
                m_error = tr("Could not confirm delivery. Try again.");
        } else if (type == Request::MarkRead && status == 204) {
            m_lastRead = m_readThrough;
        } else if (status == 200 && data.value(QStringLiteral("messages")).isArray()) {
            if (!m_pending.contains(m_peer))
                m_error.clear();
            applyPage(data, type);
        } else if (!m_pending.contains(m_peer)) {
            m_error = tr("Could not synchronize the conversation. Reconnecting…");
        }

        emit changed();
        if (m_refreshPending)
            refresh();
    });
    emit changed();
}

}
