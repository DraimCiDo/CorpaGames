#include "library_platform_identity.h"
#include "library_store.h"
#include "library_collections.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

using arachnel::core::LibraryCollections;
using arachnel::core::LibraryGame;
using arachnel::core::LibraryModel;
using arachnel::core::LibraryPlatformIdentity;
using arachnel::core::LibraryStore;

class LibraryPlatformIdentityTest : public QObject
{
    Q_OBJECT

private slots:
    void readsAndEnrichesLegacyLibrary();
    void filtersAndRestoresLocalCollections();
    void importsExecutableWithoutChangingFiles();
};

void LibraryPlatformIdentityTest::readsAndEnrichesLegacyLibrary()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-platform-") + QUuid::createUuid().toString(QUuid::Id128));
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QVERIFY(QDir().mkpath(dataDir));
    QFile file(dataDir + QStringLiteral("/library.json"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    const QByteArray legacy = R"([{"id":"edition/123","sourceId":"igruha","libraryId":"install-1","installPath":"/data/game","protonId":"preset-1","launchArgs":"--test","title":"Example"}])";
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
        QCOMPARE(model.entryForPlatformGame(canonical), gameId);
        QVERIFY(model.entryForPlatformGame(QString()).isEmpty());
        QCOMPARE(target, QByteArray("/test/v1/catalog/references/igruha/edition%2F123"));
        store.flush();

        server.close();
        identity.refresh(gameId);
        LibraryStore reopened;
        reopened.load();
        QCOMPARE(reopened.gameById(gameId)->platformGameId, canonical);
        QCOMPARE(reopened.gameById(gameId)->libraryId, QStringLiteral("install-1"));
        QCOMPARE(reopened.gameById(gameId)->installPath, QStringLiteral("/data/game"));
        QCOMPARE(reopened.gameById(gameId)->sourceId, QStringLiteral("igruha"));
        QCOMPARE(reopened.gameById(gameId)->protonId, QStringLiteral("preset-1"));
        QCOMPARE(reopened.gameById(gameId)->launchArgs, QStringLiteral("--test"));
    }

    QVERIFY(QDir(dataDir).removeRecursively());
}

void LibraryPlatformIdentityTest::filtersAndRestoresLocalCollections()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString fileName = directory.filePath(QStringLiteral("collections.json"));
    LibraryCollections collections;
    collections.load(fileName);
    const auto collection = collections.create(QStringLiteral("  Co-op  "), QStringLiteral("alpha"));
    const auto emptyCollection = collections.create(QStringLiteral("Later"));
    QVERIFY(!collection.isEmpty() && !emptyCollection.isEmpty());
    QVERIFY(collections.create(QStringLiteral("co-op")).isEmpty());
    QVERIFY(collections.setMembership(collection, QStringLiteral("beta"), true));
    QVERIFY(collections.setMembership(collection, QStringLiteral("beta"), true));
    QVERIFY(collections.rename(collection, QStringLiteral("Cooperative")));
    LibraryCollections reopened;
    reopened.load(fileName);
    const auto saved = reopened.items();
    QCOMPARE(saved.size(), 2);
    QCOMPARE(saved.first().toMap().value("id").toString(), collection);
    QCOMPARE(saved.first().toMap().value("name").toString(), QStringLiteral("Cooperative"));
    const auto members = saved.first().toMap().value("gameIds").toStringList();
    QCOMPARE(members, (QStringList{"alpha", "beta"}));
    QVERIFY(saved.last().toMap().value("gameIds").toStringList().isEmpty());

    LibraryGame alpha;
    alpha.id = QStringLiteral("alpha");
    alpha.title = QStringLiteral("Moon Patrol");
    alpha.genres = QStringLiteral("Action");
    alpha.sourceId = QStringLiteral("source-a");
    alpha.hasUpdate = true;
    LibraryGame beta;
    beta.id = QStringLiteral("beta");
    beta.title = QStringLiteral("Moon Survey");
    beta.genres = QStringLiteral("Simulation");
    beta.sourceId = QStringLiteral("source-b");
    LibraryModel model;
    model.setGames({alpha, beta});
    auto* filtered = model.filtered();
    QCOMPARE(filtered->rowCount(), 2);
    model.setFilters(" MOON   action ", "source-a", true, true, {"count:alpha"}, true, members);
    QCOMPARE(filtered->rowCount(), 1);
    QCOMPARE(filtered->index(0, 0).data(LibraryModel::GameIdRole).toString(), alpha.id);
    alpha.hasUpdate = false;
    QVERIFY(model.replaceGame(alpha));
    QCOMPARE(filtered->rowCount(), 0);
    model.setFilters({}, {}, false, false, {}, true, {});
    QCOMPARE(filtered->rowCount(), 0);
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(reopened.setMembership(collection, QStringLiteral("beta"), false));
    QVERIFY(reopened.remove(emptyCollection));
    QCOMPARE(reopened.items().first().toMap().value("gameIds").toStringList(), (QStringList{"alpha"}));
}

void LibraryPlatformIdentityTest::importsExecutableWithoutChangingFiles()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-import-") + QUuid::createUuid().toString(QUuid::Id128));
    const auto dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto executable = directory.filePath(QStringLiteral("My.Game.exe"));
    QFile payload(executable);
    QVERIFY(payload.open(QIODevice::WriteOnly));
    QCOMPARE(payload.write("local fixture"), 13);
    payload.close();

    LibraryStore store;
    QVERIFY(store.importLocalExecutable(directory.path()).isEmpty());
    const auto id = store.importLocalExecutable(executable);
    QVERIFY(!id.isEmpty());
    QCOMPARE(store.importLocalExecutable(executable), id);
    QCOMPARE(store.games().size(), 1);

    LibraryStore reopened;
    reopened.load();
    QVERIFY(reopened.gameById(id));
    const auto& game = *reopened.gameById(id);
    QCOMPARE(game.title, QStringLiteral("My.Game"));
    QCOMPARE(game.executableOverride, executable);
    QCOMPARE(game.installPath, directory.path());
    QVERIFY(game.isLocalImport());
    QVERIFY(!game.autoUpdate);
    reopened.removeGame(id);
    reopened.flush();
    QVERIFY(payload.open(QIODevice::ReadOnly));
    QCOMPARE(payload.readAll(), QByteArray("local fixture"));
    QCOMPARE(QDir(directory.path()).entryList(QDir::Files), (QStringList{"My.Game.exe"}));
    QVERIFY(QDir(dataDir).removeRecursively());
}

QTEST_GUILESS_MAIN(LibraryPlatformIdentityTest)
#include "library_platform_identity_test.moc"
