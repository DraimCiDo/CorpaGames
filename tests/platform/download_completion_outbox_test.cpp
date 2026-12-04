#include "download_completion_outbox.h"
#include "job_model.h"
#include "job_store.h"

#include <QDir>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

using arachnel::core::DownloadCompletionOutbox;
using arachnel::core::JobEntry;
using arachnel::core::JobKind;
using arachnel::core::JobStore;

class DownloadCompletionOutboxTest : public QObject
{
    Q_OBJECT

private slots:
    void retriesAcrossRestartsWithoutReplayingAcknowledgedJobs();
    void recordsOnlyCompletedFullDownloads();
    void recoversVerifiedTransfersFromPersistedJobs();
};

static JobEntry completedDownload()
{
    JobEntry job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.entryId = QStringLiteral("test-game");
    job.sourceId = QStringLiteral("igruha");
    job.status = QStringLiteral("completed");
    job.completedAt = QStringLiteral("2026-01-02T03:04:05Z");
    job.transferCompletedAt = job.completedAt;
    return job;
}

void DownloadCompletionOutboxTest::retriesAcrossRestartsWithoutReplayingAcknowledgedJobs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString database = directory.filePath(QStringLiteral("download-events.sqlite"));
    const JobEntry first = completedDownload();
    JobEntry later = completedDownload();
    later.transferCompletedAt = QStringLiteral("2026-01-03T03:04:05Z");
    {
        DownloadCompletionOutbox outbox(database);
        DownloadCompletionOutbox concurrentWriter(database);
        QVERIFY(outbox.record(later));
        QVERIFY(outbox.record(first));
        JobEntry replayed = first;
        replayed.transferCompletedAt = later.transferCompletedAt;
        QVERIFY(concurrentWriter.record(replayed));
        const auto batch = outbox.pending(1);
        QCOMPARE(batch.size(), 1);
        QCOMPARE(batch.first().id, first.id);
        QCOMPARE(batch.first().occurredAt, QDateTime::fromString(first.completedAt, Qt::ISODate));
    }
    {
        DownloadCompletionOutbox reopened(database);
        QCOMPARE(reopened.pending(5).size(), 2);
        QVERIFY(reopened.acknowledge(first.id));
    }
    DownloadCompletionOutbox reopened(database);
    QVERIFY(reopened.record(first));
    QVERIFY(reopened.acknowledge(first.id));
    const auto pending = reopened.pending(5);
    QCOMPARE(pending.size(), 1);
    QCOMPARE(pending.first().id, later.id);
}

void DownloadCompletionOutboxTest::recordsOnlyCompletedFullDownloads()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    DownloadCompletionOutbox outbox(directory.filePath(QStringLiteral("download-events.sqlite")));

    JobEntry update = completedDownload();
    update.kind = JobKind::Update;
    QVERIFY(outbox.record(update));
    JobEntry addon = completedDownload();
    addon.parentEntryId = QStringLiteral("base-game");
    QVERIFY(outbox.record(addon));
    JobEntry cancelled = completedDownload();
    cancelled.status = QStringLiteral("cancelled");
    cancelled.transferCompletedAt.clear();
    QVERIFY(outbox.record(cancelled));
    JobEntry failed = completedDownload();
    failed.status = QStringLiteral("failed");
    failed.transferCompletedAt.clear();
    QVERIFY(outbox.record(failed));
    JobEntry imported = completedDownload();
    imported.transferCompletedAt.clear();
    QVERIFY(outbox.record(imported));
    JobEntry unfinished = imported;
    unfinished.status = QStringLiteral("downloading");
    QVERIFY(outbox.record(unfinished));
    QVERIFY(outbox.pending(5).isEmpty());
    JobEntry owned = completedDownload();
    owned.pluginDownload = true;
    QVERIFY(outbox.record(owned));
    JobEntry http = completedDownload();
    http.httpDownload = true;
    QVERIFY(outbox.record(http));
    QCOMPARE(outbox.pending(5).size(), 2);
}

void DownloadCompletionOutboxTest::recoversVerifiedTransfersFromPersistedJobs()
{
    QStandardPaths::setTestModeEnabled(true);
    const QString previousName = QCoreApplication::applicationName();
    QCoreApplication::setApplicationName(QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    JobEntry plugin = completedDownload();
    plugin.pluginDownload = true;
    JobEntry legacy = completedDownload();
    legacy.transferCompletedAt.clear();
    {
        JobStore jobs;
        jobs.setJobs({legacy, plugin});
    }
    JobStore reopened;
    reopened.load();
    QDir(dataPath).removeRecursively();
    QCoreApplication::setApplicationName(previousName);
    QStandardPaths::setTestModeEnabled(false);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    DownloadCompletionOutbox outbox(directory.filePath(QStringLiteral("events.sqlite")));
    QCOMPARE(reopened.jobs().size(), 2);
    for (const auto& job : reopened.jobs())
        QVERIFY(outbox.record(job));
    const auto pending = outbox.pending(10);
    QCOMPARE(pending.size(), 1);
    QCOMPARE(pending.first().id, plugin.id);
    QCOMPARE(pending.first().occurredAt, QDateTime::fromString(plugin.transferCompletedAt, Qt::ISODate));
}

QTEST_GUILESS_MAIN(DownloadCompletionOutboxTest)
#include "download_completion_outbox_test.moc"
