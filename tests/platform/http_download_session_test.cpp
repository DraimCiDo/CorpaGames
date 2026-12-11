#include "catalog_parser.h"
#include "http_download_session.h"
#include "catalog_install_offer.h"
#include "job_install_artifact.h"
#include "job_store.h"
#include "plugin_catalog_json.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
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
    void describesSelectedCatalogFiles();
    void commitsOnlyCompleteResponses();
    void resumesWithValidatedRanges_data();
    void resumesWithValidatedRanges();
    void cancelDiscardsPausedData();
    void transfersAnArchiveBundle_data();
    void transfersAnArchiveBundle();
    void verifiesCatalogVolumes_data();
    void verifiesCatalogVolumes();
    void rejectsMalformedDeclaredPackages();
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

void HttpDownloadSessionTest::resumesWithValidatedRanges_data()
{
    QTest::addColumn<QString>("mode");
    QTest::addColumn<bool>("pause");
    QTest::newRow("network failure and restart") << QStringLiteral("append") << false;
    QTest::newRow("multiple interruptions") << QStringLiteral("append-twice") << false;
    QTest::newRow("pause and restart") << QStringLiteral("append") << true;
    QTest::newRow("server sends a replacement") << QStringLiteral("replace") << true;
    QTest::newRow("wrong range offset") << QStringLiteral("wrong-offset") << true;
    QTest::newRow("changed validator on partial response") << QStringLiteral("wrong-etag") << true;
    QTest::newRow("range no longer satisfiable") << QStringLiteral("unsatisfiable") << true;
    QTest::newRow("weak validator") << QStringLiteral("weak") << true;
    QTest::newRow("no validator") << QStringLiteral("no-etag") << true;
}

void HttpDownloadSessionTest::resumesWithValidatedRanges()
{
    QFETCH(QString, mode);
    QFETCH(bool, pause);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto url = QStringLiteral("http://127.0.0.1:%1/download").arg(server.serverPort());
    const QString id = QStringLiteral("release");
    const QString artifact = directory.filePath(QStringLiteral("game.iso"));
    const QByteArray original = "partDONE";
    const QByteArray replacement = "replacement";
    QList<QByteArray> requests;

    {
        QFile existing(artifact);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write("old-file"), 8);
    }

    auto readArtifact = [&]() {
        QFile file(artifact);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    connect(&server, &QTcpServer::newConnection, &server, [&]() {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            requests.append(socket->readAll().toLower());
            QByteArray status = "200 OK";
            QByteArray headers = "Content-Disposition: attachment; filename=game.iso\r\n";
            QByteArray body = replacement;
            qint64 length = body.size();
            if (requests.size() == 1) {
                if (mode == "weak")
                    headers += "ETag: W/\"first\"\r\n";
                else if (mode != "no-etag")
                    headers += "ETag: \"first\"\r\n";
                body = original.first(4);
                length = original.size();
            } else if (requests.size() == 2 && mode == "unsatisfiable") {
                status = "416 Range Not Satisfiable";
                headers += "Content-Range: bytes */8\r\n";
                body.clear();
                length = 0;
            } else if (mode == "append-twice") {
                status = "206 Partial Content";
                headers += "ETag: \"first\"\r\n";
                if (requests.size() == 2) {
                    headers += "Content-Range: bytes 4-7/8\r\n";
                    body = original.sliced(4, 2);
                    length = 4;
                } else {
                    headers += "Content-Range: bytes 6-7/8\r\n";
                    body = original.sliced(6);
                    length = body.size();
                }
            } else if (requests.size() == 2 && (mode == "append" || mode == "wrong-offset" || mode == "wrong-etag")) {
                status = "206 Partial Content";
                headers += mode == "wrong-etag" ? "ETag: \"second\"\r\n" : "ETag: \"first\"\r\n";
                headers += mode == "wrong-offset" ? "Content-Range: bytes 0-3/8\r\n" : "Content-Range: bytes 4-7/8\r\n";
                body = mode == "append" ? original.sliced(4) : QByteArray("BAD!");
                length = body.size();
            } else {
                headers += "ETag: \"second\"\r\n";
            }
            socket->write("HTTP/1.1 " + status + "\r\nConnection: close\r\nContent-Length: "
                          + QByteArray::number(length) + "\r\n" + headers + "\r\n" + body);
            if (requests.size() != 1 || !pause)
                socket->disconnectFromHost();
        });
    });

    {
        HttpDownloadSession first;
        QSignalSpy progress(&first, &HttpDownloadSession::httpProgress);
        QSignalSpy failed(&first, &HttpDownloadSession::httpFailed);
        QVERIFY(first.addJob(id, url, {}, directory.path()));
        if (pause) {
            QTRY_VERIFY(!progress.isEmpty());
            QVERIFY(first.pause(id));
            QVERIFY(failed.isEmpty());
        } else {
            QTRY_COMPARE(failed.size(), 1);
        }
        QCOMPARE(readArtifact(), QByteArray("old-file"));
    }

    HttpDownloadSession restarted;
    const bool mayResume = mode != "weak" && mode != "no-etag";
    QCOMPARE(restarted.hasPartial(id, url, directory.path()), mayResume);
    QVERIFY(!restarted.hasPartial(id, url + "?changed=1", directory.path()));
    QSignalSpy finished(&restarted, &HttpDownloadSession::httpFinished);
    QSignalSpy failed(&restarted, &HttpDownloadSession::httpFailed);
    QVERIFY(restarted.addJob(id, url, {}, directory.path()));
    if (mode == "append-twice") {
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(finished.isEmpty());
        QCOMPARE(readArtifact(), QByteArray("old-file"));
        QVERIFY(restarted.hasPartial(id, url, directory.path()));
        failed.clear();
        QVERIFY(restarted.addJob(id, url, {}, directory.path()));
    }
    QTRY_COMPARE(finished.size(), 1);
    QVERIFY(failed.isEmpty());
    QCOMPARE(finished.first().at(1).toString(), artifact);
    QCOMPARE(readArtifact(), mode.startsWith("append") ? original : replacement);
    QCOMPARE(requests.at(1).contains("\r\nrange: bytes=4-\r\n"), mayResume);
    QCOMPARE(requests.at(1).contains("\r\nif-range: \"first\"\r\n"), mayResume);
    const bool fallback = mode == "wrong-offset" || mode == "wrong-etag" || mode == "unsatisfiable";
    QCOMPARE(requests.size(), fallback || mode == "append-twice" ? 3 : 2);
    if (fallback)
        QVERIFY(!requests.at(2).contains("\r\nrange:"));
    if (mode == "append-twice")
        QVERIFY(requests.at(2).contains("\r\nrange: bytes=6-\r\n"));
    QVERIFY(!restarted.hasPartial(id, url, directory.path()));
}

void HttpDownloadSessionTest::cancelDiscardsPausedData()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto url = QStringLiteral("http://127.0.0.1:%1/game.zip").arg(server.serverPort());
    connect(&server, &QTcpServer::newConnection, &server, [&]() {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            socket->readAll();
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: 60\r\nETag: \"first\"\r\n\r\npartial");
        });
    });
    HttpDownloadSession session;
    QSignalSpy progress(&session, &HttpDownloadSession::httpProgress);
    QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
    QVERIFY(session.addJob("paused", url, {}, directory.path()));
    QTRY_VERIFY(!progress.isEmpty());
    QVERIFY(session.pause("paused"));
    QVERIFY(session.hasPartial("paused", url, directory.path()));
    session.cancel("paused", directory.path());
    QVERIFY(!session.hasPartial("paused", url, directory.path()));
    QVERIFY(!QFileInfo::exists(directory.filePath("game.zip")));
    QVERIFY(failed.isEmpty());
}

void HttpDownloadSessionTest::transfersAnArchiveBundle_data()
{
    QTest::addColumn<QString>("action");
    QTest::newRow("network failure") << QStringLiteral("retry");
    QTest::newRow("pause and restart") << QStringLiteral("pause");
    QTest::newRow("cancel and restart") << QStringLiteral("cancel");
}

void HttpDownloadSessionTest::transfersAnArchiveBundle()
{
    QFETCH(QString, action);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const QString first = origin + "/Game.7z.001?token=one";
    const QString second = origin + "/game.7z.002?token=two";
    const QStringList urls{first, second};
    QCOMPARE(HttpDownloadSession::bundleUrls(second, {second, first, first + "&mirror=1",
                                                       origin + "/other.7z.003"}), urls);
    QVERIFY(HttpDownloadSession::bundleUrls(first, {first, first + "&mirror=1"}).isEmpty());
    QCOMPARE(HttpDownloadSession::bundleUrls(origin + "/game.r00", {origin + "/game.rar"}),
             (QStringList{origin + "/game.rar", origin + "/game.r00"}));
    int firstRequests = 0;
    QList<QByteArray> secondRequests;
    connect(&server, &QTcpServer::newConnection, &server, [&]() {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            const auto request = socket->readAll().toLower();
            const bool isFirst = request.startsWith("get /game.7z.001?token=one ");
            if (isFirst)
                ++firstRequests;
            else
                secondRequests.append(request);
            const bool initialSecond = !isFirst && secondRequests.size() == 1;
            const bool usingRange = !isFirst && request.contains("\r\nrange: bytes=4-\r\n");
            QByteArray response = usingRange
                ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 4-7/8\r\nContent-Length: 4\r\n"
                : "HTTP/1.1 200 OK\r\nContent-Length: 8\r\n";
            response += "ETag: \"volume\"\r\nContent-Disposition: attachment; filename=generic.bin\r\n\r\n";
            response += isFirst ? "first001" : initialSecond ? "part" : usingRange ? "DONE" : "partDONE";
            socket->write(response);
            if (!initialSecond || action == "retry")
                socket->disconnectFromHost();
        });
    });

    {
        HttpDownloadSession session;
        QSignalSpy finished(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QSignalSpy progress(&session, &HttpDownloadSession::httpProgress);
        const QStringList gap{first, origin + "/Game.7z.003"};
        QVERIFY(!session.addBundle("bundle", gap, {}, directory.path()));
        QVERIFY(session.addBundle("bundle", urls, {}, directory.path()));
        QTRY_COMPARE(secondRequests.size(), 1);
        if (action == "retry")
            QTRY_COMPARE(failed.size(), 1);
        else
            QTRY_VERIFY(!progress.isEmpty() && progress.last().at(2).toLongLong() == 12);
        QVERIFY(finished.isEmpty());
        QVERIFY(QDir(directory.path()).entryList({"package-*"}, QDir::Dirs).isEmpty());
        QVERIFY(session.hasPartial("bundle", first, directory.path(), urls));
        if (action == "pause")
            QVERIFY(session.pause("bundle"));
        if (action == "cancel") {
            session.cancel("bundle", directory.path(), urls);
            QVERIFY(!session.hasPartial("bundle", first, directory.path(), urls));
        }
    }

    HttpDownloadSession restarted;
    QSignalSpy finished(&restarted, &HttpDownloadSession::httpFinished);
    QSignalSpy failed(&restarted, &HttpDownloadSession::httpFailed);
    QVERIFY(restarted.addBundle("bundle", urls, {}, directory.path()));
    QTRY_COMPARE(finished.size(), 1);
    QVERIFY(failed.isEmpty());
    QCOMPARE(firstRequests, action == "cancel" ? 2 : 1);
    QCOMPARE(secondRequests.size(), 2);
    QCOMPARE(secondRequests.last().contains("\r\nif-range: \"volume\"\r\n"), action != "cancel");
    const QDir package(finished.first().at(1).toString());
    QCOMPARE(package.entryList(QDir::Files), (QStringList{"Game.7z.001", "Game.7z.002"}));
    QFile firstFile(package.filePath("Game.7z.001"));
    QFile secondFile(package.filePath("Game.7z.002"));
    QVERIFY(firstFile.open(QIODevice::ReadOnly));
    QVERIFY(secondFile.open(QIODevice::ReadOnly));
    QCOMPARE(firstFile.readAll(), "first001");
    QCOMPARE(secondFile.readAll(), "partDONE");
    firstFile.close();
    secondFile.close();
    QVERIFY(!restarted.hasPartial("bundle", first, directory.path(), urls));
    QVERIFY(restarted.addBundle("bundle", urls, {}, directory.path()));
    QCOMPARE(finished.size(), 2);
    QCOMPARE(finished.last().at(1), finished.first().at(1));
    QCOMPARE(secondRequests.size(), 2);

    QDir downloads(directory.path());
    const QString stagingName = ".corpagames-" + package.dirName();
    QVERIFY(downloads.rename(package.dirName(), stagingName));
    const QByteArray hash = QCryptographicHash::hash("bundle", QCryptographicHash::Sha256).toHex();
    const QString stalePart = stagingName + "/.corpagames-http-" + QString::fromLatin1(hash);
    QVERIFY(downloads.mkpath(stalePart));
    QFile metadata(downloads.filePath(stalePart + "/state.json"));
    QVERIFY(metadata.open(QIODevice::WriteOnly));
    metadata.close();
    QVERIFY(restarted.addBundle("bundle", urls, {}, directory.path()));
    QCOMPARE(finished.size(), 3);
    QCOMPARE(package.entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot),
             (QStringList{"Game.7z.001", "Game.7z.002"}));
    QCOMPARE(secondRequests.size(), 2);
}

void HttpDownloadSessionTest::verifiesCatalogVolumes_data()
{
    QTest::addColumn<QString>("mode");
    QTest::newRow("valid resumed bundle") << QStringLiteral("valid");
    QTest::newRow("wrong size") << QStringLiteral("size");
    QTest::newRow("wrong hash after range") << QStringLiteral("sha256");
    QTest::newRow("installer with companion file") << QStringLiteral("installer");
    QTest::newRow("incomplete installer companion") << QStringLiteral("installer-size");
    QTest::newRow("damaged resumed installer companion") << QStringLiteral("installer-sha256");
}

void HttpDownloadSessionTest::verifiesCatalogVolumes()
{
    using namespace arachnel::core;
    QFETCH(QString, mode);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const QByteArray firstBody = "first001";
    const QByteArray secondBody = "partDONE";
    const auto descriptor = [&](const QString& id, const QString& name, const QByteArray& body) {
        return QJsonObject{
            {"url", origin + "/delivery?ticket=" + id},
            {"name", name},
            {"size", double(body.size())},
            {"sha256", QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex())},
        };
    };
    const bool installer = mode.startsWith("installer");
    const QString firstName = installer ? QStringLiteral("Setup.exe") : QStringLiteral("Game.7z.001");
    const QString secondName = installer ? QStringLiteral("setup-1.bin") : QStringLiteral("Game.7z.002");
    const auto one = descriptor("one", firstName, firstBody);
    const auto two = descriptor("two", secondName, secondBody);
    const QJsonArray volumes = installer ? QJsonArray{one, two} : QJsonArray{two, one};
    QJsonObject game{{"title", "Test game"}, {"steamAppId", "9000"}, {"downloadFiles", volumes},
                     {"addons", QJsonArray{QJsonObject{{"title", "Test addon"}, {"downloadFiles", volumes}}}}};
    const auto feed = [&](const QJsonObject& row) {
        return QJsonDocument(QJsonObject{{"entries", QJsonArray{row}}}).toJson(QJsonDocument::Compact);
    };
    auto parsed = parseCatalogFeed(feed(game), "test");
    QCOMPARE(parsed.size(), 1);
    prepareCatalogEntry(parsed.first());
    const auto urls = parsed.first().magnetUris;
    QCOMPARE(urls.size(), 2);
    const auto roundTrip = parsePluginCatalogJson(serializePluginCatalogJson(parsed), "test");
    QCOMPARE(roundTrip.size(), 1);
    QCOMPARE(roundTrip.first().magnetUris, urls);
    QCOMPARE(roundTrip.first().addons.size(), 1);
    QCOMPARE(roundTrip.first().addons.first().magnetUris, urls);
    QVERIFY(roundTrip.first().addons.first().delivery == ComponentDelivery::Direct);
    QCOMPARE(HttpDownloadSession::bundleUrls(urls.first(), urls), urls);

    QJsonObject unsafe = descriptor("two", "../game.7z.002", secondBody);
    game.insert("downloadFiles", QJsonArray{volumes.first(), unsafe});
    for (const auto& rows : {parseCatalogFeed(feed(game), "test"), parsePluginCatalogJson(feed(game), "test")}) {
        QCOMPARE(rows.size(), 1);
        QVERIFY(rows.first().magnetUris.isEmpty());
    }

    QList<QByteArray> requests;
    connect(&server, &QTcpServer::newConnection, &server, [&]() {
        auto* socket = server.nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"))
                return;
            const auto request = socket->readAll().toLower();
            requests.append(request);
            const bool first = request.startsWith("get /delivery?ticket=one ");
            if (first) {
                socket->write("HTTP/1.1 200 OK\r\nContent-Disposition: attachment; filename=wrong.bin\r\n"
                              "Content-Length: 8\r\nConnection: close\r\n\r\n" + firstBody);
            } else if (mode.endsWith("size")) {
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\npart");
            } else if (request.contains("\r\nrange: bytes=4-\r\n")) {
                socket->write("HTTP/1.1 206 Partial Content\r\nContent-Length: 4\r\nConnection: close\r\n"
                              "ETag: \"volume\"\r\nContent-Range: bytes 4-7/8\r\n\r\n"
                              + (mode.endsWith("sha256") ? QByteArray("FAKE") : secondBody.last(4)));
            } else {
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 8\r\nConnection: close\r\n"
                              "ETag: \"volume\"\r\n\r\n" + secondBody.first(4));
            }
            socket->disconnectFromHost();
        });
    });

    const QDir output(directory.path());
    {
        HttpDownloadSession session;
        QSignalSpy finished(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addBundle("explicit", urls, {}, directory.path()));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(finished.isEmpty());
        QCOMPARE(requests.size(), 2);
        QVERIFY(requests.first().startsWith("get /delivery?ticket=one "));
        QVERIFY(requests.last().startsWith("get /delivery?ticket=two "));
        QVERIFY(output.entryList({"package-*"}, QDir::Dirs).isEmpty());
        if (mode.endsWith("size")) {
            QVERIFY(failed.first().at(1).toString().contains("does not match the catalog"));
            return;
        }
    }

    HttpDownloadSession resumed;
    QSignalSpy finished(&resumed, &HttpDownloadSession::httpFinished);
    QSignalSpy failed(&resumed, &HttpDownloadSession::httpFailed);
    QVERIFY(resumed.addBundle("explicit", urls, {}, directory.path()));
    if (mode.endsWith("sha256")) {
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.first().at(1).toString().contains("does not match the catalog"));
        QVERIFY(finished.isEmpty());
        QVERIFY(output.entryList({"package-*"}, QDir::Dirs).isEmpty());
    } else {
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(failed.isEmpty());
        const QDir package(finished.first().at(1).toString());
        QStringList expected{firstName, secondName};
        expected.sort(Qt::CaseInsensitive);
        QCOMPARE(package.entryList(QDir::Files), expected);
        QFile downloaded(package.filePath(secondName));
        QVERIFY(downloaded.open(QIODevice::ReadOnly));
        QCOMPARE(downloaded.readAll(), secondBody);
    }
    QCOMPARE(requests.size(), 3);
    QVERIFY(requests.last().contains("\r\nif-range: \"volume\"\r\n"));
}

void HttpDownloadSessionTest::rejectsMalformedDeclaredPackages()
{
    using namespace arachnel::core;
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    HttpDownloadSession session;
    const auto urls = [](const QStringList& names) {
        QJsonArray files;
        for (const auto& name : names)
            files.append(QJsonObject{{"url", "https://files.test/?id=" + QString::number(files.size())}, {"name", name}});
        return catalogDownloadFiles(QJsonObject{{"downloadFiles", files}}).value_or(QStringList{});
    };
    for (const auto& names : {QStringList{"setup.exe", "SETUP.EXE"},
                              QStringList{"setup.exe", "data.7z.001", "data.7z.003"},
                              QStringList{"setup.exe", "data.7z.002"},
                              QStringList{"Game.part1.rar", "Game.part01.rar"}}) {
        const auto references = urls(names);
        QCOMPARE(references.size(), names.size());
        QVERIFY(!session.addBundle("bad", references, {}, directory.path()));
    }
    QVERIFY(!session.addBundle("mixed", urls({"setup.exe"}) + QStringList{"https://files.test/data.bin"}, {}, directory.path()));
    QVERIFY(QDir(directory.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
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
    QVERIFY(job.httpUrls.isEmpty());
    JobEntry bundle = job;
    bundle.artifactPath.clear();
    bundle.httpUrls = {"https://files.test/game.7z.001", "https://files.test/game.7z.002"};
    original.setJobs({bundle});
    restored.load();
    QCOMPARE(restored.jobs().first().httpUrls, bundle.httpUrls);
    QVERIFY(downloadInstallArtifact(restored.jobs().first()).isEmpty());
    QVERIFY(QDir(jobData).removeRecursively());
}

void HttpDownloadSessionTest::describesSelectedCatalogFiles()
{
    using namespace arachnel::core;
    const auto verified = QJsonDocument::fromJson(R"({"downloadFiles":[
        {"url":"https://files.example/a","name":"game.7z.001","size":"40","sha256":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
        {"url":"https://files.example/b","name":"game.7z.002","size":20,"sha256":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}
    ]})").object();
    const auto urls = catalogDownloadFiles(verified);
    QVERIFY(urls);
    const auto description = describeCatalogOfferFiles(*urls);
    QCOMPARE(description.size, 60);
    QVERIFY(description.checksums);
    const auto mixed = describeCatalogOfferFiles(*urls + QStringList{"https://files.example/other.zip"});
    QCOMPARE(mixed.size, 0);
    QVERIFY(!mixed.checksums);

    CatalogEntry first;
    first.steamAppId = QStringLiteral("123");
    first.title = QStringLiteral("Example Complete Edition");
    CatalogEntry other = first;
    QVERIFY(sameExplicitSteamEdition(first, other));
    other.title = QStringLiteral("Example Standard Edition");
    QVERIFY(!sameExplicitSteamEdition(first, other));
    other = first;
    other.steamAppId.clear();
    QVERIFY(!sameExplicitSteamEdition(first, other));
}

QTEST_GUILESS_MAIN(HttpDownloadSessionTest)
#include "http_download_session_test.moc"
