#include "download_completion_outbox.h"
#include "job_model.h"
#include "platform_account.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <QUrlQuery>

using arachnel::core::DownloadCompletionOutbox;
using arachnel::core::JobEntry;
using arachnel::core::PlatformAccount;

namespace {

struct Response {
    QByteArray status;
    QByteArray body;
};

QByteArray valueOfHeader(const QByteArray& header, const QByteArray& name)
{
    for (const auto& line : header.split('\n')) {
        const qsizetype separator = line.indexOf(':');
        if (separator > 0 && line.left(separator).compare(name, Qt::CaseInsensitive) == 0)
            return line.sliced(separator + 1).trimmed();
    }
    return {};
}

void respond(QTcpServer& server, const std::function<Response(const QByteArray&, const QByteArray&, const QByteArray&)>& handler)
{
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&server, handler]() {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, handler]() {
            const QByteArray bytes = socket->peek(socket->bytesAvailable());
            const qsizetype end = bytes.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const auto header = bytes.left(end);
            qsizetype length = 0;
            for (const auto& line : header.split('\n')) {
                if (line.toLower().startsWith("content-length:"))
                    length = line.sliced(15).trimmed().toInt();
            }
            if (bytes.size() < end + 4 + length)
                return;
            socket->readAll();
            const auto result = handler(header.left(header.indexOf("\r\n")), header, bytes.sliced(end + 4, length));
            socket->write("HTTP/1.1 " + result.status + "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                          + QByteArray::number(result.body.size()) + "\r\n\r\n" + result.body);
            socket->disconnectFromHost();
        });
    });
}

}

class PlatformAccountTest : public QObject
{
    Q_OBJECT

private slots:
    void authenticatesWithPkceAndRetriesAnUnacknowledgedDownload();
    void cannotSendCredentialsToInsecureRemoteEndpoints();
};

void PlatformAccountTest::authenticatesWithPkceAndRetriesAnUnacknowledgedDownload()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    DownloadCompletionOutbox outbox(directory.filePath(QStringLiteral("events.sqlite")));
    JobEntry job;
    job.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    job.entryId = QStringLiteral("test-game");
    job.sourceId = QStringLiteral("igruha");
    job.status = QStringLiteral("completed");
    job.completedAt = QStringLiteral("2026-01-02T03:04:05Z");
    QVERIFY(outbox.record(job));

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QString origin = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const QString profileId = QStringLiteral("a4e56fd2-3f12-49c5-b26e-a4d65099ce40");
    QByteArray tokenBody;
    QByteArray profileHeader;
    QList<QByteArray> batches;
    respond(server, [&](const QByteArray& line, const QByteArray& header, const QByteArray& body) -> Response {
        if (line.startsWith("POST /token ")) {
            tokenBody = body;
            return {"200 OK", R"({"access_token":"desktop-token","token_type":"Bearer"})"};
        }
        if (line.startsWith("PUT /v1/me ")) {
            profileHeader = header;
            return {"200 OK", R"({"profileId":"a4e56fd2-3f12-49c5-b26e-a4d65099ce40","displayName":"Player","visibility":"private"})"};
        }
        if (line.startsWith("POST /v1/download-completions ") && valueOfHeader(header, "authorization") == "Bearer desktop-token") {
            batches.append(body);
            return {batches.size() == 1 ? "503 Service Unavailable" : "204 No Content", {}};
        }
        return {"404 Not Found", {}};
    });

    QUrl authorization;
    PlatformAccount account({ QUrl(origin), QUrl(origin + "/authorize"), QUrl(origin + "/token"), QStringLiteral("desktop") },
                            [&authorization](const QUrl& url) { authorization = url; return true; }, &outbox);
    QVERIFY(account.configured());
    account.signIn();
    QVERIFY(account.busy());
    const QUrlQuery authorizationQuery(authorization);
    QCOMPARE(authorizationQuery.queryItemValue("code_challenge_method"), QStringLiteral("S256"));
    const QString state = authorizationQuery.queryItemValue("state");
    QVERIFY(!state.isEmpty());
    const QString redirect = authorizationQuery.queryItemValue("redirect_uri", QUrl::FullyDecoded);
    QVERIFY(redirect.startsWith("http://127.0.0.1:"));

    QNetworkAccessManager browser;
    auto* invalid = browser.get(QNetworkRequest(QUrl(redirect + "?code=invalid&state=wrong")));
    QTRY_VERIFY(invalid->isFinished());
    QCOMPARE(invalid->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 400);
    QVERIFY(tokenBody.isEmpty());
    QVERIFY(account.busy());

    auto* callback = browser.get(QNetworkRequest(QUrl(redirect + "?code=a%2Bb%252B&state=" + state)));
    QTRY_VERIFY(account.signedIn());
    QTRY_VERIFY(callback->isFinished());
    QCOMPARE(callback->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
    QCOMPARE(account.profileId(), profileId);
    QCOMPARE(account.displayName(), QStringLiteral("Player"));
    const QUrlQuery tokenQuery(QString::fromLatin1(tokenBody));
    QCOMPARE(tokenQuery.queryItemValue("redirect_uri", QUrl::FullyDecoded), redirect);
    QCOMPARE(tokenQuery.queryItemValue("code", QUrl::FullyDecoded), QStringLiteral("a+b%2B"));
    const QByteArray verifier = tokenQuery.queryItemValue("code_verifier").toLatin1();
    QVERIFY(verifier.size() >= 43);
    QVERIFY(verifier.size() <= 128);
    const QByteArray hash = QCryptographicHash::hash(verifier, QCryptographicHash::Sha256)
        .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QCOMPARE(QString::fromLatin1(hash), authorizationQuery.queryItemValue("code_challenge"));
    QCOMPARE(valueOfHeader(profileHeader, "authorization"), QByteArray("Bearer desktop-token"));

    QTRY_COMPARE(batches.size(), 1);
    QCOMPARE(outbox.pending(10).size(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(batches.size(), 2, 17000);
    QCOMPARE(batches[0], batches[1]);
    const auto event = QJsonDocument::fromJson(batches.first()).object().value("events").toArray().first().toObject();
    QCOMPARE(event.value("id").toString(), job.id);
    QTRY_VERIFY(outbox.pending(10).isEmpty());
    account.signOut();
    QVERIFY(!account.signedIn());
    QVERIFY(account.profileId().isEmpty());
}

void PlatformAccountTest::cannotSendCredentialsToInsecureRemoteEndpoints()
{
    int browserOpens = 0;
    PlatformAccount account({ QUrl("https://api.example.invalid/"), QUrl("https://issuer.example.invalid/authorize"),
                              QUrl("http://issuer.example.invalid/token"), QStringLiteral("desktop") },
                            [&browserOpens](const QUrl&) { ++browserOpens; return true; });
    QVERIFY(!account.configured());
    account.signIn();
    QCOMPARE(browserOpens, 0);
}

QTEST_GUILESS_MAIN(PlatformAccountTest)
#include "platform_account_test.moc"
