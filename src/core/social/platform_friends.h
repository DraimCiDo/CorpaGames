#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QWebSocket>

namespace arachnel::core {

class PlatformAccount;
class PlatformChat;

class PlatformFriends final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject* chat READ chat CONSTANT)
    Q_PROPERTY(QVariantList contacts READ contacts NOTIFY contactsChanged)
    Q_PROPERTY(QVariantMap found READ found NOTIFY changed)
    Q_PROPERTY(QVariantList searchResults READ searchResults NOTIFY changed)
    Q_PROPERTY(QVariantMap profile READ profile NOTIFY profileChanged)
    Q_PROPERTY(bool profileBusy READ profileBusy NOTIFY profileChanged)
    Q_PROPERTY(QString profileError READ profileError NOTIFY profileChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString transferCode READ transferCode NOTIFY changed)
    Q_PROPERTY(QString notice READ notice NOTIFY changed)

public:
    explicit PlatformFriends(PlatformAccount* account, QObject* parent = nullptr);

    QObject* chat() const;
    QVariantList contacts() const { return m_contacts; }
    QVariantMap found() const { return m_found; }
    QVariantList searchResults() const { return m_searchResults; }
    QVariantMap profile() const { return m_profile; }
    bool profileBusy() const { return !m_profileRequest.isNull(); }
    QString profileError() const { return m_profileError; }
    bool busy() const { return !m_request.isNull(); }
    bool loaded() const { return m_loaded; }
    QString error() const { return m_error; }
    QString transferCode() const { return m_transferCode; }
    QString notice() const { return m_notice; }

    Q_INVOKABLE void openChat(const QString& profileId);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void lookup(const QString& input);
    Q_INVOKABLE void openProfile(const QString& profileId);
    Q_INVOKABLE void closeProfile();
    Q_INVOKABLE void refreshProfile();
    Q_INVOKABLE void change(const QString& profileId, const QString& action,
                            const QString& relationshipId = {});
    Q_INVOKABLE void reportProfile(const QString& profileId, const QString& reason);
    Q_INVOKABLE void issueTransfer(const QString& ownKey, const QString& peerKey);
    Q_INVOKABLE void redeemTransfer(const QString& ownKey, const QString& peerKey, const QString& code);
    Q_INVOKABLE void clearTransfer();
    Q_INVOKABLE QUrl profileUrl(const QString& profileId) const;

signals:
    void changed();
    void contactsChanged();
    void profileChanged();
    void lobbyInvitationsChanged();
    void lobbiesChanged();

private:
    enum class Request { List, Lookup, Search, Change, Report, IssueTransfer, RedeemTransfer };
    void accountChanged();
    void connectNotifications();
    void syncChat();
    void observe(QNetworkReply* reply, Request type);
    void post(const QString& path, const QJsonObject& data, Request type);

    QPointer<PlatformAccount> m_account;
    PlatformChat* m_chat;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_request;
    QPointer<QNetworkReply> m_profileRequest;
    QTimer m_profileTimer;
    QString m_viewedProfile;
    QVariantMap m_profile;
    QString m_profileError;
    QTimer m_timer;
    QWebSocket m_notifications;
    bool m_refreshPending = false;
    QString m_owner;
    QVariantList m_contacts;
    QVariantMap m_found;
    QVariantList m_searchResults;
    QString m_error;
    QString m_notice;
    QString m_transferCode;
    bool m_loaded = false;
};

}
