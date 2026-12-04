#include "http_download_session.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QPointer>
#include <QSignalSpy>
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

QTEST_GUILESS_MAIN(HttpDownloadSessionTest)
#include "http_download_session_test.moc"
