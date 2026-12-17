#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QThreadPool>
#include <QVariantMap>
#include <functional>

namespace arachnel::core {

class PlatformAccount;

class PlatformLobbies final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString gameTitle READ gameTitle NOTIFY changed)
    Q_PROPERTY(QStringList modes READ modes NOTIFY modesChanged)
    Q_PROPERTY(QVariantList publicRooms READ publicRooms NOTIFY changed)
    Q_PROPERTY(QVariantList myRooms READ myRooms NOTIFY changed)
    Q_PROPERTY(QVariantMap room READ room NOTIFY changed)
    Q_PROPERTY(QString invite READ invite NOTIFY changed)
    Q_PROPERTY(QVariantList invitations READ invitations NOTIFY invitationsChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QVariantList compatibility READ compatibility NOTIFY compatibilityChanged)
    Q_PROPERTY(QVariantList declarations READ declarations NOTIFY compatibilityChanged)
    Q_PROPERTY(QVariantList offerConnections READ offerConnections NOTIFY compatibilityChanged)
    Q_PROPERTY(bool compatibilityLoaded READ compatibilityLoaded NOTIFY compatibilityChanged)
    Q_PROPERTY(bool checkingInstallations READ checkingInstallations NOTIFY compatibilityChanged)

public:
    explicit PlatformLobbies(PlatformAccount* account, QObject* parent = nullptr);

    bool busy() const { return bool(m_request); }
    QString gameTitle() const { return m_gameTitle; }
    QStringList modes() const { return m_modes; }
    QVariantList publicRooms() const { return m_publicRooms; }
    QVariantList myRooms() const { return m_myRooms; }
    QVariantMap room() const { return m_room; }
    QString invite() const { return m_invite; }
    QVariantList invitations() const { return m_invitations; }
    QString notice() const { return m_notice; }
    QString error() const { return m_error; }
    QVariantList compatibility() const;
    QVariantList declarations() const { return m_declarations; }
    QVariantList offerConnections() const;
    bool compatibilityLoaded() const { return m_compatibilityLoaded; }

    bool checkingInstallations() const { return m_checkingInstallations; }
    void setInstalledGamesProvider(std::function<QVariantList()> provider);
    Q_INVOKABLE bool setupCompatible(int setupIndex) const;
    Q_INVOKABLE void selectSetup(int setupIndex);
    Q_INVOKABLE void setSteamInvitation(const QString& invitation);
    Q_INVOKABLE void refreshInstallations();
    Q_INVOKABLE void launchInstallation(int setupIndex, const QString& installationId);
    Q_INVOKABLE void openPersonal();
    Q_INVOKABLE void openForGame(const QString& sourceId, const QString& entryId, const QString& title,
                                 const QString& version = {});
    Q_INVOKABLE void setActive(bool active);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void showRoom(const QString& id);
    Q_INVOKABLE void backToRooms();
    Q_INVOKABLE void createRoom(const QString& mode, bool privateRoom, int capacity);
    Q_INVOKABLE void joinRoom(const QString& id);
    Q_INVOKABLE void joinInvitation(const QString& invitation);
    Q_INVOKABLE void setReady(bool ready);
    Q_INVOKABLE void sendMessage(const QString& text);
    Q_INVOKABLE void leaveRoom();
    Q_INVOKABLE void issueInvitation();
    Q_INVOKABLE void inviteFriend(const QString& profileId);
    Q_INVOKABLE void respondToInvitation(const QString& invitationId, bool accept);
    void refreshInvitations();

signals:
    void changed();
    void messageSent(const QString& body);
    void modesChanged();
    void showRequested();
    void invitationsChanged();
    void invitationReceived();
    void compatibilityChanged();
    void launchRequested(const QString& installationId);
    void steamJoinRequested(const QString& installationId, const QUrl& invitation);

private:
    using Completion = std::function<void(int, const QJsonObject&)>;
    enum class RequestLane { View, Lease, Inbox, Compatibility };
    void loadCompatibility(const QString& gameId);
    void clearCompatibility();
    void activateVerifiedInstallation(int setupIndex, const QString& installationId);
    void checkInstallations(int setupIndex = -1, const QString& installationId = {});

    void accountChanged();
    void resetView(const QString& reference, const QString& title);
    void refreshSelectedGame();
    void readRoom();
    void heartbeat();
    void enterRoom(const QString& id, const QString& code = {});
    void reportError(int status, const QJsonObject& response = {});
    void cancelRequest(QPointer<QNetworkReply>& request);
    QPointer<QNetworkReply>& pendingRequest(RequestLane lane);
    void send(const QByteArray& method, const QString& path, const QJsonObject& body,
              Completion done, const QString& gameQuery = {}, RequestLane lane = RequestLane::View);

    PlatformAccount* m_account;
    QString m_owner;
    QString m_reference;
    QString m_gameTitle;
    QString m_gameId;
    QString m_roomId;
    QString m_ownedRoom;
    QString m_messageRoom;
    QString m_messageBody;
    QString m_messageId;
    QStringList m_modes;
    QVariantList m_declarations;
    QVariantMap m_catalogOffer;
    QVariantList m_publicRooms;
    QVariantList m_myRooms;
    QVariantMap m_room;
    QVariantList m_invitations;
    QVariantList m_compatibility;
    QString m_compatibilityGame;
    std::function<QVariantList()> m_installedGames;
    QVariantList m_installationSetups;
    int m_matchRevision = 0;
    bool m_checkingInstallations = false;
    QThreadPool m_installationPool;
    bool m_compatibilityLoaded = false;
    QString m_invite;
    QString m_error;
    QString m_notice;
    bool m_active = false;
    bool m_refreshPending = false;
    bool m_referenceMissing = false;
    bool m_modesLoaded = false;
    bool m_networkError = false;
    bool m_inboxPending = false;
    bool m_inboxLoaded = false;
    QTimer m_refreshTimer;
    QTimer m_heartbeatTimer;
    QPointer<QNetworkReply> m_request;
    QPointer<QNetworkReply> m_heartbeatRequest;
    QPointer<QNetworkReply> m_inboxRequest;
    QPointer<QNetworkReply> m_compatibilityRequest;
    QNetworkAccessManager m_network;
};

}
