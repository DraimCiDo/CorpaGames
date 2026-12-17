#include "library_platform_identity.h"
#include "library_store.h"
#include "library_collections.h"
#include "install_replacement.h"
#include "job_install_artifact.h"
#include "job_store.h"
#include "library_maintenance_service.h"
#include "local_achievements.h"
#include "steam_achievement_catalog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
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
    void importsSteamManifestsWithoutManagingFiles();
    void loadsSteamAchievementsFromCacheAfterRestart();
    void sortsLocalAchievementsAndScoresOnlyOpenedKnownRarity();
    void recoversPublishedUpdateUsingPersistedLibraryVersion();
    void commitsNewAndManualInstallsOnlyAfterDurableWrite();
    void retainsPreviousInstallationAcrossInterruptedCleanup();
    void recoversCommittedInitialOrManualInstall_data();
    void recoversCommittedInitialOrManualInstall();
};

void LibraryPlatformIdentityTest::recoversCommittedInitialOrManualInstall_data()
{
    QTest::addColumn<bool>("manual");
    QTest::newRow("initial-install") << false;
    QTest::newRow("manual-registration") << true;
}

void LibraryPlatformIdentityTest::recoversCommittedInitialOrManualInstall()
{
    using namespace arachnel::core;
    QFETCH(bool, manual);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-first-install-") + QUuid::createUuid().toString(QUuid::Id128));
    const auto dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    LibraryGame game;
    game.id = QStringLiteral("new-game");
    game.sourceId = QStringLiteral("igruha");
    game.version = QStringLiteral("1");
    game.installPath = directory.filePath(QStringLiteral("installed"));
    QVERIFY(QDir().mkpath(game.installPath));
    const auto executable = QDir(game.installPath).filePath(QStringLiteral("Game.exe"));
    QFile file(executable);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("game"), 4);
    file.close();
    if (manual)
        game.executableOverride = executable;
    JobEntry job;
    job.id = QStringLiteral("install-job");
    job.entryId = game.id;
    job.kind = JobKind::Download;
    job.status = QStringLiteral("installing");
    job.artifactPath = directory.filePath(QStringLiteral("removed-package.zip"));
    job.portableReplacementReceipt = QUuid::createUuid().toString(QUuid::Id128);
    JobStore queue;
    queue.setJobs({job});
    QVERIFY(queue.commitInstallAttempt(job));
    LibraryStore live;
    QVERIFY(live.commitPortableReplacement(game, job.portableReplacementReceipt));
    QVERIFY(!QFileInfo::exists(job.artifactPath));
    LibraryStore restarted;
    restarted.load();
    LibraryMaintenanceService(&restarted, nullptr, {}).pruneBrokenLibraryEntries();
    JobStore restoredQueue;
    restoredQueue.load();
    QCOMPARE(restoredQueue.jobs().size(), 1);
    auto interrupted = restoredQueue.jobs().first();
    QVERIFY(recoverInterruptedInstall(interrupted, QStringLiteral("2026-12-11T00:00:00Z"), restarted.portableReplacementReceipt(game.id)));
    QCOMPARE(interrupted.status, QStringLiteral("completed"));
    QCOMPARE(interrupted.detail, QStringLiteral("Installed"));
    QCOMPARE(restarted.gameById(game.id)->executableOverride, game.executableOverride);
    QVERIFY(QFileInfo::exists(executable));
    QVERIFY(!QFileInfo::exists(portableReplacementPath(game.installPath)));
    QVERIFY(QDir(dataDir).removeRecursively());
}

void LibraryPlatformIdentityTest::retainsPreviousInstallationAcrossInterruptedCleanup()
{
    using namespace arachnel::core;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto target = directory.filePath(QStringLiteral("game"));
    const auto stage = directory.filePath(QStringLiteral("stage"));
    const auto receipt = QUuid::createUuid().toString(QUuid::Id128);
    const auto backup = previousInstallationBackupPath(target, receipt);
    const auto journal = portableReplacementPath(target);
    const auto write = [](const QString& path, const QByteArray& data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    const auto read = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    QVERIFY(QDir().mkpath(target));
    QVERIFY(QDir().mkpath(stage));
    QVERIFY(write(QDir(target).filePath(QStringLiteral("unknown-progress.dat")), "player progress"));
    QVERIFY(write(QDir(stage).filePath(QStringLiteral("New.exe")), "new game"));
    QVERIFY(publishPortableReplacement(stage, target, nullptr, receipt));
    QVERIFY(!preservePortableReplacementBackup(target, QStringLiteral("invalid")));
    QVERIFY(preservePortableReplacementBackup(target, receipt));
    QVERIFY(recoverPortableReplacement(target));
    QCOMPARE(read(QDir(target).filePath(QStringLiteral("unknown-progress.dat"))), QByteArray("player progress"));
    QVERIFY(!QFileInfo::exists(backup));
    QVERIFY(!QFileInfo::exists(journal));
    QVERIFY(QDir().mkpath(stage));
    QVERIFY(write(QDir(stage).filePath(QStringLiteral("New.exe")), "new game"));
    QVERIFY(publishPortableReplacement(stage, target, nullptr, receipt));
    QVERIFY(preservePortableReplacementBackup(target, receipt));
    QVERIFY(write(backup, "existing unrelated file"));
    QVERIFY(!recoverPortableReplacement(target, nullptr, receipt));
    QCOMPARE(read(backup), QByteArray("existing unrelated file"));
    QCOMPARE(read(QDir(journal).filePath(QStringLiteral("previous/unknown-progress.dat"))), QByteArray("player progress"));
    QCOMPARE(read(QDir(journal).filePath(QStringLiteral("state"))), QByteArray("committed"));
    QVERIFY(QFile::remove(backup));
    QVERIFY(recoverPortableReplacement(target, nullptr, receipt));
    QCOMPARE(read(QDir(backup).filePath(QStringLiteral("previous/unknown-progress.dat"))), QByteArray("player progress"));
    QCOMPARE(read(QDir(backup).filePath(QStringLiteral("preserve"))), receipt.toLatin1() + '\n' + QFileInfo(target).absoluteFilePath().toUtf8());
    QCOMPARE(read(QDir(target).filePath(QStringLiteral("New.exe"))), QByteArray("new game"));
    QVERIFY(!QFileInfo::exists(journal));
    QVERIFY(recoverPortableReplacement(target, nullptr, receipt));
    const auto nextReceipt = QUuid::createUuid().toString(QUuid::Id128);
    QVERIFY(QDir().mkpath(stage));
    QVERIFY(write(QDir(stage).filePath(QStringLiteral("New.exe")), "next version"));
    QVERIFY(publishPortableReplacement(stage, target, nullptr, nextReceipt));
    QVERIFY(preservePortableReplacementBackup(target, nextReceipt));
    QVERIFY(recoverPortableReplacement(target, nullptr, nextReceipt));
    QCOMPARE(read(QDir(backup).filePath(QStringLiteral("previous/unknown-progress.dat"))), QByteArray("player progress"));
    QCOMPARE(read(QDir(previousInstallationBackupPath(target, nextReceipt)).filePath(QStringLiteral("previous/New.exe"))), QByteArray("new game"));
    QCOMPARE(read(QDir(target).filePath(QStringLiteral("New.exe"))), QByteArray("next version"));
}

void LibraryPlatformIdentityTest::commitsNewAndManualInstallsOnlyAfterDurableWrite()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-install-commit-") + QUuid::createUuid().toString(QUuid::Id128));
    const auto dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QVERIFY(QDir().mkpath(dataDir));
    const auto libraryPath = QDir(dataDir).filePath(QStringLiteral("library.json"));
    LibraryStore store;
    LibraryGame game;
    game.id = QStringLiteral("installer-game");
    game.sourceId = QStringLiteral("igruha");
    game.version = QStringLiteral("1");
    game.installPath = QStringLiteral("/installed/v1");
    QVERIFY(QDir().mkdir(libraryPath));
    QVERIFY(!store.commitInstalledGame(game));
    QVERIFY(store.games().isEmpty());
    QVERIFY(QDir().rmdir(libraryPath));
    QVERIFY(store.commitInstalledGame(game));
    LibraryStore restarted;
    restarted.load();
    QVERIFY(restarted.gameById(game.id));
    QCOMPARE(restarted.gameById(game.id)->version, QStringLiteral("1"));
    const QString receipt = QUuid::createUuid().toString(QUuid::Id128);
    QVERIFY(store.commitPortableReplacement(game, receipt));
    const auto backup = libraryPath + QStringLiteral(".bak");
    QVERIFY(QFile::rename(libraryPath, backup));
    QVERIFY(QDir().mkdir(libraryPath));
    game.version = QStringLiteral("2");
    game.installPath = QStringLiteral("/installed/v2");
    game.executableOverride = QStringLiteral("/installed/v2/Game.exe");
    QVERIFY(!store.commitInstalledGame(game));
    QCOMPARE(store.gameById(game.id)->version, QStringLiteral("1"));
    QCOMPARE(store.portableReplacementReceipt(game.id), receipt);
    QVERIFY(QDir().rmdir(libraryPath));
    QVERIFY(QFile::rename(backup, libraryPath));
    QVERIFY(store.commitInstalledGame(game));
    LibraryStore afterManualInstall;
    afterManualInstall.load();
    QCOMPARE(afterManualInstall.gameById(game.id)->version, QStringLiteral("2"));
    QCOMPARE(afterManualInstall.gameById(game.id)->installPath, QStringLiteral("/installed/v2"));
    QCOMPARE(afterManualInstall.gameById(game.id)->executableOverride, game.executableOverride);
    QVERIFY(afterManualInstall.portableReplacementReceipt(game.id).isEmpty());
    QVERIFY(QDir(dataDir).removeRecursively());
}

void LibraryPlatformIdentityTest::sortsLocalAchievementsAndScoresOnlyOpenedKnownRarity()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString definitions = directory.filePath("definitions.json");
    const QString objectProgress = directory.filePath("object.json");
    const QString arrayProgress = directory.filePath("array.json");
    const auto write = [](const QString& path, const QByteArray& data) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    QVERIFY(write(definitions, R"([{"name":"hidden","hidden":1,"displayName":"Spoiler","description":"Details"},
        {"name":"rare","displayName":"Rare"},{"name":"common"},{"name":"unknown"}])"));
    QVERIFY(write(objectProgress, R"({"rare":{"earned":true,"earned_time":20},"common":{"earned":false}})"));
    QVERIFY(write(arrayProgress, R"([{"name":"rare","earned":1,"earned_time":10},{"name":"unknown","earned":true}])"));
    const QVariantMap rarity{{"rare", QVariantMap{{"percent", 1.0}, {"points", 10}}},
                             {"common", QVariantMap{{"percent", 97.0}, {"points", 1}}},
                             {"hidden", QVariantMap{{"percent", 0.1}, {"points", 10}}}};
    const auto read = [&]() {
        return arachnel::core::readLocalAchievements({definitions}, {objectProgress, arrayProgress}, {{"rarity", rarity}});
    };
    const auto locked = read();
    const auto rows = locked.value("achievements").toList();
    QCOMPARE(rows.size(), 4);
    QCOMPARE(rows.at(0).toMap().value("id").toString(), QStringLiteral("rare"));
    QCOMPARE(rows.at(0).toMap().value("earnedAt").toLongLong(), 10);
    QCOMPARE(rows.at(1).toMap().value("id").toString(), QStringLiteral("common"));
    const auto hidden = rows.last().toMap();
    QVERIFY(hidden.value("concealed").toBool());
    QVERIFY(!hidden.contains("name") && !hidden.contains("description") && !hidden.contains("percent"));
    QCOMPARE(locked.value("points").toInt(), 10);
    QCOMPARE(locked.value("unlockedIds").toStringList(), (QStringList{"rare", "unknown"}));

    QVERIFY(write(objectProgress, R"({"hidden":{"earned":true,"earned_time":2}})"));
    const auto opened = read();
    const auto revealed = opened.value("achievements").toList().first().toMap();
    QCOMPARE(revealed.value("name").toString(), QStringLiteral("Spoiler"));
    QCOMPARE(revealed.value("description").toString(), QStringLiteral("Details"));
    QVERIFY(!revealed.value("concealed").toBool());
    QCOMPARE(opened.value("points").toInt(), 20);
}

void LibraryPlatformIdentityTest::loadsSteamAchievementsFromCacheAfterRestart()
{
    using arachnel::core::SteamAchievementCatalog;
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto url = QUrl(QStringLiteral("http://127.0.0.1:%1/test/").arg(server.serverPort()));
    QCOMPARE(server.serverAddress(), QHostAddress(QHostAddress::LocalHost));
    QTemporaryDir cache;
    QVERIFY(cache.isValid());
    QByteArray target;
    const QJsonObject snapshot{
        {QStringLiteral("status"), QStringLiteral("available")},
        {QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {QStringLiteral("achievements"), QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("FIRST")}}}},
    };
    const auto payload = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
    connect(&server, &QTcpServer::newConnection, this, [&]() {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            target = socket->readAll().split(' ').value(1);
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                          + QByteArray::number(payload.size()) + "\r\n\r\n" + payload);
            socket->disconnectFromHost();
        });
    });
    {
        SteamAchievementCatalog catalog(url, cache.path());
        QSignalSpy changed(&catalog, &SteamAchievementCatalog::catalogChanged);
        QCOMPARE(catalog.load("440", "russian").value("status").toString(), QStringLiteral("loading"));
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(target, QByteArray("/test/v1/achievements/steam/440?lang=russian"));
        QCOMPARE(changed.first().at(2).toMap().value("status").toString(), QStringLiteral("available"));
    }

    server.close();
    SteamAchievementCatalog reopened(url, cache.path());
    QSignalSpy changed(&reopened, &SteamAchievementCatalog::catalogChanged);
    const auto cached = reopened.load("440", "russian");
    QCOMPARE(cached.value("status").toString(), QStringLiteral("stale"));
    QCOMPARE(cached.value("achievements").toList().size(), 1);
    QCOMPARE(reopened.load("0440", "russian").value("status").toString(), QStringLiteral("not_supported"));
    QTRY_COMPARE(changed.size(), 1);
    QCOMPARE(changed.first().at(2).toMap(), cached);
    QCOMPARE(reopened.load("440", "english").value("status").toString(), QStringLiteral("loading"));
}

void LibraryPlatformIdentityTest::importsSteamManifestsWithoutManagingFiles()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-steam-") + QUuid::createUuid().toString(QUuid::Id128));
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QDir steamApps(directory.filePath(QStringLiteral("steamapps")));
    const QString installed = steamApps.filePath(QStringLiteral("common/Test Game"));
    QVERIFY(QDir().mkpath(installed));
    const auto writeManifest = [&](int id, const QString& installDir, int state) {
        QFile manifest(steamApps.filePath(QStringLiteral("appmanifest_%1.acf").arg(id)));
        const auto data = QStringLiteral("\"AppState\"\n{\n\"appid\" \"%1\"\n\"name\" \"Test\"\n"
                                         "\"installdir\" \"%2\"\n\"StateFlags\" \"%3\"\n}\n")
                              .arg(id).arg(installDir).arg(state).toUtf8();
        return manifest.open(QIODevice::WriteOnly) && manifest.write(data) == data.size();
    };
    QVERIFY(writeManifest(100, QStringLiteral("Test Game"), 4));
    QVERIFY(writeManifest(101, QStringLiteral("Missing Game"), 4));
    QVERIFY(writeManifest(102, QStringLiteral("../"), 4));
    QVERIFY(writeManifest(103, QStringLiteral("Test Game"), 2));
    LibraryStore store;
    QCOMPARE(store.importSteamLibraries({directory.path(), directory.path()}), 1);
    QCOMPARE(store.importSteamLibraries({directory.path()}), 0);
    LibraryStore reopened;
    reopened.load();
    QCOMPARE(reopened.games().size(), 1);
    const LibraryGame game = reopened.games().first();
    QCOMPARE(game.steamAppId, QStringLiteral("100"));
    QCOMPARE(game.installPath, QFileInfo(installed).canonicalFilePath());
    QVERIFY(game.isSteamImport() && game.isLocalImport() && !game.autoUpdate);
    QVERIFY(QDir(dataDir).removeRecursively());
}

void LibraryPlatformIdentityTest::recoversPublishedUpdateUsingPersistedLibraryVersion()
{
    using namespace arachnel::core;
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-platform-") + QUuid::createUuid().toString(QUuid::Id128));
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    LibraryGame game;
    game.id = QStringLiteral("portable-game");
    game.sourceId = QStringLiteral("igruha");
    game.installPath = directory.filePath(QStringLiteral("game"));
    game.version = QStringLiteral("1");
    LibraryStore liveStore;
    liveStore.upsertGame(game);
    liveStore.flush();

    QVERIFY(QDir().mkpath(game.installPath));
    QFile oldExe(QDir(game.installPath).filePath(QStringLiteral("Old.exe")));
    QVERIFY(oldExe.open(QIODevice::WriteOnly));
    oldExe.close();
    const QString staging = directory.filePath(QStringLiteral("staging"));
    const QString newExe = QDir(game.installPath).filePath(QStringLiteral("New.exe"));
    const QString receipt = QUuid::createUuid().toString(QUuid::Id128);
    const QString completedAt = QStringLiteral("2026-01-01T04:40:00Z");
    const QString artifactPath = directory.filePath(QStringLiteral("game.zip"));
    QFile artifact(artifactPath);
    QVERIFY(artifact.open(QIODevice::WriteOnly));
    QCOMPARE(artifact.write("package"), 7);
    artifact.close();
    JobStore queue;
    JobEntry job;
    job.id = QStringLiteral("update-job");
    job.entryId = game.id;
    job.kind = JobKind::Update;
    job.status = QStringLiteral("completed");
    job.artifactPath = artifactPath;
    queue.setJobs({job});
    job.status = QStringLiteral("installing");
    job.portableReplacementReceipt = receipt;
    QVERIFY(queue.commitInstallAttempt(job));
    JobStore restoredQueue;
    restoredQueue.load();
    QCOMPARE(restoredQueue.jobs().size(), 1);
    const JobEntry installingJob = restoredQueue.jobs().first();
    QCOMPARE(installingJob.portableReplacementReceipt, receipt);

    const auto publish = [&]() {
        if (!QDir().mkpath(staging))
            return false;
        QFile executable(QDir(staging).filePath(QStringLiteral("New.exe")));
        if (!executable.open(QIODevice::WriteOnly))
            return false;
        executable.close();
        return publishPortableReplacement(staging, game.installPath, nullptr, receipt);
    };

    QVERIFY(publish());
    QVERIFY(preservePortableReplacementBackup(game.installPath, receipt));
    QVERIFY(QFileInfo::exists(newExe));
    LibraryStore beforeCommit;
    beforeCommit.load();
    LibraryMaintenanceService(&beforeCommit, nullptr, {}).pruneBrokenLibraryEntries();
    QCOMPARE(beforeCommit.gameById(game.id)->version, QStringLiteral("1"));
    QVERIFY(oldExe.exists());
    QVERIFY(!QFileInfo::exists(newExe));
    JobEntry interruptedJob = installingJob;
    QVERIFY(recoverInterruptedInstall(interruptedJob, completedAt, beforeCommit.portableReplacementReceipt(game.id)));
    QCOMPARE(interruptedJob.status, QStringLiteral("failed"));
    QCOMPARE(downloadInstallArtifact(interruptedJob), artifactPath);

    QVERIFY(publish());
    QVERIFY(preservePortableReplacementBackup(game.installPath, receipt));
    game.version = QStringLiteral("2");
    const QString libraryPath = QDir(dataDir).filePath(QStringLiteral("library.json"));
    const QString savedLibrary = libraryPath + QStringLiteral(".bak");
    QVERIFY(QFile::rename(libraryPath, savedLibrary));
    QVERIFY(QDir().mkdir(libraryPath));
    QVERIFY(!liveStore.commitPortableReplacement(game, receipt));
    QCOMPARE(liveStore.gameById(game.id)->version, QStringLiteral("1"));
    QVERIFY(liveStore.portableReplacementReceipt(game.id).isEmpty());
    QVERIFY(QDir().rmdir(libraryPath));
    QVERIFY(QFile::rename(savedLibrary, libraryPath));
    QVERIFY(liveStore.commitPortableReplacement(game, receipt));
    LibraryStore afterCommit;
    afterCommit.load();
    LibraryMaintenanceService(&afterCommit, nullptr, {}).pruneBrokenLibraryEntries();
    QCOMPARE(afterCommit.gameById(game.id)->version, QStringLiteral("2"));
    QCOMPARE(afterCommit.portableReplacementReceipt(game.id), receipt);
    QVERIFY(QFileInfo::exists(newExe));
    QVERIFY(!oldExe.exists());
    QVERIFY(QFileInfo::exists(QDir(previousInstallationBackupPath(game.installPath, receipt)).filePath(QStringLiteral("previous/Old.exe"))));
    QVERIFY(!QFileInfo::exists(portableReplacementPath(game.installPath)));

    JobEntry finishedJob = installingJob;
    QVERIFY(recoverInterruptedInstall(finishedJob, completedAt, afterCommit.portableReplacementReceipt(game.id)));
    QCOMPARE(finishedJob.status, QStringLiteral("completed"));
    QCOMPARE(finishedJob.detail, QStringLiteral("Installed"));
    QCOMPARE(finishedJob.progress, 100);
    QCOMPARE(finishedJob.completedAt, completedAt);
    QVERIFY(!recoverInterruptedInstall(finishedJob, completedAt, receipt));

    // Retrying the same job creates a different attempt even for the same version.
    job.portableReplacementReceipt = QUuid::createUuid().toString(QUuid::Id128);
    QVERIFY(queue.commitInstallAttempt(job));
    restoredQueue.load();
    JobEntry retried = restoredQueue.jobs().first();
    QCOMPARE(retried.portableReplacementReceipt, job.portableReplacementReceipt);
    QVERIFY(recoverInterruptedInstall(retried, completedAt, receipt));
    QCOMPARE(retried.status, QStringLiteral("failed"));
    QCOMPARE(downloadInstallArtifact(retried), artifactPath);

    const QString queuePath = QDir(dataDir).filePath(QStringLiteral("jobs.json"));
    QVERIFY(QFile::remove(queuePath));
    QVERIFY(QDir().mkdir(queuePath));
    job.portableReplacementReceipt.clear();
    QVERIFY(!queue.commitInstallAttempt(job));
    QCOMPARE(queue.jobById(job.id)->portableReplacementReceipt, retried.portableReplacementReceipt);
    QVERIFY(QDir(dataDir).removeRecursively());
}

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
