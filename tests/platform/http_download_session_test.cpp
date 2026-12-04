#include "http_download_session.h"
#include "job_install_artifact.h"
#include "job_store.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QPointer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QUuid>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using arachnel::core::HttpDownloadSession;

class HttpDownloadSessionTest : public QObject
{
    Q_OBJECT

private slots:
    void commitsOnlyCompleteResponses();
    void preservesTheExactArtifactAfterInterruptedInstallation();
};

void HttpDownloadSessionTest::commitsOnlyCompleteResponses()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const QByteArray complete(1024 * 1024, 'x');
    QPointer<QTcpSocket> openTransfer;
    connect(&server, &QTcpServer::newConnection, &server, [&]() {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            const auto route = socket->readAll().split(' ').value(1);
            const auto response = [socket](const QByteArray& status, qsizetype size, const QByteArray& name) {
                socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(size)
                              + "\r\nConnection: close\r\nContent-Disposition: attachment; filename=\""
                              + name + "\"\r\n\r\n");
            };
            if (route == "/full") {
                response("200 OK", complete.size(), "game.zip");
                socket->write(complete);
            } else if (route == "/partial") {
                response("206 Partial Content", 3, "game.zip");
                socket->write("bad");
            } else if (route == "/blocked-write") {
                response("200 OK", 3, "directory.zip");
                socket->write("bad");
            } else {
                response("200 OK", complete.size(), "game.zip");
                socket->write("bad");
                if (route == "/cancel") {
                    openTransfer = socket;
                    return;
                }
            }
            socket->disconnectFromHost();
        });
    });

    HttpDownloadSession session;
    QSignalSpy finished(&session, &HttpDownloadSession::httpFinished);
    QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
    const auto start = [&](const QString& route) {
        return session.addJob("job", origin + route, {}, directory.path());
    };
    const auto readArtifact = [&]() {
        QFile file(directory.filePath("game.zip"));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };

    QVERIFY(start("/full"));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(readArtifact(), complete);
    QCOMPARE(failed.size(), 0);

    QVERIFY(start("/truncated"));
    QTRY_COMPARE(failed.size(), 1);
    QCOMPARE(finished.size(), 1);
    QCOMPARE(readArtifact(), complete);

    QVERIFY(start("/partial"));
    QTRY_COMPARE(failed.size(), 2);
    QCOMPARE(finished.size(), 1);
    QCOMPARE(readArtifact(), complete);

    QVERIFY(QDir(directory.path()).mkdir("directory.zip"));
    QVERIFY(start("/blocked-write"));
    QTRY_COMPARE(failed.size(), 3);
    QCOMPARE(finished.size(), 1);

    QVERIFY(start("/cancel"));
    QTRY_VERIFY(openTransfer);
    session.cancel("job");
    QVERIFY(start("/full"));
    QTRY_COMPARE(finished.size(), 2);
    QCOMPARE(failed.size(), 3);
    QCOMPARE(readArtifact(), complete);
}

void HttpDownloadSessionTest::preservesTheExactArtifactAfterInterruptedInstallation()
{
    using namespace arachnel::core;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString requested = directory.filePath(QStringLiteral("Selected ISO.iso"));
    const QString unrelated = directory.filePath(QStringLiteral("Another release.rar"));
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("corpagames-handoff-")
                                         + QUuid::createUuid().toString(QUuid::Id128));
    const QString jobData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    for (const QString& name : {requested, unrelated}) {
        QFile file(name);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("payload"), 7);
    }

    JobEntry job;
    job.httpDownload = true;
    job.kind = JobKind::Update;
    job.id = QStringLiteral("existing-job");
    job.savePath = directory.path();
    job.artifactPath = requested;
    job.status = QStringLiteral("installing");
    job.transferCompletedAt = QStringLiteral("2026-01-01T04:30:00Z");
    job.expectedVersion = QStringLiteral("4.1");
    JobStore original;
    original.setJobs({job});
    JobStore restored;
    restored.load();
    QCOMPARE(restored.jobs().size(), 1);
    job = restored.jobs().first();
    QVERIFY(recoverInterruptedInstall(job, QStringLiteral("2026-01-01T04:40:00Z")));
    QCOMPARE(job.status, QStringLiteral("failed"));
    QCOMPARE(job.id, QStringLiteral("existing-job"));
    QCOMPARE(job.transferCompletedAt, QStringLiteral("2026-01-01T04:30:00Z"));
    QCOMPARE(job.completedAt, QStringLiteral("2026-01-01T04:40:00Z"));
    QCOMPARE(job.expectedVersion, QStringLiteral("4.1"));
    QCOMPARE(downloadInstallArtifact(job), requested);
    QVERIFY(QFile::remove(requested));
    QVERIFY(QFile::exists(unrelated));
    QVERIFY(downloadInstallArtifact(job).isEmpty());

    QFile empty(requested);
    QVERIFY(empty.open(QIODevice::WriteOnly));
    empty.close();
    QVERIFY(downloadInstallArtifact(job).isEmpty());

    JobEntry legacy;
    legacy.savePath = directory.path();
    QCOMPARE(downloadInstallArtifact(legacy), directory.path());
    legacy.status = QStringLiteral("installing");
    QVERIFY(!recoverInterruptedInstall(legacy, {}));
    JobEntry torrent = job;
    torrent.httpDownload = false;
    torrent.status = QStringLiteral("installing");
    torrent.artifactPath = directory.path();
    QVERIFY(recoverInterruptedInstall(torrent, job.completedAt));
    QCOMPARE(downloadInstallArtifact(torrent), directory.path());
    torrent.pluginDownload = true;
    torrent.status = QStringLiteral("installing");
    QVERIFY(!recoverInterruptedInstall(torrent, job.completedAt));
    QVERIFY(QDir(jobData).removeRecursively());
}

QTEST_GUILESS_MAIN(HttpDownloadSessionTest)
#include "http_download_session_test.moc"
