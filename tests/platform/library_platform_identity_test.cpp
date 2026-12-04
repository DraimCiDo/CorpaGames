#include "library_platform_identity.h"
#include "library_store.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUuid>

using arachnel::core::LibraryModel;
using arachnel::core::LibraryPlatformIdentity;
using arachnel::core::LibraryStore;

class LibraryPlatformIdentityTest : public QObject
{
    Q_OBJECT

private slots:
    void readsAndEnrichesLegacyLibrary();
};

void LibraryPlatformIdentityTest::readsAndEnrichesLegacyLibrary()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-platform-") + QUuid::createUuid().toString(QUuid::Id128));
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QVERIFY(QDir().mkpath(dataDir));
    QFile file(dataDir + QStringLiteral("/library.json"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray legacy = R"([{"id":"edition/123","sourceId":"igruha","libraryId":"install-1","installPath":"/data/game","title":"Example"}])";
    QCOMPARE(file.write(legacy), legacy.size());
    file.close();

    {
        LibraryStore store;
        LibraryModel model;
        store.load();
        model.setGames(store.games());
        const QString gameId = QStringLiteral("edition/123");
        const QString canonical = QStringLiteral("6594bb09-84a4-4a46-8c44-dced2806f730");
        QCOMPARE(model.gameInfo(gameId).value(QStringLiteral("installPath")).toString(), QStringLiteral("/data/game"));
        QVERIFY(store.gameById(gameId)->platformGameId.isEmpty());

        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray target;
        connect(&server, &QTcpServer::newConnection, this, [&server, &target]() {
            QTcpSocket* socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, &target]() {
                const QByteArray bytes = socket->peek(socket->bytesAvailable());
                if (!bytes.contains("\r\n\r\n"))
                    return;
                target = socket->readAll().split(' ').value(1);
                const QByteArray payload = R"({"id":"6594bb09-84a4-4a46-8c44-dced2806f730","title":"Example"})";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
                socket->disconnectFromHost();
            });
        });

        const QUrl endpoint(QStringLiteral("http://127.0.0.1:%1/test/").arg(server.serverPort()));
        LibraryPlatformIdentity identity(endpoint, store, model);
        identity.refresh(gameId);
        QTRY_COMPARE(model.gameInfo(gameId).value(QStringLiteral("platformGameId")).toString(), canonical);
        QCOMPARE(target, QByteArray("/test/v1/catalog/references/igruha/edition%2F123"));
        store.flush();

        server.close();
        identity.refresh(gameId);
        LibraryStore reopened;
        reopened.load();
        QCOMPARE(reopened.gameById(gameId)->platformGameId, canonical);
        QCOMPARE(reopened.gameById(gameId)->libraryId, QStringLiteral("install-1"));
        QCOMPARE(reopened.gameById(gameId)->installPath, QStringLiteral("/data/game"));
    }

    QVERIFY(QDir(dataDir).removeRecursively());
}

QTEST_GUILESS_MAIN(LibraryPlatformIdentityTest)
#include "library_platform_identity_test.moc"
