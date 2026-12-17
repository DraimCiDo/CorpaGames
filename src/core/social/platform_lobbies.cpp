#include "platform_lobbies.h"

#include "catalog_reference_path.h"
#include "lobby_installation.h"

#include <QtConcurrent>
#include <QFutureWatcher>
#include <QSysInfo>
#include "platform_account.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QUuid>
#include <QUrlQuery>

#include <algorithm>
#include <utility>

namespace arachnel::core {
namespace {

QString uuid(const QString& input)
{
    const QUuid id(input);
    return id.isNull() ? QString() : id.toString(QUuid::WithoutBraces);
}

QString roomPath(const QString& id)
{
    return QStringLiteral("/v1/lobbies/") + id;
}

QString currentPlatform()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#else
    return QSysInfo::productType() == QLatin1String("steamos") ? QStringLiteral("steamdeck") : QStringLiteral("linux");
#endif
}

const QString inboxPath = QStringLiteral("/v1/me/lobby-invitations");

}

PlatformLobbies::PlatformLobbies(PlatformAccount* account, QObject* parent)
    : QObject(parent), m_account(account)
{
    m_installationPool.setMaxThreadCount(1);
    m_refreshTimer.setInterval(6000);
    m_heartbeatTimer.setInterval(25000);
    connect(&m_refreshTimer, &QTimer::timeout, this, &PlatformLobbies::refresh);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &PlatformLobbies::heartbeat);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &PlatformLobbies::refreshInvitations);
    connect(account, &PlatformAccount::stateChanged, this, &PlatformLobbies::accountChanged);
    accountChanged();
}

void PlatformLobbies::cancelRequest(QPointer<QNetworkReply>& request)
{
    const auto pending = request;
    request.clear();
    if (pending)
        pending->abort();
}

void PlatformLobbies::accountChanged()
{
    const auto owner = m_account->profileId();
    if (m_owner == owner)
        return;
    m_owner = owner;
    cancelRequest(m_heartbeatRequest);
    cancelRequest(m_inboxRequest);
    m_inboxPending = false;
    m_inboxLoaded = false;
    m_invitations.clear();
    emit invitationsChanged();
    m_heartbeatTimer.stop();
    m_ownedRoom.clear();
    m_myRooms.clear();
    resetView(m_reference, m_gameTitle);
    if (!m_owner.isEmpty()) {
        m_heartbeatTimer.start();
        refresh();
        refreshInvitations();
    }
}

void PlatformLobbies::resetView(const QString& reference, const QString& title)
{
    clearCompatibility();
    cancelRequest(m_request);
    m_refreshPending = false;
    m_reference = reference;
    m_gameTitle = title;
    m_gameId.clear();
    m_catalogOffer.clear();
    m_roomId.clear();
    m_messageRoom.clear();
    m_messageBody.clear();
    m_messageId.clear();
    if (!m_modes.isEmpty()) {
        m_modes.clear();
        emit modesChanged();
    }
    m_publicRooms.clear();
    m_room.clear();
    m_invite.clear();
    m_error.clear();
    m_notice.clear();
    m_referenceMissing = false;
    m_modesLoaded = false;
    m_networkError = false;
    emit changed();
}

void PlatformLobbies::openPersonal()
{
    resetView({}, {});
    emit showRequested();
    refresh();
}

void PlatformLobbies::openForGame(const QString& sourceId, const QString& entryId, const QString& title,
                                  const QString& version)
{
    auto reference = catalogReferencePath(sourceId, entryId);
    if (sourceId == QLatin1String("steam-import")) {
        static const QRegularExpression steamEntry(QStringLiteral("\\Asteam-import-([0-9]{1,10})\\z"));
        const auto match = steamEntry.match(entryId);
        reference = match.hasMatch() ? catalogReferencePath(QStringLiteral("steam"), match.captured(1)) : QString();
    }
    resetView(reference, title);
    m_catalogOffer = {{"sourceId", sourceId}, {"entryId", entryId}, {"version", version}};
    emit showRequested();
    refresh();
}

void PlatformLobbies::setActive(bool active)
{
    m_active = active;
    if (active) {
        m_refreshTimer.start();
        refresh();
        refreshInvitations();
    } else {
        m_refreshTimer.stop();
        m_invite.clear();
        emit changed();
    }
}

QPointer<QNetworkReply>& PlatformLobbies::pendingRequest(RequestLane lane)
{
    switch (lane) {
    case RequestLane::Inbox: return m_inboxRequest;
    case RequestLane::Compatibility: return m_compatibilityRequest;
    case RequestLane::Lease: return m_heartbeatRequest;
    case RequestLane::View: return m_request;
    }
    Q_UNREACHABLE();
}

void PlatformLobbies::send(const QByteArray& method, const QString& path, const QJsonObject& body,
                            Completion done, const QString& gameQuery, RequestLane lane)
{
    auto& pending = pendingRequest(lane);
    if (m_owner.isEmpty() || pending)
        return;
    const bool withBody = method == "POST" || method == "PATCH" || (method == "PUT" && lane == RequestLane::View);
    auto request = m_account->apiRequest({}, withBody);
    auto endpoint = request.url();
    endpoint.setPath(endpoint.path(QUrl::FullyEncoded) + path, QUrl::StrictMode);
    if (!gameQuery.isEmpty()) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("gameId"), gameQuery);
        endpoint.setQuery(query);
    }
    request.setUrl(endpoint);
    const auto payload = withBody ? QJsonDocument(body).toJson(QJsonDocument::Compact) : QByteArray();
    auto* reply = m_network.sendCustomRequest(request, method, payload);
    pending = reply;
    connect(reply, &QNetworkReply::finished, this, [this, lane, reply, done = std::move(done)]() {
        reply->deleteLater();
        auto& current = pendingRequest(lane);
        if (current != reply)
            return;
        current.clear();
        int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto data = reply->bytesAvailable() <= 1024 * 1024 ? reply->readAll() : QByteArray();
        if ((status >= 200 && status < 300 && reply->error() != QNetworkReply::NoError)
            || (status == 200 && data.isEmpty()))
            status = 0;
        if (lane == RequestLane::View && status >= 200 && status < 300 && m_networkError) {
            m_networkError = false;
            m_error.clear();
        }
        done(status, QJsonDocument::fromJson(data).object());
        if (lane == RequestLane::View && m_refreshPending && !busy())
            QTimer::singleShot(0, this, &PlatformLobbies::refresh);
        if (lane == RequestLane::View)
            emit changed();
    });
    if (lane == RequestLane::View)
        emit changed();
}

void PlatformLobbies::reportError(int status, const QJsonObject& response)
{
    const auto reason = response.value("status").toString();
    m_networkError = status == 0 || status >= 500;
    if (reason == QLatin1String("rate_limited"))
        m_error = tr("Too many messages. Wait a minute before sending again.");
    else if (reason == QLatin1String("chat_suspended"))
        m_error = tr("Sending messages is temporarily suspended for this account.");
    else if (reason == QLatin1String("client_id_conflict"))
        m_error = tr("This message could not be retried. Edit the message and send it again.");
    else if (reason == QLatin1String("lobby_full"))
        m_error = tr("This lobby is full.");
    else if (reason == QLatin1String("already_hosting"))
        m_error = tr("Close your current lobby before creating another.");
    else if (status == 404)
        m_error = tr("The lobby or invitation is no longer available.");
    else if (status == 422)
        m_error = tr("This game mode is unavailable.");
    else
        m_error = tr("Could not reach the lobby service. Try again.");
    emit changed();
}

void PlatformLobbies::refresh()
{
    if (busy()) {
        m_refreshPending = true;
        return;
    }
    m_refreshPending = false;
    send("GET", QStringLiteral("/v1/me/lobbies"), {}, [this](int status, const QJsonObject& result) {
        if (status != 200) {
            reportError(status, result);
            return;
        }
        m_myRooms = result.value("lobbies").toArray().toVariantList();
        if (m_ownedRoom.isEmpty()) {
            for (const auto& entry : std::as_const(m_myRooms)) {
                const auto map = entry.toMap();
                if (map.value("owned").toBool()) {
                    m_ownedRoom = uuid(map.value("id").toString());
                    heartbeat();
                    break;
                }
            }
        }
        if (!m_active)
            return;
        if (!m_roomId.isEmpty())
            readRoom();
        else
            refreshSelectedGame();
    });
}

void PlatformLobbies::refreshSelectedGame()
{
    if (m_reference.isEmpty() || m_referenceMissing)
        return;
    if (m_gameId.isEmpty()) {
        send("GET", m_reference, {}, [this](int status, const QJsonObject& result) {
            if (status == 404) {
                m_referenceMissing = true;
                return;
            }
            m_gameId = status == 200 ? uuid(result.value("id").toString()) : QString();
            if (m_gameId.isEmpty())
                reportError(status, result);
            else
                refreshSelectedGame();
        });
        return;
    }
    loadCompatibility(m_gameId);
    if (m_modesLoaded) {
        send("GET", QStringLiteral("/v1/lobbies"), {}, [this](int status, const QJsonObject& result) {
            if (status == 200)
                m_publicRooms = result.value("lobbies").toArray().toVariantList();
            else
                reportError(status, result);
        }, m_gameId);
        return;
    }
    send("GET", QStringLiteral("/v1/lobbies/modes"), {}, [this](int status, const QJsonObject& result) {
        if (status != 200) {
            reportError(status, result);
            return;
        }
        m_modesLoaded = true;
        for (const auto& mode : result.value("modes").toArray())
            m_modes.append(mode.toString());
        emit modesChanged();
        emit compatibilityChanged();
        refreshSelectedGame();
    }, m_gameId);
}

void PlatformLobbies::heartbeat()
{
    if (m_ownedRoom.isEmpty())
        return;
    const auto owned = m_ownedRoom;
    send("PUT", roomPath(owned) + QStringLiteral("/heartbeat"), {}, [this, owned](int status, const QJsonObject&) {
        if (status == 404 && m_ownedRoom == owned) {
            m_ownedRoom.clear();
            refresh();
        }
    }, {}, RequestLane::Lease);
}

void PlatformLobbies::showRoom(const QString& id)
{
    if (busy() || uuid(id).isEmpty())
        return;
    m_roomId = uuid(id);
    clearCompatibility();
    m_room.clear();
    m_invite.clear();
    m_error.clear();
    m_notice.clear();
    readRoom();
}

void PlatformLobbies::readRoom()
{
    send("GET", roomPath(m_roomId), {}, [this](int status, const QJsonObject& result) {
        if (status == 200 && result.value("id").toString() == m_roomId) {
            m_room = result.toVariantMap();
            loadCompatibility(uuid(result.value("gameId").toString()));
        } else {
            if (status == 404) {
                m_roomId.clear();
                m_room.clear();
                m_invite.clear();
                clearCompatibility();
            }
            reportError(status, result);
        }
    });
}

QVariantList PlatformLobbies::compatibility() const
{
    auto result = m_installationSetups.isEmpty() ? m_compatibility : m_installationSetups;
    for (qsizetype index = 0; index < result.size(); ++index) {
        auto record = result.at(index).toMap();
        record.insert(QStringLiteral("setupIndex"), index);
        result[index] = record;
    }
    return result;
}

QVariantList PlatformLobbies::offerConnections() const
{
    if (!m_compatibilityLoaded || m_catalogOffer.isEmpty() || m_gameId.isEmpty()
        || m_gameId != m_compatibilityGame || m_owner.isEmpty())
        return {};
    QVariantList result;
    for (const auto& mode : m_modes) {
        auto offer = m_catalogOffer;
        offer.insert(QStringLiteral("mode"), mode);
        offer.insert(QStringLiteral("status"), lobbyOfferStatus(m_compatibility, mode,
            offer.value("sourceId").toString(), offer.value("entryId").toString(),
            offer.value("version").toString(), currentPlatform()));
        result.append(offer);
    }
    return result;
}

bool PlatformLobbies::setupCompatible(int setupIndex) const
{
    return setupIndex >= 0 && setupIndex < m_compatibility.size()
        && lobbySetupCompatible(m_compatibility.at(setupIndex).toMap(), m_room.value("setup").toMap());
}

void PlatformLobbies::selectSetup(int setupIndex)
{
    if (busy() || m_room.isEmpty() || m_room.value("ownerId").toString() != m_owner
        || setupIndex < 0 || setupIndex >= m_compatibility.size())
        return;
    const auto record = m_compatibility.at(setupIndex).toMap();
    QJsonObject body;
    for (const auto* key : {"edition", "store", "platform", "build", "runtime"})
        body.insert(QLatin1String(key), record.value(key).toString());
    send("PUT", roomPath(m_roomId) + QStringLiteral("/setup"), body,
         [this](int status, const QJsonObject& response) {
        if (status == 204) readRoom();
        else reportError(status, response);
    });
}

void PlatformLobbies::setSteamInvitation(const QString& invitation)
{
    if (busy() || m_room.isEmpty() || m_room.value("ownerId").toString() != m_owner)
        return;
    send("PUT", roomPath(m_roomId) + QStringLiteral("/connection"),
         {{"invitation", invitation.trimmed()}}, [this](int status, const QJsonObject&) {
        if (status == 204) {
            m_error.clear();
            readRoom();
        } else {
            m_error = tr("Could not share the invitation. Use a Steam lobby link for this game while you own the room.");
        }
    });
}

void PlatformLobbies::setInstalledGamesProvider(std::function<QVariantList()> provider)
{
    m_installedGames = std::move(provider);
    refreshInstallations();
}

void PlatformLobbies::refreshInstallations()
{
    if (!m_checkingInstallations)
        checkInstallations();
}

void PlatformLobbies::launchInstallation(int setupIndex, const QString& installationId)
{
    if (busy() || m_compatibilityRequest || !setupCompatible(setupIndex) || m_checkingInstallations || installationId.isEmpty() || m_owner.isEmpty() || m_room.isEmpty())
        return;
    const auto members = m_room.value("members").toList();
    if (std::none_of(members.begin(), members.end(), [this](const QVariant& member) {
        return member.toMap().value("profileId").toString() == m_owner;
    }))
        return;
    if (setupIndex < 0 || setupIndex >= m_compatibility.size())
        return;
    const auto record = m_compatibility.at(setupIndex).toMap();
    if (record.value("status") != QStringLiteral("manual") || record.value("mode") != m_room.value("mode"))
        return;
    m_checkingInstallations = true;
    emit compatibilityChanged();
    const auto room = m_roomId;
    send("GET", QStringLiteral("/v1/lobbies/compatibility"), {},
         [this, room, record, installationId](int status, const QJsonObject& response) {
        m_checkingInstallations = false;
        if (room != m_roomId)
            return;
        if (status != 200 || !response.value("entries").isArray()) {
            emit compatibilityChanged();
            reportError(status, response);
            return;
        }
        m_compatibility = response.value("entries").toArray().toVariantList();
        m_installationSetups.clear();
        for (qsizetype index = 0; index < m_compatibility.size(); ++index) {
            const auto candidate = m_compatibility.at(index).toMap();
            bool same = true;
            for (const auto* key : {"edition", "store", "platform", "build", "runtime", "mode"})
                same = same && candidate.value(key) == record.value(key);
            if (same && candidate.value("status") == QStringLiteral("manual") && setupCompatible(index)) {
                checkInstallations(index, installationId);
                return;
            }
        }
        m_error = tr("The lobby setup has changed. Check compatibility before launching.");
        emit compatibilityChanged();
        emit changed();
    }, m_compatibilityGame, RequestLane::Compatibility);
}

void PlatformLobbies::checkInstallations(int setupIndex, const QString& installationId)
{
    if (!m_installedGames || !m_compatibilityLoaded)
        return;
    const auto revision = ++m_matchRevision;
    const auto room = m_roomId;
    const auto owner = m_owner;
    m_checkingInstallations = true;
    emit compatibilityChanged();
    auto* watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcher<QVariantList>::finished, this,
            [this, watcher, revision, room, owner, setupIndex, installationId]() {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (revision != m_matchRevision)
            return;
        m_checkingInstallations = false;
        m_installationSetups = result;
        emit compatibilityChanged();
        if (setupIndex < 0 || setupIndex >= result.size() || owner != m_owner || room != m_roomId
            || !setupCompatible(setupIndex))
            return;
        const auto candidates = result.at(setupIndex).toMap().value("localInstallations").toList();
        for (const auto& candidate : candidates) {
            const auto map = candidate.toMap();
            if (map.value("id").toString() == installationId && map.value("status") == QStringLiteral("matched")) {
                activateVerifiedInstallation(setupIndex, installationId);
                return;
            }
        }
        m_error = tr("The installed game does not match the verified setup. Refresh compatibility and check the build.");
        emit changed();
    });
#if defined(Q_OS_WIN)
    const auto platform = QStringLiteral("windows");
#else
    const auto platform = QSysInfo::productType() == QLatin1String("steamos")
        ? QStringLiteral("steamdeck") : QStringLiteral("linux");
#endif
    const auto gameId = m_compatibilityGame;
    const auto records = m_compatibility;
    const auto games = m_installedGames();
    watcher->setFuture(QtConcurrent::run(&m_installationPool, [gameId, records, games, platform]() {
        return matchLobbyInstallations(gameId, records, games, platform);
    }));
}

void PlatformLobbies::activateVerifiedInstallation(int setupIndex, const QString& installationId)
{
    if (busy()) {
        m_error = tr("The lobby is refreshing. Try launching again.");
        emit changed();
        return;
    }
    send("GET", roomPath(m_roomId), {}, [this, setupIndex, installationId](int status, const QJsonObject& response) {
        if (status != 200) {
            reportError(status, response);
            return;
        }
        m_room = response.toVariantMap();
        if (!setupCompatible(setupIndex)) {
            m_error = tr("The lobby setup has changed. Check compatibility before launching.");
            emit changed();
            return;
        }
        m_error.clear();
        const auto record = m_compatibility.at(setupIndex).toMap();
        if (record.value("adapter") == QStringLiteral("steam_lobby")) {
            const auto appId = record.value("steamAppId").toString();
            const auto url = steamLobbyJoinUrl(m_room.value("steamInvitation").toString(), appId);
            if (url.isEmpty() || installationId != QStringLiteral("steam-import-") + appId) {
                m_error = tr("Ask the host to share a Steam lobby invitation for this game.");
                emit changed();
                return;
            }
            emit steamJoinRequested(installationId, url);
            return;
        }
        m_notice = tr("Game launch requested. Follow the verified connection instructions in this lobby.");
        emit changed();
        emit launchRequested(installationId);
    });
}

void PlatformLobbies::clearCompatibility()
{
    cancelRequest(m_compatibilityRequest);
    ++m_matchRevision;
    m_checkingInstallations = false;
    m_installationSetups.clear();
    m_compatibility.clear();
    m_declarations.clear();
    m_compatibilityGame.clear();
    m_compatibilityLoaded = false;
    emit compatibilityChanged();
}

void PlatformLobbies::loadCompatibility(const QString& gameId)
{
    if (gameId.isEmpty() || m_owner.isEmpty())
        return;
    if (m_compatibilityGame != gameId) {
        clearCompatibility();
        m_compatibilityGame = gameId;
    }
    if (m_compatibilityLoaded || m_compatibilityRequest)
        return;
    send("GET", QStringLiteral("/v1/lobbies/compatibility"), {},
         [this](int status, const QJsonObject& result) {
        if (status == 200 && result.value("entries").isArray()) {
            m_compatibility = result.value("entries").toArray().toVariantList();
            m_declarations = result.value("declarations").toArray().toVariantList();
            m_compatibilityLoaded = true;
            refreshInstallations();
            emit compatibilityChanged();
        }
    }, gameId, RequestLane::Compatibility);
}

void PlatformLobbies::backToRooms()
{
    if (busy())
        return;
    clearCompatibility();
    m_roomId.clear();
    m_room.clear();
    m_invite.clear();
    m_error.clear();
    m_notice.clear();
    refresh();
    emit changed();
}

void PlatformLobbies::createRoom(const QString& mode, bool privateRoom, int capacity)
{
    if (busy() || m_gameId.isEmpty() || !m_modes.contains(mode) || capacity < 2 || capacity > 16)
        return;
    m_error.clear();
    send("POST", QStringLiteral("/v1/lobbies"), {
        {"gameId", m_gameId}, {"mode", mode}, {"visibility", privateRoom ? "private" : "public"},
        {"capacity", capacity},
    }, [this](int status, const QJsonObject& result) {
        const auto id = uuid(result.value("id").toString());
        if ((status == 200 || status == 201) && !id.isEmpty()) {
            m_ownedRoom = id;
            showRoom(id);
        } else {
            reportError(status, result);
        }
    });
}

void PlatformLobbies::joinRoom(const QString& id)
{
    enterRoom(uuid(id));
}

void PlatformLobbies::joinInvitation(const QString& invitation)
{
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    static const QRegularExpression code(QStringLiteral("\\A[A-Za-z0-9_-]{32}\\z"));
    const auto parts = invitation.split(spaces, Qt::SkipEmptyParts);
    if (parts.size() != 2 || uuid(parts.first()).isEmpty() || !code.match(parts.last()).hasMatch()) {
        m_error = tr("Paste the lobby invitation with its room ID and code.");
        emit changed();
        return;
    }
    enterRoom(uuid(parts.first()), parts.last());
}

void PlatformLobbies::enterRoom(const QString& id, const QString& code)
{
    if (busy() || id.isEmpty())
        return;
    m_error.clear();
    QJsonObject body;
    if (!code.isEmpty())
        body.insert("code", code);
    send("PUT", roomPath(id) + QStringLiteral("/members/me"), body, [this, id](int status, const QJsonObject& result) {
        if (status == 204)
            showRoom(id);
        else
            reportError(status, result);
    });
}

void PlatformLobbies::sendMessage(const QString& text)
{
    const auto body = text.trimmed();
    if (busy() || m_roomId.isEmpty() || body.isEmpty() || body.size() > 2000)
        return;
    // Retry an uncertain HTTP result with the same id, including after reconnect.
    if (m_messageRoom != m_roomId || m_messageBody != body || m_messageId.isEmpty()) {
        m_messageRoom = m_roomId;
        m_messageBody = body;
        m_messageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    m_error.clear();
    send("POST", roomPath(m_roomId) + QStringLiteral("/messages"),
         {{"clientId", m_messageId}, {"body", body}}, [this, body](int status, const QJsonObject& result) {
        if (status == 200 || status == 201) {
            m_messageId.clear();
            emit messageSent(body);
            readRoom();
        } else {
            reportError(status, result);
        }
    });
}

void PlatformLobbies::setReady(bool ready)
{
    if (busy() || m_room.isEmpty())
        return;
    m_error.clear();
    send("PATCH", roomPath(m_roomId) + QStringLiteral("/members/me"), {{"ready", ready}},
         [this](int status, const QJsonObject& result) {
        if (status == 204)
            readRoom();
        else
            reportError(status, result);
    });
}

void PlatformLobbies::leaveRoom()
{
    if (busy() || m_room.isEmpty())
        return;
    m_error.clear();
    send("DELETE", roomPath(m_roomId) + QStringLiteral("/members/me"), {},
         [this](int status, const QJsonObject& result) {
        if (status != 204) {
            reportError(status, result);
            return;
        }
        if (m_ownedRoom == m_roomId)
            m_ownedRoom.clear();
        backToRooms();
    });
}

void PlatformLobbies::issueInvitation()
{
    if (busy() || m_room.value("ownerId").toString() != m_owner
        || m_room.value("visibility").toString() != QLatin1String("private"))
        return;
    m_error.clear();
    send("POST", roomPath(m_roomId) + QStringLiteral("/invitations"), {},
         [this](int status, const QJsonObject& result) {
        const auto code = result.value("code").toString();
        if (status == 201 && !code.isEmpty() && m_active)
            m_invite = m_roomId + u' ' + code;
        else if (status != 201 || code.isEmpty())
            reportError(status, result);
    });
}

void PlatformLobbies::refreshInvitations()
{
    if (m_owner.isEmpty())
        return;
    if (m_inboxRequest) {
        m_inboxPending = true;
        return;
    }
    send("GET", inboxPath, {}, [this](int status, const QJsonObject& result) {
        if (status == 200) {
            const auto next = result.value("invitations").toArray().toVariantList();
            if (next != m_invitations) {
                const bool received = m_inboxLoaded && std::any_of(next.cbegin(), next.cend(), [this](const QVariant& entry) {
                    return std::none_of(m_invitations.cbegin(), m_invitations.cend(), [&entry](const QVariant& known) {
                        return entry.toMap().value("id") == known.toMap().value("id");
                    });
                });
                m_invitations = next;
                emit invitationsChanged();
                if (received)
                    emit invitationReceived();
            }
            m_inboxLoaded = true;
        }
        if (std::exchange(m_inboxPending, false))
            refreshInvitations();
    }, {}, RequestLane::Inbox);
}

void PlatformLobbies::inviteFriend(const QString& profileId)
{
    const auto recipient = uuid(profileId);
    if (busy() || recipient.isEmpty() || m_room.value("ownerId").toString() != m_owner
        || m_roomId.isEmpty() || recipient == m_owner)
        return;
    m_error.clear();
    m_notice.clear();
    send("POST", roomPath(m_roomId) + QStringLiteral("/friend-invitations"), {{"recipientId", recipient}},
         [this](int status, const QJsonObject& result) {
        if (status == 204)
            m_notice = tr("Lobby invitation sent.");
        else
            reportError(status, result);
    });
}

void PlatformLobbies::respondToInvitation(const QString& invitationId, bool accept)
{
    const auto id = uuid(invitationId);
    if (busy() || id.isEmpty())
        return;
    m_error.clear();
    send(accept ? "PUT" : "DELETE", inboxPath + u'/' + id, {}, [this, accept](int status, const QJsonObject& result) {
        const auto room = uuid(result.value("lobbyId").toString());
        if (accept && status == 200 && !room.isEmpty())
            showRoom(room);
        else if (accept || status != 204)
            reportError(status, result);
        refreshInvitations();
    });
}

}
