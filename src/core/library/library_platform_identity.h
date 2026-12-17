#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QUrl>

namespace arachnel::core {

class LibraryModel;
class LibraryStore;

class LibraryPlatformIdentity final : public QObject
{
    Q_OBJECT

public:
    LibraryPlatformIdentity(QUrl apiBaseUrl, LibraryStore& store, LibraryModel& model, QObject* parent = nullptr);
    bool isConfigured() const;
    void refresh(const QString& gameId);

signals:
    void identityResolved(const QString& gameId, const QString& platformGameId);

private:
    QUrl m_apiBaseUrl;
    LibraryStore& m_store;
    LibraryModel& m_model;
    QSet<QString> m_pending;
    QNetworkAccessManager m_network;
};

}
