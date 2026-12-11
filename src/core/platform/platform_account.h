#pragma once

#include <QNetworkAccessManager>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

namespace arachnel::core {

class DownloadCompletionOutbox;
class PlayTimeStore;
class PlatformChat;
class PlatformFriends;
class PlatformLobbies;
class CoreController;

class PlatformAccount final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap customization READ customization NOTIFY customizationChanged)
    Q_PROPERTY(bool customizationBusy READ customizationBusy NOTIFY customizationChanged)
    Q_PROPERTY(QString customizationError READ customizationError NOTIFY customizationChanged)
    Q_PROPERTY(bool configured READ configured CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY stateChanged)
    Q_PROPERTY(QString profileId READ profileId NOTIFY stateChanged)
    Q_PROPERTY(QString displayName READ displayName NOTIFY stateChanged)
    Q_PROPERTY(QString profileVisibility READ profileVisibility NOTIFY stateChanged)
    Q_PROPERTY(QUrl profileUrl READ profileUrl NOTIFY stateChanged)
    Q_PROPERTY(bool publicProfile READ publicProfile NOTIFY stateChanged)
    Q_PROPERTY(QUrl publicProfileUrl READ publicProfileUrl NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QVariantList providers READ providers NOTIFY providersChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(bool devicesBusy READ devicesBusy NOTIFY devicesChanged)
    Q_PROPERTY(QString devicesError READ devicesError NOTIFY devicesChanged)
    Q_PROPERTY(bool emailVerified READ emailVerified NOTIFY securityChanged)
    Q_PROPERTY(bool securityBusy READ securityBusy NOTIFY securityChanged)
    Q_PROPERTY(QString securityNotice READ securityNotice NOTIFY securityChanged)
    Q_PROPERTY(QString securityError READ securityError NOTIFY securityChanged)

public:
    explicit PlatformAccount(QUrl apiUrl, DownloadCompletionOutbox* outbox = nullptr, QObject* parent = nullptr);

    void setPlayTimeStore(PlayTimeStore* store) { m_playTime = store; }
    void setPresenceGame(const QString& gameId);

    QVariantMap customization() const { return m_customization; }
    bool customizationBusy() const { return !m_customizationRequest.isNull(); }
    QString customizationError() const { return m_customizationError; }
    Q_INVOKABLE void loadCustomization();
    Q_INVOKABLE void saveCustomization(const QVariantMap& draft, const QUrl& avatar, const QUrl& cover,
                                      bool removeAvatar, bool removeCover);
    bool configured() const { return m_configured; }
    bool busy() const { return m_busy; }
    bool signedIn() const { return !m_profileId.isEmpty(); }
    QString profileId() const { return m_profileId; }
    QString displayName() const { return m_displayName; }
    QString profileVisibility() const { return m_profileVisibility; }
    QUrl profileUrl() const;
    bool publicProfile() const { return m_profileVisibility == QLatin1String("public"); }
    QUrl publicProfileUrl() const;
    QString error() const { return m_error; }
    QVariantList devices() const { return m_devices; }
    QVariantList providers() const { return m_providers; }
    bool devicesBusy() const { return bool(m_deviceRequest); }
    QString devicesError() const { return m_devicesError; }
    bool emailVerified() const { return m_emailVerified; }
    bool securityBusy() const { return bool(m_securityRequest) || bool(m_dataRequest); }
    QString securityNotice() const { return m_securityNotice; }
    QString securityError() const { return m_securityError; }

    Q_INVOKABLE void signIn(const QString& email, const QString& password);
    Q_INVOKABLE void registerAccount(const QString& email, const QString& password, const QString& displayName);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void refreshProviders();
    Q_INVOKABLE void unlinkProvider(const QString& profileId, const QString& provider, const QString& subject, const QString& password);
    Q_INVOKABLE void exportAccount(const QUrl& destination);
    Q_INVOKABLE void deleteAccount(const QString& profileId, const QString& password);
    Q_INVOKABLE void refreshEmailStatus();
    Q_INVOKABLE void requestEmailVerification();
    Q_INVOKABLE void confirmEmail(const QString& code);
    Q_INVOKABLE void requestPasswordReset(const QString& email);
    Q_INVOKABLE void resetPassword(const QString& code, const QString& password);
    Q_INVOKABLE void revokeDevice(const QString& sessionId);
    Q_INVOKABLE void revokeOtherDevices();
    Q_INVOKABLE void setPublicProfile(bool isPublic);
    Q_INVOKABLE void setProfileVisibility(const QString& visibility);
    Q_INVOKABLE void setDisplayName(const QString& name);

signals:
    void stateChanged();
    void customizationChanged();
    void customizationSaved();
    void devicesChanged();
    void securityChanged();
    void providersChanged();
    void providerUnlinked();
    void playTimeIdentityNeeded(const QString& gameId);
    void presenceGameIdentityNeeded();

private:
    friend class PlatformChat;
    friend class PlatformFriends;
    friend class PlatformLobbies;
    friend class CoreController;

    void authenticate(const QString& route, const QJsonObject& input, bool registration);
    void observeCustomization(QNetworkReply* reply, bool saving);
    void startSession(const QByteArray& response);
    void updateProfile(const QJsonObject& patch);
    QNetworkRequest apiRequest(const QString& path, bool json = true) const;
    void uploadDownloadCompletions();
    void uploadPlayTime();
    void publishPresence();
    void reset(const QString& failure = {});
    void requestAccountChange(const QString& profileId, const QString& password, const QString& path,
                              QJsonObject details, bool deleting);
    enum class EmailOperation { Status, RequestVerify, ConfirmVerify, RequestReset, ResetPassword };
    void emailRequest(EmailOperation operation, const QJsonObject& body = {});
    void requestDevices(const QByteArray& method, const QString& path, const QString& revokeId = {});

    QVariantMap m_customization;
    QString m_customizationError;
    QPointer<QNetworkReply> m_customizationRequest;
    QUrl m_apiUrl;
    DownloadCompletionOutbox* m_outbox;
    PlayTimeStore* m_playTime = nullptr;
    bool m_configured;
    bool m_busy = false;
    bool m_downloadUploadsAllowed = true;
    QString m_profileVisibility = QStringLiteral("private");
    QString m_error;
    QString m_profileId;
    QString m_displayName;
    QByteArray m_accessToken;
    QString m_presenceGameId;
    QPointer<QNetworkReply> m_request;
    QPointer<QNetworkReply> m_deviceRequest;
    QVariantList m_devices;
    QVariantList m_providers;
    QString m_devicesError;
    QPointer<QNetworkReply> m_securityRequest;
    QPointer<QNetworkReply> m_dataRequest;
    bool m_emailVerified = false;
    QString m_securityNotice;
    QString m_securityError;
    QPointer<QNetworkReply> m_uploadReply;
    QPointer<QNetworkReply> m_playTimeReply;
    QPointer<QNetworkReply> m_presenceReply;
    QTimer m_uploadTimer;
    QTimer m_presenceTimer;
    QTimer m_tokenTimer;
    QNetworkAccessManager m_network;
};

}
