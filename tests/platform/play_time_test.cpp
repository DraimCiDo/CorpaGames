#include "play_process.h"
#include "play_time_session.h"
#include "play_time_store.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>

using namespace arachnel::core;

class PlayTimeTest : public QObject
{
    Q_OBJECT

private slots:
    void countsOnlyConsecutiveProcessObservations();
    void persistsCheckpointsAndRetriesWrites();
    void keepsUploadOwnershipAndLocalHistory();
    void recognizesTheActualNativeProcess();
    void requiresTheMappedExecutableForProton();
};

void PlayTimeTest::countsOnlyConsecutiveProcessObservations()
{
    PlayTimeSession session;
    const auto id = QUuid::createUuid();
    const qint64 utc = 1'800'000'000'000;
    QList<PlayTimeInterval> intervals;
    const auto record = [&intervals](const PlayTimeInterval& interval) {
        intervals.append(interval);
        return true;
    };
    session.start(QStringLiteral("game"), id);
    session.observe(false, 0, utc, record);
    session.observe(false, 1'500, utc + 1'500, record);
    session.observe(true, 3'000, utc + 3'000, record);
    session.observe(true, 4'500, utc + 4'500, record);
    session.observe(true, 6'000, utc + 3'606'000, record);
    session.observe(true, 7'500, utc + 3'607'500, record);
    session.observe(false, 9'000, utc + 3'609'000, record);
    session.observe(true, 10'500, utc + 3'610'500, record);
    session.observe(true, 70'500, utc + 3'670'500, record);
    session.observe(true, 72'000, utc + 3'672'000, record);
    session.finish(record);

    QCOMPARE(intervals.size(), 3);
    QCOMPARE(intervals[0].startedAtMs, utc + 3'000);
    QCOMPARE(intervals[1].startedAtMs, utc + 3'606'000);
    QCOMPARE(intervals[2].startedAtMs, utc + 3'670'500);
    for (qsizetype i = 0; i < intervals.size(); ++i) {
        QCOMPARE(intervals.at(i).sessionId, id);
        QCOMPARE(intervals.at(i).ordinal, i);
        QCOMPARE(intervals.at(i).durationMs, 1'500);
    }
}

void PlayTimeTest::persistsCheckpointsAndRetriesWrites()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString database = directory.filePath(QStringLiteral("play-time.sqlite"));
    const QString game = QStringLiteral("game");
    const qint64 utc = 1'800'000'000'000;
    PlayTimeSession session;
    const auto id = QUuid::createUuid();
    {
        PlayTimeStore store(database);
        bool fail = true;
        const auto record = [&](const PlayTimeInterval& interval) {
            return !fail && store.record(interval);
        };
        session.start(game, id);
        for (qint64 time = 0; time <= 15'000; time += 1'500)
            session.observe(true, time, utc + time, record);
        QCOMPARE(store.milliseconds(game), 0);
        fail = false;
        session.observe(true, 16'500, utc + 16'500, record);
        session.observe(false, 18'000, utc + 18'000, record);
        QCOMPARE(store.milliseconds(game), 16'500);
        QVERIFY(store.record({id, game, 0, utc, 15'000}));
        QCOMPARE(store.milliseconds(game), 16'500);
        QCOMPARE(store.milliseconds(QStringLiteral("other")), 0);
    }
    PlayTimeStore reopened(database);
    QCOMPARE(reopened.milliseconds(game), 16'500);

    session.start(game, QUuid::createUuid());
    const auto record = [&reopened](const PlayTimeInterval& interval) { return reopened.record(interval); };
    for (qint64 time = 0; time <= 16'500; time += 1'500)
        session.observe(true, time, utc + time, record);
    QCOMPARE(reopened.milliseconds(game), 31'500);
}

void PlayTimeTest::keepsUploadOwnershipAndLocalHistory()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString database = directory.filePath(QStringLiteral("play-time.sqlite"));
    const QString game = QStringLiteral("game");
    const auto accountA = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto accountB = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto canonical = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QUrl origin(QStringLiteral("https://games.example.test"));
    const auto utc = QDateTime::currentMSecsSinceEpoch() - 3'000;
    const auto unowned = PlayTimeInterval{QUuid::createUuid(), game, 0, utc, 1'000, {}};
    const auto owned = PlayTimeInterval{QUuid::createUuid(), game, 0, utc, 1'000, accountA};
    {
        PlayTimeStore store(database, nullptr, origin);
        QVERIFY(store.record(unowned));
        QVERIFY(store.record(owned));
        QCOMPARE(store.unmapped(accountA), QStringList{game});
        QVERIFY(store.pending(accountA).isEmpty());
        QVERIFY(store.unmapped(accountB).isEmpty());
        store.bindGame(game, canonical);
    }

    PlayTimeStore otherServer(database, nullptr, QUrl(QStringLiteral("https://other.example.test")));
    otherServer.bindGame(game, canonical);
    QVERIFY(otherServer.pending(accountA).isEmpty());
    PlayTimeStore store(database, nullptr, origin);
    QVERIFY(store.pending(accountB).isEmpty());
    const auto pending = store.pending(accountA);
    QCOMPARE(pending.size(), 1);
    QCOMPARE(pending.first().platformGameId, canonical);
    QCOMPARE(pending.first().interval.sessionId, owned.sessionId);
    store.invalidateMapping(pending.first());
    QVERIFY(store.pending(accountA).isEmpty());
    QCOMPARE(store.unmapped(accountA), QStringList{game});
    store.bindGame(game, canonical);
    QVERIFY(store.acknowledge(pending.first().interval));
    QVERIFY(store.record(owned));
    QVERIFY(store.pending(accountA).isEmpty());
    QCOMPARE(store.milliseconds(game), 2'000);
}

void PlayTimeTest::recognizesTheActualNativeProcess()
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_LINUX)
    QSKIP("Native play tracking is supported on Windows and Linux");
#endif
    const QString executable = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    const auto token = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    const auto startedAt = QDateTime::currentMSecsSinceEpoch();
    QProcess child;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("CORPAGAMES_PLAY_SESSION"), QString::fromLatin1(token));
    child.setProcessEnvironment(environment);
    child.start(executable, {QStringLiteral("--play-test-child")});
    QVERIFY(child.waitForStarted());
    QVERIFY(child.waitForReadyRead());
    QCOMPARE(child.readLine().trimmed(), QByteArray("ready"));
    const auto pid = child.processId();
    QVERIFY(playProcessAlive(pid, executable, token, false, startedAt));
    QVERIFY(!playProcessAlive(pid, executable + QStringLiteral(".different"), token, false, startedAt));
#if defined(Q_OS_LINUX)
    QVERIFY(!playProcessAlive(pid, executable, QByteArrayLiteral("another-session"), false, startedAt));
#else
    QVERIFY(!playProcessAlive(pid, executable, token, false, startedAt + 60'000));
#endif
    child.kill();
    QVERIFY(child.waitForFinished());
    QVERIFY(!playProcessAlive(pid, executable, token, false, startedAt));
}

void PlayTimeTest::requiresTheMappedExecutableForProton()
{
#if !defined(Q_OS_LINUX)
    QSKIP("Proton runs on Linux");
#else
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile image(directory.filePath(QStringLiteral("test game.exe")));
    QVERIFY(image.open(QIODevice::WriteOnly));
    QVERIFY(image.resize(4096));
    image.close();
    const QString executable = QFileInfo(image).canonicalFilePath();
    const auto token = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
    QProcess child;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("CORPAGAMES_PLAY_SESSION"), QString::fromLatin1(token));
    child.setProcessEnvironment(environment);
    child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--play-test-child"), executable});
    QVERIFY(child.waitForStarted());
    QVERIFY(child.waitForReadyRead());
    QCOMPARE(child.readLine().trimmed(), QByteArray("ready"));
    QVERIFY(playProcessAlive(child.processId(), executable, token, true, 0));
    QVERIFY(!playProcessAlive(child.processId(), executable, token, false, 0));
    QVERIFY(!playProcessAlive(child.processId(), executable, QByteArrayLiteral("another-session"), true, 0));
    child.kill();
    QVERIFY(child.waitForFinished());
#endif
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.value(1) == QStringLiteral("--play-test-child")) {
        QFile image(args.value(2));
        if (args.size() > 2 && (!image.open(QIODevice::ReadOnly) || !image.map(0, 4096)))
            return 1;
        std::puts("ready");
        std::fflush(stdout);
        return app.exec();
    }
    PlayTimeTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "play_time_test.moc"
