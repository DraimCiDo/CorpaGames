#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QStringList>
#include <QTimer>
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
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    explicit PlatformLobbies(PlatformAccount* account, QObject* parent = nullptr);

    bool busy() const { return bool(m_request); }
    QString gameTitle() const { return m_gameTitle; }
    QStringList modes() const { return m_modes; }
    QVariantList publicRooms() const { return m_publicRooms; }
    QVariantList myRooms() const { return m_myRooms; }
    QVariantMap room() const { return m_room; }
    QString invite() const { return m_invite; }
    QString error() const { return m_error; }

    Q_INVOKABLE void openPersonal();
    Q_INVOKABLE void openForGame(const QString& sourceId, const QString& entryId, const QString& title);
    Q_INVOKABLE void setActive(bool active);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void showRoom(const QString& id);
    Q_INVOKABLE void backToRooms();
    Q_INVOKABLE void createRoom(const QString& mode, bool privateRoom, int capacity);
    Q_INVOKABLE void joinRoom(const QString& id);
    Q_INVOKABLE void joinInvitation(const QString& invitation);
    Q_INVOKABLE void setReady(bool ready);
    Q_INVOKABLE void leaveRoom();
    Q_INVOKABLE void issueInvitation();

signals:
    void changed();
    void modesChanged();
    void showRequested();

private:
    using Completion = std::function<void(int, const QJsonObject&)>;

    void accountChanged();
    void resetView(const QString& reference, const QString& title);
    void refreshSelectedGame();
    void readRoom();
    void heartbeat();
    void enterRoom(const QString& id, const QString& code = {});
    void reportError(int status, const QJsonObject& response = {});
    void cancelRequest(QPointer<QNetworkReply>& request);
    void send(const QByteArray& method, const QString& path, const QJsonObject& body,
              Completion done, const QString& gameQuery = {}, bool lease = false);

    PlatformAccount* m_account;
    QString m_owner;
    QString m_reference;
    QString m_gameTitle;
    QString m_gameId;
    QString m_roomId;
    QString m_ownedRoom;
    QStringList m_modes;
    QVariantList m_publicRooms;
    QVariantList m_myRooms;
    QVariantMap m_room;
    QString m_invite;
    QString m_error;
    bool m_active = false;
    bool m_referenceMissing = false;
    bool m_modesLoaded = false;
    bool m_networkError = false;
    QTimer m_refreshTimer;
    QTimer m_heartbeatTimer;
    QPointer<QNetworkReply> m_request;
    QPointer<QNetworkReply> m_heartbeatRequest;
    QNetworkAccessManager m_network;
};

}
