#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>
#include <functional>

namespace arachnel::core {

class DownloadCompletionOutbox;

struct PlatformAccountConfig {
    QUrl apiUrl;
    QUrl authorizationUrl;
    QUrl tokenUrl;
    QString clientId;
};

class PlatformAccount final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool configured READ configured CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY stateChanged)
    Q_PROPERTY(QString profileId READ profileId NOTIFY stateChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    PlatformAccount(PlatformAccountConfig config, std::function<bool(const QUrl&)> openBrowser,
                    DownloadCompletionOutbox* outbox = nullptr, QObject* parent = nullptr);

    bool configured() const { return m_configured; }
    bool busy() const { return m_busy; }
    bool signedIn() const { return !m_profileId.isEmpty(); }
    QString profileId() const { return m_profileId; }
    QString displayName() const { return m_displayName; }
    QString error() const { return m_error; }

    Q_INVOKABLE void signIn();
    Q_INVOKABLE void signOut();

signals:
    void stateChanged();

private:
    void receiveCallback(QTcpSocket* socket, const QString& expectedState);
    void exchangeCode(const QString& code);
    void provisionProfile(const QByteArray& response);
    QNetworkRequest authenticatedRequest(const QString& path) const;
    void uploadDownloadCompletions();
    void sendRequest(QNetworkRequest request, const QByteArray& method, const QByteArray& body,
                     const QString& failure, std::function<void(const QByteArray&)> onSuccess);
    void reset(const QString& failure = {});

    PlatformAccountConfig m_config;
    std::function<bool(const QUrl&)> m_openBrowser;
    DownloadCompletionOutbox* m_outbox;
    bool m_configured = false;
    bool m_busy = false;
    QString m_error;
    QString m_state;
    QString m_verifier;
    QString m_redirectUri;
    QString m_profileId;
    QString m_displayName;
    QByteArray m_accessToken;
    QPointer<QNetworkReply> m_request;
    QPointer<QNetworkReply> m_uploadReply;
    QTcpServer m_listener;
    QTimer m_timeout;
    QTimer m_uploadTimer;
    QTimer m_tokenTimer;
    QNetworkAccessManager m_network;
};

}
