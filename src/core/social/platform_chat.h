#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>

namespace arachnel::core {

class PlatformAccount;

class PlatformChat final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString peer READ peer NOTIFY changed)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool hasOlder READ hasOlder NOTIFY changed)
    Q_PROPERTY(QString pendingText READ pendingText NOTIFY changed)
    Q_PROPERTY(QString reportStatus READ reportStatus NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    explicit PlatformChat(PlatformAccount* account, QObject* parent = nullptr);

    QString peer() const { return m_peer; }
    QVariantList messages() const { return m_messages; }
    bool busy() const { return !m_request.isNull(); }
    bool ready() const { return m_loaded; }
    bool hasOlder() const { return m_hasOlder; }
    QString pendingText() const { return m_pending.value(m_peer).text; }
    QString reportStatus() const { return m_reportStatus; }
    QString error() const { return m_error; }

    void open(const QString& profileId);
    void invalidate();
    Q_INVOKABLE void close();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void loadOlder();
    Q_INVOKABLE void send(const QString& text);
    Q_INVOKABLE void retry();
    Q_INVOKABLE void discard();
    Q_INVOKABLE void reportMessage(const QString& id, const QString& reason);

signals:
    void changed();
    void messagesChanged();
    void pageAdded(int count, bool older);

private:
    enum class Request { Latest, CatchUp, Older, Send, MarkRead, Report };
    struct Draft { QString id; QString text; };
    QString path() const;
    void fetch(Request type, const QString& query);
    void observe(QNetworkReply* reply, Request type);
    void applyPage(const QJsonObject& data, Request type);
    void markRead();

    QPointer<PlatformAccount> m_account;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_request;
    QTimer m_timer;
    QHash<QString, Draft> m_pending;
    QVariantList m_messages;
    QString m_peer;
    QString m_owner;
    QString m_error;
    QString m_reportStatus;
    QString m_readThrough;
    QString m_lastRead;
    bool m_refreshPending = false;
    bool m_loaded = false;
    bool m_hasOlder = false;
};

}
