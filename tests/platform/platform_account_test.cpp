#include "download_completion_outbox.h"
#include "cloud_save_resolution.h"
#include "job_model.h"
#include "platform_account.h"
#include "platform_friends.h"
#include "platform_lobbies.h"
#include "lobby_installation.h"
#include <QCryptographicHash>
#include <QDir>
#include "platform_chat.h"
#include "play_time_store.h"

#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QSettings>
#include <QSysInfo>
#include <QScopeGuard>
#include <QSemaphore>
#include <QThreadPool>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <QUrlQuery>

using arachnel::core::DownloadCompletionOutbox;
using arachnel::core::JobEntry;
using arachnel::core::PlatformAccount;
using arachnel::core::PlatformChat;
using arachnel::core::PlatformFriends;
using arachnel::core::PlatformLobbies;
using arachnel::core::PlayTimeInterval;
using arachnel::core::PlayTimeStore;

namespace {

struct Response {
    QByteArray status;
    QByteArray body;
    QByteArray contentType = "application/json";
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
            socket->write("HTTP/1.1 " + result.status + "\r\nContent-Type: " + result.contentType + "\r\nConnection: close\r\nContent-Length: "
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
    void registersAndRetriesUnacknowledgedEvents();
    void publishesOnlyTheCurrentPresenceWhileSignedIn();
    void editsAppearanceAndClearsItOnSignOut();
    void uploadsAndDecodesProfileImagesOnLivePlatform();
    void refreshesFriendsAndClearsThemWhenTheAccountChanges();
    void synchronizesDirectMessagesAndRetriesWithTheSameId();
    void exchangesMessagesOnLivePlatform();
    void matchesOnlyVerifiedLobbyInstallations();
    void classifiesCatalogReleasesBySourceVersionModeAndPlatform();
    void clearsCatalogReleaseStatusWhenTheLobbyContextChanges();
    void clearsLobbyStateAndRenewsOwnedRoomsWithoutAnOpenDialog();
    void sharesAndRecoversLobbyOnLivePlatform();
    void managesDevicesOnLivePlatform();
    void confirmsEmailAndRecoversPassword();
    void preservesTheDestinationForIncompleteAccountExports();
    void exportsAndDeletesAccountOnLivePlatform();
    void disconnectsVerifiedProvidersAndClearsTheirPrivateState();
    void rejectsInsecureRemoteEndpoint();
    void resolvesCloudSaveConflictsAndRetriesWithoutDuplicatingVersions();
};

void PlatformAccountTest::registersAndRetriesUnacknowledgedEvents()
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
    job.transferCompletedAt = job.completedAt;
    QVERIFY(outbox.record(job));

    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QString origin = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    const QString profileId = QStringLiteral("a4e56fd2-3f12-49c5-b26e-a4d65099ce40");
    const QByteArray token = "cg_" + QByteArray(43, 'x');
    const QByteArray session = R"({"expiresIn":120,"profile":{"profileId":"a4e56fd2-3f12-49c5-b26e-a4d65099ce40","displayName":"Player","visibility":"public"},"accessToken":")" + token + "\"}";
    QByteArray registration;
    int revocations = 0;
    QList<QByteArray> batches;
    QList<QByteArray> playBatches;
    QString profileName = QStringLiteral("Player");
    QString profileVisibility = QStringLiteral("public");
    const auto canonical = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto otherProfile = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto before = QDateTime::currentMSecsSinceEpoch() - 3'000;
    PlayTimeStore playTime(directory.filePath(QStringLiteral("play-time.sqlite")), nullptr, QUrl(origin));
    const auto interval = PlayTimeInterval{QUuid::createUuid(), job.entryId, 0, before, 2'000, profileId};
    QVERIFY(playTime.record(interval));
    QVERIFY(playTime.record({QUuid::createUuid(), job.entryId, 0, before, 2'000, otherProfile}));
    playTime.bindGame(job.entryId, canonical);
    respond(server, [&](const QByteArray& line, const QByteArray& header, const QByteArray& body) -> Response {
        if (line.startsWith("POST /v1/auth/register ")) {
            registration = body;
            return {"201 Created", session};
        }
        if (line.startsWith("POST /v1/auth/login "))
            return {"200 OK", session};
        if (valueOfHeader(header, "authorization") == "Bearer " + token) {
            if (line.startsWith("POST /v1/download-completions ")) {
                batches.append(body);
                return {batches.size() == 1 ? "503 Service Unavailable" : "204 No Content", {}};
            }
            if (line.startsWith("POST /v1/me/play-time ")) {
                playBatches.append(body);
                return {playBatches.size() == 1 ? "503 Service Unavailable" : "204 No Content", {}};
            }
            if (line.startsWith("PATCH /v1/me/profile ")) {
                auto profile = QJsonDocument::fromJson(body).object();
                if (profile.contains("displayName")) profileName = profile.value("displayName").toString();
                if (profile.contains("visibility")) profileVisibility = profile.value("visibility").toString();
                profile.insert("profileId", profileId);
                profile.insert("displayName", profileName);
                profile.insert("visibility", profileVisibility);
                return {"200 OK", QJsonDocument(profile).toJson(QJsonDocument::Compact)};
            }
            if (line.startsWith("DELETE /v1/auth/session ") && valueOfHeader(header, "content-type").isEmpty()) {
                ++revocations;
                return {"204 No Content", {}};
            }
        }
        return {"404 Not Found", {}};
    });

    PlatformAccount account(QUrl(origin), &outbox);
    account.setPlayTimeStore(&playTime);
    QVERIFY(account.configured());
    QVERIFY(account.publicProfileUrl().isEmpty());
    account.registerAccount("player@example.test", "a-test-password", "Player");
    QCOMPARE(account.busy(), true);
    QTRY_VERIFY(account.signedIn());
    QCOMPARE(account.profileId(), profileId);
    QVERIFY(account.publicProfile());
    QCOMPARE(account.publicProfileUrl(), QUrl(origin + QStringLiteral("/u/") + profileId));
    account.setProfileVisibility(QStringLiteral("friends"));
    QTRY_COMPARE(account.profileVisibility(), QStringLiteral("friends"));
    account.setDisplayName(QStringLiteral("  New Nick  "));
    QTRY_COMPARE(account.displayName(), QStringLiteral("New Nick"));
    QCOMPARE(account.profileId(), profileId);
    QCOMPARE(account.profileVisibility(), QStringLiteral("friends"));
    account.setDisplayName(QStringLiteral("  "));
    QVERIFY(!account.error().isEmpty());
    QCOMPARE(account.displayName(), QStringLiteral("New Nick"));
    QVERIFY(!account.publicProfile());
    QCOMPARE(account.profileUrl(), QUrl(origin + QStringLiteral("/u/") + profileId));
    account.setPublicProfile(false);
    QTRY_COMPARE(account.profileVisibility(), QStringLiteral("private"));
    QVERIFY(account.profileUrl().isEmpty());
    QVERIFY(account.publicProfileUrl().isEmpty());
    QCOMPARE(QJsonDocument::fromJson(registration).object().value("displayName").toString(), QStringLiteral("Player"));
    QTRY_COMPARE(batches.size(), 1);
    QCOMPARE(outbox.pending(10).size(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(batches.size(), 2, 17500);
    QCOMPARE(batches[0], batches[1]);
    QTRY_VERIFY(outbox.pending(10).isEmpty());
    QTRY_COMPARE(playBatches.size(), 2);
    QCOMPARE(playBatches[0], playBatches[1]);
    const auto uploaded = QJsonDocument::fromJson(playBatches[0]).object().value("intervals").toArray();
    QCOMPARE(uploaded.size(), 1);
    QCOMPARE(uploaded.first().toObject().value("sessionId").toString(), interval.sessionId.toString(QUuid::WithoutBraces));
    QCOMPARE(uploaded.first().toObject().value("gameId").toString(), canonical);
    QTRY_VERIFY(playTime.pending(profileId).isEmpty());
    QCOMPARE(playTime.pending(otherProfile).size(), 1);
    QCOMPARE(playTime.milliseconds(job.entryId), 4'000);
    account.signOut();
    QVERIFY(!account.signedIn());
    QVERIFY(account.publicProfileUrl().isEmpty());
    QTRY_COMPARE(revocations, 1);
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    QCOMPARE(account.profileId(), profileId);
}

void PlatformAccountTest::editsAppearanceAndClearsItOnSignOut()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const auto profileId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QByteArray token = "cg_" + QByteArray(43, 'p');
    QJsonObject style{{"summary", ""}, {"theme", "midnight"}, {"favoriteGenres", QJsonArray{}},
                      {"showFriends", false}, {"avatar", QJsonValue::Null}, {"cover", QJsonValue::Null}};
    QList<QJsonObject> saves;
    respond(server, [&](const QByteArray& line, const QByteArray& header, const QByteArray& body) -> Response {
        if (line.startsWith("POST /v1/auth/login ")) {
            return {"200 OK", QJsonDocument(QJsonObject{{"accessToken", QString::fromLatin1(token)}, {"expiresIn", 120},
                {"profile", QJsonObject{{"profileId", profileId}, {"visibility", "public"}, {"displayName", "Player"}}}}).toJson()};
        }
        if (valueOfHeader(header, "authorization") != "Bearer " + token) return {"401 Unauthorized", {}};
        if (line.startsWith("GET /v1/me/profile-customization ")) return {"200 OK", QJsonDocument(style).toJson()};
        if (line.startsWith("PUT /v1/me/profile-customization ")) {
            saves.append(QJsonDocument::fromJson(body).object());
            style.insert("summary", saves.last().value("summary"));
            return {"200 OK", QJsonDocument(style).toJson()};
        }
        return {"204 No Content", {}};
    });
    PlatformAccount account(origin);
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    account.loadCustomization();
    QTRY_COMPARE(account.customization().value("theme").toString(), QStringLiteral("midnight"));
    QVariantMap draft{{"summary", "New summary"}, {"theme", "midnight"},
                      {"favoriteGenres", QVariantList{}}, {"showFriends", false}};
    account.saveCustomization(draft, QUrl(QStringLiteral("https://example.test/avatar.png")), {}, false, false);
    QVERIFY(!account.customizationError().isEmpty());
    QVERIFY(saves.isEmpty());
    QTemporaryDir directory;
    QFile image(directory.filePath(QStringLiteral("avatar.png")));
    QVERIFY(image.open(QIODevice::WriteOnly));
    const auto bytes = QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAAPoAAAD6AG1e1JrAAAADElEQVR4nGMwCasAAAHEAQNb/aiKAAAAAElFTkSuQmCC");
    QCOMPARE(image.write(bytes), bytes.size());
    image.close();
    QSignalSpy saved(&account, &PlatformAccount::customizationSaved);
    account.saveCustomization(draft, QUrl::fromLocalFile(image.fileName()), {}, false, true);
    QTRY_COMPARE(saved.count(), 1);
    QCOMPARE(saves.first().value("avatarUpload").toString().toLatin1(), bytes.toBase64());
    QVERIFY(saves.first().value("coverUpload").isNull());
    QCOMPARE(account.customization().value("summary").toString(), QStringLiteral("New summary"));
    QVERIFY(account.customizationError().isEmpty());
    account.loadCustomization();
    account.signOut();
    QTest::qWait(50);
    QVERIFY(account.customization().isEmpty());
    QVERIFY(!account.customizationBusy());
}

void PlatformAccountTest::uploadsAndDecodesProfileImagesOnLivePlatform()
{
    const QUrl origin(qEnvironmentVariable("TEST_PLATFORM_API_ORIGIN"));
    if (origin.isEmpty()) QSKIP("Set TEST_PLATFORM_API_ORIGIN for the profile image scenario");
    PlatformAccount account(origin);
    PlatformFriends profiles(&account);
    const auto email = QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral("@example.test");
    account.registerAccount(email, QStringLiteral("profile-test-password"), QStringLiteral("Profile image QA"));
    QTRY_VERIFY(account.signedIn());
    account.loadCustomization();
    QTRY_VERIFY(!account.customizationBusy());
    QVERIFY(account.customizationError().isEmpty());
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile image(directory.filePath(QStringLiteral("avatar.png")));
    QVERIFY(image.open(QIODevice::WriteOnly));
    const auto png = QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAAPoAAAD6AG1e1JrAAAADElEQVR4nGMwCasAAAHEAQNb/aiKAAAAAElFTkSuQmCC");
    QCOMPARE(image.write(png), png.size());
    image.close();
    QVariantMap draft{{"summary", "Qt to PostgreSQL appearance test"}, {"theme", "emerald"},
                      {"favoriteGenres", QVariantList{QStringLiteral("rpg"), QStringLiteral("strategy")}}, {"showFriends", true}};
    QSignalSpy saved(&account, &PlatformAccount::customizationSaved);
    const auto fileUrl = QUrl::fromLocalFile(image.fileName());
    account.saveCustomization(draft, fileUrl, fileUrl, false, false);
    QTRY_COMPARE_WITH_TIMEOUT(saved.count(), 1, 10000);
    QVERIFY(account.customizationError().isEmpty());
    for (const auto& key : {"avatar", "cover"}) {
        const auto uri = account.customization().value(QLatin1String(key)).toString().toLatin1();
        QVERIFY(uri.startsWith("data:image/jpeg;base64,"));
        const auto decoded = QImage::fromData(QByteArray::fromBase64(uri.mid(uri.indexOf(',') + 1)));
        QVERIFY2(!decoded.isNull(), "The server image must decode with the Qt formats shipped with the launcher");
        QCOMPARE(decoded.size(), QString::fromLatin1(key) == QLatin1String("avatar") ? QSize(256, 256) : QSize(1280, 320));
    }
    profiles.openProfile(account.profileId());
    QTRY_COMPARE(profiles.profile().value("customization").toMap().value("theme").toString(), QStringLiteral("emerald"));
    QCOMPARE(profiles.profile().value("customization").toMap().value("summary").toString(), draft.value("summary").toString());
    QCOMPARE(profiles.profile().value("social").toMap().value("friendCount").toInt(), 0);
    account.saveCustomization(draft, {}, {}, false, false);
    QTRY_COMPARE(saved.count(), 2);
    QVERIFY(!account.customization().value("avatar").isNull());
    account.saveCustomization(draft, {}, {}, true, true);
    QTRY_COMPARE(saved.count(), 3);
    QVERIFY(account.customization().value("avatar").isNull());
    QVERIFY(account.customization().value("cover").isNull());
    profiles.closeProfile();
    account.signOut();
    QVERIFY(account.customization().isEmpty());
}

void PlatformAccountTest::publishesOnlyTheCurrentPresenceWhileSignedIn()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const QByteArray token = "cg_" + QByteArray(43, 'p');
    const QByteArray session = R"({"expiresIn":120,"profile":{"profileId":"a4e56fd2-3f12-49c5-b26e-a4d65099ce40","visibility":"public"},"accessToken":")" + token + "\"}";
    QList<QJsonValue> presence;
    int revoked = 0;
    respond(server, [&](const QByteArray& line, const QByteArray& header, const QByteArray& body) -> Response {
        if (line.startsWith("POST /v1/auth/login "))
            return {"200 OK", session};
        if (valueOfHeader(header, "authorization") == "Bearer " + token) {
            if (line.startsWith("PUT /v1/me/launcher-presence ")) {
                presence.append(QJsonDocument::fromJson(body).object().value("gameId"));
                return {"204 No Content", {}};
            }
            if (line.startsWith("DELETE /v1/auth/session ")) {
                ++revoked;
                return {"204 No Content", {}};
            }
        }
        return {"404 Not Found", {}};
    });

    PlatformAccount account(origin);
    account.setPresenceGame(QStringLiteral("wrong catalog identity"));
    QVERIFY(presence.isEmpty());
    account.signIn("player@example.test", "a-test-password");
    QTRY_COMPARE(presence.size(), 1);
    QVERIFY(presence.first().isNull());

    const QString first = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString second = QUuid::createUuid().toString(QUuid::WithoutBraces);
    account.setPresenceGame(first);
    account.setPresenceGame(second);
    QTRY_COMPARE(presence.last().toString(), second);
    QCOMPARE(presence.first().isNull(), true);

    account.setPresenceGame({});
    QTRY_VERIFY(presence.last().isNull());
    const qsizetype publications = presence.size();
    account.signOut();
    QTRY_COMPARE(revoked, 1);
    account.setPresenceGame(first);
    QCOMPARE(presence.size(), publications);
}

void PlatformAccountTest::refreshesFriendsAndClearsThemWhenTheAccountChanges()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const auto firstId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto secondId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto peer = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto relationship = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QByteArray firstToken = "cg_" + QByteArray(43, 'f');
    const QByteArray secondToken = "cg_" + QByteArray(43, 's');
    const auto path = QByteArray("/v1/me/friends/") + peer.toLatin1() + " ";
    const QJsonObject profile{{"profileId", peer}, {"displayName", "Peer"}};
    QString relation;
    QList<QJsonObject> commands;
    int lookups = 0;
    QByteArray searchTarget;
    bool emptySearch = false;
    bool limitedSearch = false;
    bool hiddenProfile = false;
    int lists = 0;
    respond(server, [&](const QByteArray& line, const QByteArray& header, const QByteArray& body) -> Response {
        if (line.startsWith("POST /v1/auth/login ")) {
            const bool second = QJsonDocument::fromJson(body).object().value("email") == "other@example.test";
            const QJsonObject identity{{"profileId", second ? secondId : firstId}, {"visibility", "public"}};
            const QJsonObject session{{"expiresIn", 120}, {"profile", identity},
                                      {"accessToken", QString::fromLatin1(second ? secondToken : firstToken)}};
            return {"200 OK", QJsonDocument(session).toJson(QJsonDocument::Compact)};
        }

        const QByteArray auth = valueOfHeader(header, "authorization");
        if (auth != "Bearer " + firstToken && auth != "Bearer " + secondToken)
            return {"401 Unauthorized", {}};
        if (line.startsWith("GET /v1/me/friends ")) {
            ++lists;
            QJsonArray rows;
            if (auth == "Bearer " + firstToken && !relation.isEmpty()) {
                auto contact = profile;
                contact.insert("relation", relation);
                contact.insert("relationshipId", relationship);
                rows.append(contact);
            }
            return {"200 OK", QJsonDocument(QJsonObject{{"contacts", rows}}).toJson(QJsonDocument::Compact)};
        }
        if (line.startsWith("GET " + path)) {
            ++lookups;
            return {"200 OK", QJsonDocument(profile).toJson(QJsonDocument::Compact)};
        }
        if (line.startsWith("GET /v1/me/friends/search?")) {
            searchTarget = line.split(' ').at(1);
            if (limitedSearch)
                return {"429 Too Many Requests", {}};
            QJsonArray rows;
            if (!emptySearch) {
                rows.append(profile);
                rows.append(QJsonObject{{"profileId", secondId}, {"displayName", "Peer"}});
            }
            return {"200 OK", QJsonDocument(QJsonObject{{"profiles", rows}, {"truncated", !emptySearch}}).toJson(QJsonDocument::Compact)};
        }
        if (line.startsWith("GET /v1/profiles/" + peer.toLatin1() + " ")) {
            if (hiddenProfile)
                return {"404 Not Found", {}};
            auto details = profile;
            details.insert("playTimeMilliseconds", 3600000);
            return {"200 OK", QJsonDocument(details).toJson(QJsonDocument::Compact)};
        }
        if (line.startsWith("POST " + path) && auth == "Bearer " + firstToken) {
            const auto bodyObject = QJsonDocument::fromJson(body).object();
            commands.append(bodyObject);
            relation = bodyObject.value("action") == "request" ? QStringLiteral("outgoing") : QStringLiteral("friend");
            return {"204 No Content", {}};
        }
        return {"204 No Content", {}};
    });

    PlatformAccount account(origin);
    PlatformFriends friends(&account);
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(friends.loaded());
    QVERIFY(friends.contacts().isEmpty());

    friends.lookup(QStringLiteral("https://other.example.test/u/") + peer);
    QVERIFY(!friends.error().isEmpty());
    QCOMPARE(lookups, 0);
    friends.lookup(friends.profileUrl(peer).toString());
    QTRY_COMPARE(friends.found().value("profileId").toString(), peer);
    QCOMPARE(lookups, 1);
    QCOMPARE(friends.searchResults().size(), 1);
    friends.openProfile(peer);
    QTRY_COMPARE(friends.profile().value("profileId").toString(), peer);
    QCOMPARE(friends.profile().value("playTimeMilliseconds").toInt(), 3600000);
    hiddenProfile = true;
    friends.refreshProfile();
    QTRY_VERIFY(!friends.profileError().isEmpty());
    QVERIFY(friends.profile().isEmpty());
    hiddenProfile = false;
    friends.openProfile(peer);
    QTRY_COMPARE(friends.profile().value("profileId").toString(), peer);
    friends.closeProfile();
    QVERIFY(friends.profile().isEmpty());
    QVERIFY(friends.profileError().isEmpty());

    const auto nickname = QString::fromUtf8("Игрок+A&B%_\\");
    friends.lookup(nickname);
    QTRY_COMPARE(friends.searchResults().size(), 2);
    QCOMPARE(searchTarget, QByteArray("/v1/me/friends/search?q=") + QUrl::toPercentEncoding(nickname));
    QVERIFY(friends.found().isEmpty());
    QVERIFY(!friends.notice().isEmpty());
    emptySearch = true;
    friends.lookup(QStringLiteral("Nobody"));
    QTRY_VERIFY(!friends.busy());
    QVERIFY(friends.searchResults().isEmpty());
    QVERIFY(!friends.notice().isEmpty());
    limitedSearch = true;
    friends.lookup(QStringLiteral("Peer"));
    QTRY_VERIFY(!friends.error().isEmpty());
    limitedSearch = false;
    emptySearch = false;
    friends.lookup(QStringLiteral("Peer"));
    QTRY_COMPARE(friends.searchResults().size(), 2);

    friends.change(peer, QStringLiteral("request"));
    QTRY_COMPARE(friends.contacts().size(), 1);
    QCOMPARE(friends.contacts().first().toMap().value("relation").toString(), QStringLiteral("outgoing"));
    QVERIFY(friends.found().isEmpty());
    QVERIFY(friends.searchResults().isEmpty());

    relation = QStringLiteral("incoming");
    friends.refresh();
    QTRY_COMPARE(friends.contacts().first().toMap().value("relation").toString(), QStringLiteral("incoming"));
    friends.change(peer, QStringLiteral("accept"), relationship);
    QTRY_COMPARE(friends.contacts().first().toMap().value("relation").toString(), QStringLiteral("friend"));
    QCOMPARE(commands.size(), 2);
    QCOMPARE(commands.last().value("relationshipId").toString(), relationship);

    friends.lookup(QStringLiteral("Peer"));
    QTRY_COMPARE(friends.searchResults().size(), 2);
    friends.openProfile(peer);
    account.signOut();
    QTest::qWait(50);
    QVERIFY(friends.profile().isEmpty());
    QVERIFY(!friends.profileBusy());
    QVERIFY(friends.searchResults().isEmpty());
    QVERIFY(friends.contacts().isEmpty());
    QVERIFY(!friends.loaded());
    const int previousLists = lists;
    account.signIn("other@example.test", "a-test-password");
    QTRY_VERIFY(friends.loaded());
    QCOMPARE(lists, previousLists + 1);
    QVERIFY(friends.contacts().isEmpty());
}

void PlatformAccountTest::synchronizesDirectMessagesAndRetriesWithTheSameId()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const QByteArray owner = "a4e56fd2-3f12-49c5-b26e-a4d65099ce40";
    const QString peer = QStringLiteral("63013ee6-71ed-4368-91a6-42fb59eb35fb");
    const QByteArray token = "cg_" + QByteArray(43, 'x');
    const QByteArray session = R"({"expiresIn":120,"profile":{"profileId":")" + owner
        + R"(","displayName":"Player","visibility":"public"},"accessToken":")" + token + "\"}";
    const QByteArray path = "/v1/me/friends/" + peer.toLatin1() + "/messages";
    const auto message = [&](const QString& id, const QString& text) {
        return QJsonObject{{"id", id}, {"senderId", peer}, {"body", text}};
    };
    const auto page = [](const QJsonArray& rows, bool more, const QString& lastRead) {
        return Response{"200 OK", QJsonDocument(QJsonObject{
            {"messages", rows}, {"hasMore", more}, {"lastReadId", lastRead},
        }).toJson(QJsonDocument::Compact)};
    };
    QString lastRead = QStringLiteral("0");
    QList<QJsonObject> submissions;
    QJsonObject report;
    bool sessionAuthenticated = true;
    bool blocked = false;
    bool loseHistory = false;
    int id10Polls = 0;
    int id12Polls = 0;
    respond(server, [&](const QByteArray& line, const QByteArray& headers, const QByteArray& body) -> Response {
        if (line.startsWith("POST /v1/auth/login "))
            return {"200 OK", session};
        if (line.startsWith("POST /v1/me/chat-reports/10 ")) {
            sessionAuthenticated &= valueOfHeader(headers, "Authorization") == "Bearer " + token;
            report = QJsonDocument::fromJson(body).object();
            return {"204 No Content", {}};
        }
        if (!line.contains(path))
            return {"204 No Content", {}};

        sessionAuthenticated &= valueOfHeader(headers, "Authorization") == "Bearer " + token;
        if (blocked)
            return {"404 Not Found", "{}"};
        if (line.startsWith("GET " + path + ' '))
            return page({message("10", "Latest")}, true, lastRead);
        if (line.startsWith("GET " + path + "?before=10 "))
            return page({message("2", "Older")}, false, lastRead);
        if (line.startsWith("GET " + path + "?after=10 ")) {
            ++id10Polls;
            if (loseHistory)
                return {"503 Service Unavailable", "{}"};
            return page({message("12", "Missed")}, true, lastRead);
        }
        if (line.startsWith("GET " + path + "?after=12 ")) {
            ++id12Polls;
            return page({message("13", "Current")}, false, lastRead);
        }
        if (line.startsWith("PUT " + path + "/read ")) {
            lastRead = QJsonDocument::fromJson(body).object().value("through").toString();
            return {"204 No Content", {}};
        }
        if (line.startsWith("POST " + path + ' ')) {
            submissions.append(QJsonDocument::fromJson(body).object());
            return submissions.size() == 1 ? Response{"503 Service Unavailable", "{}"} : Response{"200 OK", "{}"};
        }
        return page({}, false, lastRead);
    });

    PlatformAccount account(origin);
    PlatformChat chat(&account);
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    chat.open(peer);
    QTRY_COMPARE(lastRead, QStringLiteral("10"));
    QTRY_VERIFY(!chat.busy());
    QVERIFY(chat.hasOlder());
    chat.loadOlder();
    QTRY_COMPARE(chat.messages().size(), 2);
    QCOMPARE(chat.messages().first().toMap().value("id").toString(), QStringLiteral("2"));
    QVERIFY(!chat.hasOlder());

    chat.reportMessage(QStringLiteral("10"), QStringLiteral("spam"));
    QTRY_VERIFY(!chat.reportStatus().isEmpty());
    QCOMPARE(report.value("reason").toString(), QStringLiteral("spam"));

    chat.send("  Hello  ");
    QTRY_VERIFY(!chat.error().isEmpty());
    QCOMPARE(chat.pendingText(), QStringLiteral("Hello"));
    QVERIFY(!QUuid(submissions.first().value("clientId").toString()).isNull());
    loseHistory = true;
    chat.retry();
    QTRY_VERIFY(!chat.busy());
    QCOMPARE(submissions.size(), 2);
    QCOMPARE(submissions.first(), submissions.last());
    QVERIFY(chat.pendingText().isEmpty());
    QCOMPARE(chat.messages().size(), 2);

    loseHistory = false;
    chat.refresh();
    QTRY_COMPARE(lastRead, QStringLiteral("13"));
    QTRY_VERIFY(!chat.busy());
    QCOMPARE(chat.messages().size(), 4);
    QCOMPARE(id10Polls, 2);
    QCOMPARE(id12Polls, 1);
    QVERIFY(sessionAuthenticated);

    blocked = true;
    chat.refresh();
    QTRY_VERIFY(!chat.ready());
    QVERIFY(chat.messages().isEmpty());
    QVERIFY(!chat.error().isEmpty());
    account.signOut();
    QVERIFY(chat.peer().isEmpty());
    QVERIFY(chat.pendingText().isEmpty());
}

void PlatformAccountTest::exchangesMessagesOnLivePlatform()
{
    const QUrl origin(qEnvironmentVariable("TEST_PLATFORM_API_ORIGIN"));
    if (origin.isEmpty())
        QSKIP("Set TEST_PLATFORM_API_ORIGIN for the live two-account scenario");

    PlatformAccount alice(origin);
    PlatformAccount bob(origin);
    PlatformFriends aliceFriends(&alice);
    PlatformFriends bobFriends(&bob);
    const auto email = []() {
        return QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral("@example.test");
    };
    const QString password = QStringLiteral("a-test-password");
    const auto aliceEmail = email();
    const auto bobEmail = email();
    alice.registerAccount(aliceEmail, password, QStringLiteral("Alice"));
    bob.registerAccount(bobEmail, password, QStringLiteral("Bob"));
    QTRY_VERIFY(alice.signedIn() && bob.signedIn());
    QTRY_VERIFY(aliceFriends.loaded() && bobFriends.loaded());
    QTRY_VERIFY(!aliceFriends.busy());

    aliceFriends.lookup(bob.profileId());
    QTRY_COMPARE(aliceFriends.found().value("displayName").toString(), QStringLiteral("Bob"));
    aliceFriends.lookup(QStringLiteral("bOb"));
    QTRY_VERIFY(!aliceFriends.busy());
    const auto searchResults = aliceFriends.searchResults();
    QVERIFY(std::any_of(searchResults.cbegin(), searchResults.cend(),
        [&](const QVariant& entry) { return entry.toMap().value("profileId").toString() == bob.profileId(); }));
    aliceFriends.change(bob.profileId(), QStringLiteral("request"));
    QTRY_VERIFY_WITH_TIMEOUT(!bobFriends.contacts().isEmpty() && !bobFriends.busy(), 3500);
    const auto contact = bobFriends.contacts().first().toMap();
    QCOMPARE(contact.value("relation").toString(), QStringLiteral("incoming"));
    bobFriends.change(alice.profileId(), QStringLiteral("accept"), contact.value("relationshipId").toString());
    const auto isFriend = [](const PlatformFriends& friends) {
        return !friends.contacts().isEmpty() && friends.contacts().first().toMap().value("relation").toString() == QLatin1String("friend");
    };
    QTRY_VERIFY_WITH_TIMEOUT(isFriend(aliceFriends) && isFriend(bobFriends), 3500);

    // Check HTTP profile reporting through the launcher before exercising the conversation.
    QTRY_VERIFY(!aliceFriends.busy());
    aliceFriends.reportProfile(bob.profileId(), QStringLiteral("other"));
    QTRY_VERIFY(!aliceFriends.notice().isEmpty());

    auto* aliceChat = qobject_cast<PlatformChat*>(aliceFriends.chat());
    auto* bobChat = qobject_cast<PlatformChat*>(bobFriends.chat());
    QVERIFY(aliceChat && bobChat);
    aliceFriends.openChat(bob.profileId());
    bobFriends.openChat(alice.profileId());
    QTRY_VERIFY(aliceChat->ready() && !aliceChat->busy() && bobChat->ready() && !bobChat->busy());
    aliceChat->send(QStringLiteral("Hello from Alice"));
    // The fallback HTTP polling interval is five seconds. This assertion requires a live notification.
    QTRY_COMPARE_WITH_TIMEOUT(bobChat->messages().size(), 1, 3500);
    QCOMPARE(bobChat->messages().first().toMap().value("body").toString(), QStringLiteral("Hello from Alice"));
    QTRY_VERIFY(!bobChat->busy() && !aliceChat->busy());
    QTRY_COMPARE(bobFriends.contacts().first().toMap().value("unreadMessages").toInt(), 0);

    bobChat->close();
    bob.signOut();
    aliceChat->send(QStringLiteral("Sent while Bob was offline"));
    QTRY_COMPARE(aliceChat->messages().size(), 2);

    PlatformAccount secondDevice(origin);
    PlatformFriends secondFriends(&secondDevice);
    secondDevice.signIn(bobEmail, password);
    QTRY_VERIFY(secondDevice.signedIn() && isFriend(secondFriends));
    QCOMPARE(secondFriends.contacts().first().toMap().value("unreadMessages").toInt(), 1);
    auto* secondChat = qobject_cast<PlatformChat*>(secondFriends.chat());
    QVERIFY(secondChat);
    secondFriends.openChat(alice.profileId());
    QTRY_COMPARE(secondChat->messages().size(), 2);
    QCOMPARE(secondChat->messages().last().toMap().value("body").toString(), QStringLiteral("Sent while Bob was offline"));
    QTRY_COMPARE(secondFriends.contacts().first().toMap().value("unreadMessages").toInt(), 0);
    QTRY_VERIFY(!secondChat->busy());
    secondChat->send(QStringLiteral("Reply from another device"));
    QTRY_COMPARE_WITH_TIMEOUT(aliceChat->messages().size(), 3, 3500);

    QTRY_VERIFY(!secondFriends.busy());
    secondFriends.change(alice.profileId(), QStringLiteral("block"));
    QTRY_VERIFY_WITH_TIMEOUT(!aliceChat->ready() && aliceChat->messages().isEmpty(), 3500);
    QTRY_VERIFY(!aliceFriends.busy());
    aliceFriends.change(secondDevice.profileId(), QStringLiteral("request"));
    QTRY_VERIFY(!aliceFriends.error().isEmpty());

    QTRY_VERIFY(!secondFriends.busy());
    secondFriends.change(alice.profileId(), QStringLiteral("unblock"));
    QTRY_VERIFY(secondFriends.contacts().isEmpty() && !secondFriends.busy());
    const QString aliceKey(64, u'a');
    const QString bobKey(64, u'b');
    QTRY_VERIFY(!aliceFriends.busy());
    aliceFriends.issueTransfer(aliceKey, bobKey);
    QTRY_COMPARE(aliceFriends.transferCode().size(), 24);
    secondFriends.redeemTransfer(bobKey, aliceKey, aliceFriends.transferCode());
    QTRY_VERIFY(isFriend(secondFriends) && isFriend(aliceFriends));
    aliceFriends.clearTransfer();
    QVERIFY(aliceFriends.transferCode().isEmpty());
}

void PlatformAccountTest::classifiesCatalogReleasesBySourceVersionModeAndPlatform()
{
    using arachnel::core::lobbyOfferStatus;
    const QVariantMap mapping{{"sourceId", "igruha"}, {"entryId", "igruha-fixture"}, {"version", "1.0"}};
    QVariantMap record{{"mode", "online_coop"}, {"platform", "linux"}, {"status", "manual"},
        {"installations", QVariantList{mapping}}};
    const auto status = [&](const QVariantList& records) {
        return lobbyOfferStatus(records, "online_coop", "igruha", "igruha-fixture", "1.0", "linux");
    };
    QCOMPARE(status({record}), QStringLiteral("manual"));
    QCOMPARE(lobbyOfferStatus({record}, "online_coop", "freetp", "igruha-fixture", "1.0", "linux"), QStringLiteral("pending"));
    QCOMPARE(lobbyOfferStatus({record}, "online_coop", "igruha", "another", "1.0", "linux"), QStringLiteral("pending"));
    QCOMPARE(lobbyOfferStatus({record}, "online_coop", "igruha", "igruha-fixture", "2.0", "linux"), QStringLiteral("pending"));
    QCOMPARE(lobbyOfferStatus({record}, "online_coop", "igruha", "igruha-fixture", "1.0", "windows"), QStringLiteral("pending"));
    QCOMPARE(lobbyOfferStatus({record}, "lan", "igruha", "igruha-fixture", "1.0", "linux"), QStringLiteral("pending"));
    record.insert("status", "incompatible");
    QCOMPARE(status({record}), QStringLiteral("incompatible"));
    auto pending = record;
    pending.insert("status", "pending");
    QCOMPARE(status({record, pending}), QStringLiteral("pending"));
    auto manual = record;
    manual.insert("status", "manual");
    QCOMPARE(status({record, pending, manual}), QStringLiteral("manual"));
    QCOMPARE(status({}), QStringLiteral("pending"));
    auto unknownMapping = mapping;
    unknownMapping.insert("version", "");
    manual.insert("installations", QVariantList{unknownMapping});
    QCOMPARE(lobbyOfferStatus({manual}, "online_coop", "igruha", "igruha-fixture", "", "linux"), QStringLiteral("pending"));

}

void PlatformAccountTest::clearsCatalogReleaseStatusWhenTheLobbyContextChanges()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto game = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto profile = QUuid::createUuid().toString(QUuid::WithoutBraces);
#if defined(Q_OS_WIN)
    const auto platform = QStringLiteral("windows");
#else
    const auto platform = QSysInfo::productType() == QLatin1String("steamos") ? QStringLiteral("steamdeck") : QStringLiteral("linux");
#endif
    const QJsonObject record{{"mode", "online_coop"}, {"platform", platform}, {"status", "manual"},
        {"installations", QJsonArray{QJsonObject{{"sourceId", "igruha"}, {"entryId", "igruha-fixture"}, {"version", "1.0"}}}}};
    respond(server, [&](const QByteArray& line, const QByteArray&, const QByteArray&) -> Response {
        if (line.startsWith("POST /v1/auth/login "))
            return {"200 OK", QJsonDocument(QJsonObject{{"expiresIn", 120}, {"accessToken", "cg_" + QString(43, u'x')},
                {"profile", QJsonObject{{"profileId", profile}}}}).toJson()};
        if (line.startsWith("GET /v1/catalog/references/"))
            return {"200 OK", QJsonDocument(QJsonObject{{"id", game}}).toJson()};
        if (line.startsWith("GET /v1/lobbies/modes?"))
            return {"200 OK", R"({"modes":["online_coop"]})"};
        if (line.startsWith("GET /v1/lobbies/compatibility?"))
            return {"200 OK", QJsonDocument(QJsonObject{{"entries", QJsonArray{record}}}).toJson()};
        return {"200 OK", R"({"lobbies":[],"invitations":[]})"};
    });
    PlatformAccount account(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
    PlatformLobbies lobbies(&account);
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    lobbies.setActive(true);
    lobbies.openForGame("igruha", "igruha-fixture", "Fixture", "1.0");
    QTRY_COMPARE(lobbies.offerConnections().size(), 1);
    QCOMPARE(lobbies.offerConnections().first().toMap().value("status").toString(), "manual");
    lobbies.openForGame("igruha", "igruha-fixture", "Fixture");
    QVERIFY(lobbies.offerConnections().isEmpty());
    QTRY_COMPARE(lobbies.offerConnections().size(), 1);
    QCOMPARE(lobbies.offerConnections().first().toMap().value("status").toString(), "pending");
    lobbies.openPersonal();
    QVERIFY(lobbies.offerConnections().isEmpty());
    account.signOut();
    QVERIFY(lobbies.offerConnections().isEmpty());
}

void PlatformAccountTest::matchesOnlyVerifiedLobbyInstallations()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile file(directory.filePath("game.bin"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("verified game");
    file.close();
    const auto hash = QString::fromLatin1(QCryptographicHash::hash("verified game", QCryptographicHash::Sha256).toHex());
    QVariantMap mapping{{"sourceId", "fixture"}, {"entryId", "game"}, {"version", "1.0"},
                        {"file", "game.bin"}, {"sha256", hash}};
    QVariantMap record{{"platform", "linux"}, {"runtime", "native"}, {"installations", QVariantList{mapping}}};
    QVariantMap game{{"id", "game"}, {"gameId", "canonical"}, {"sourceId", "fixture"},
                     {"version", "1.0"}, {"installPath", directory.path()}};
    auto status = [&]() {
        const auto rows = arachnel::core::matchLobbyInstallations("canonical", {record}, {game}, "linux");
        return rows.first().toMap().value("localInstallations").toList().value(0).toMap().value("status").toString();
    };
    QCOMPARE(status(), "matched");
    mapping.insert("version", "");
    record.insert("installations", QVariantList{mapping});
    QCOMPARE(status(), "version");
    game.insert("version", "");
    QCOMPARE(status(), "matched");
    mapping.insert("version", "1.0");
    record.insert("installations", QVariantList{mapping});
    game.insert("version", "1.0");
    QVariantMap selected{{"edition", "Standard"}, {"store", "steam"}, {"build", "1.0"},
                         {"platform", "linux"}, {"runtime", "native"}, {"mode", "online_coop"}};
    QVERIFY(arachnel::core::lobbySetupCompatible(selected, selected));
    auto peer = selected;
    peer.insert("platform", "windows");
    QVERIFY(!arachnel::core::lobbySetupCompatible(peer, selected));
    peer.insert("crossplayGroup", "tested-group");
    selected.insert("crossplayGroup", "tested-group");
    QVERIFY(arachnel::core::lobbySetupCompatible(peer, selected));
    peer.insert("mode", "lan");
    QVERIFY(!arachnel::core::lobbySetupCompatible(peer, selected));
    const QString invitation = "steam://joinlobby/730/109775241012345678/76561198012345678";
    QVERIFY(!arachnel::core::steamLobbyJoinUrl(invitation, "730").isEmpty());
    QVERIFY(arachnel::core::steamLobbyJoinUrl(invitation, "440").isEmpty());
    QVERIFY(arachnel::core::steamLobbyJoinUrl(invitation + "\n", "730").isEmpty());
    QVERIFY(arachnel::core::steamLobbyJoinUrl(invitation + "?run=evil", "730").isEmpty());
    QVERIFY(arachnel::core::steamLobbyJoinUrl("steam://joinlobby/730/18446744073709551616/1", "730").isEmpty());
    game.insert("gameId", "other");
    QVERIFY(status().isEmpty());
    game.insert("gameId", "");
    QCOMPARE(status(), "matched");
    game.insert("version", "2.0");
    QCOMPARE(status(), "version");
    game.insert("version", "1.0");
    record.insert("runtime", "Proton 9");
    QCOMPARE(status(), "runtime");
    record.insert("runtime", "native");
    record.insert("platform", "windows");
    QCOMPARE(status(), "platform");
    record.insert("platform", "linux");
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("modified game");
    file.close();
    QCOMPARE(status(), "fingerprint");
    mapping.insert("file", "../escape");
    record.insert("installations", QVariantList{mapping});
    QCOMPARE(status(), "fingerprint");
    mapping.insert("file", "missing.bin");
    record.insert("installations", QVariantList{mapping});
    QCOMPARE(status(), "missing");
    mapping.insert("entryId", "different");
    record.insert("installations", QVariantList{mapping});
    QVERIFY(status().isEmpty());
    const auto steamRoot = directory.filePath("steamapps/common/Test");
    QVERIFY(QDir().mkpath(steamRoot));
    QVERIFY(QFile::copy(file.fileName(), QDir(steamRoot).filePath("game.bin")));
    QFile manifest(directory.filePath("steamapps/appmanifest_730.acf"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    manifest.write("\"AppState\" { \"appid\" \"730\" \"buildid\" \"1234\" }");
    manifest.close();
    mapping = {{"sourceId", "steam-import"}, {"entryId", "steam-import-730"}, {"version", "1234"},
               {"file", "game.bin"}, {"sha256", QString::fromLatin1(QCryptographicHash::hash("modified game", QCryptographicHash::Sha256).toHex())}};
    game = {{"id", "steam-import-730"}, {"sourceId", "steam-import"}, {"installPath", steamRoot}};
    record.insert("installations", QVariantList{mapping});
    record.insert("runtime", "steam");
    QCOMPARE(status(), "matched");
    QVERIFY(manifest.remove());
    mapping.insert("version", "");
    record.insert("installations", QVariantList{mapping});
    QCOMPARE(status(), "version");
}

void PlatformAccountTest::clearsLobbyStateAndRenewsOwnedRoomsWithoutAnOpenDialog()
{
    auto* globalPool = QThreadPool::globalInstance();
    const auto previousThreadLimit = globalPool->maxThreadCount();
    QSemaphore started, unblock;
    auto restorePool = qScopeGuard([&]() {
        unblock.release();
        globalPool->waitForDone();
        globalPool->setMaxThreadCount(previousThreadLimit);
    });
    globalPool->setMaxThreadCount(1);
    globalPool->start([&]() { started.release(); unblock.acquire(); });
    QVERIFY(started.tryAcquire(1, 5000));
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto origin = QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const QByteArray id = "2b368c00-5153-4f71-8a21-c8a59029ca30";
    const QByteArray owner = "a4e56fd2-3f12-49c5-b26e-a4d65099ce40";
    const QByteArray token = "cg_" + QByteArray(43, 'x');
    QTemporaryDir directory;
    QFile gameFile(directory.filePath("game.bin"));
    QVERIFY(gameFile.open(QIODevice::WriteOnly));
    gameFile.write("game");
    gameFile.close();
    const auto hash = QString::fromLatin1(QCryptographicHash::hash("game", QCryptographicHash::Sha256).toHex());
#if defined(Q_OS_WIN)
    const QString platform = "windows";
#else
    const QString platform = QSysInfo::productType() == "steamos" ? "steamdeck" : "linux";
#endif
    const QVariantMap mapping{{"sourceId", "fixture"}, {"entryId", "installed"}, {"version", "1.0"},
                              {"file", "game.bin"}, {"sha256", hash}};
    QVariantMap record{{"edition", "Standard"}, {"store", "standalone"}, {"build", "1.0"}, {"status", "manual"}, {"instructions", "Join through the game menu."},
        {"mode", "online_coop"}, {"platform", platform}, {"runtime", "native"}, {"installations", QVariantList{mapping}}};
    QString steamInvitation;
    bool authenticated = false;
    int renewed = 0;
    bool publishVerifiedSetup = true;
    const QJsonObject declaration{{"mode", "online_coop"}, {"edition", "Standard"}, {"store", "steam"},
        {"platform", platform}, {"publisher", "Fixture publisher"}, {"crossplay", "Steam and Epic"},
        {"evidenceUrl", "https://example.test/publisher/features"}, {"recordedAt", "2026-01-01T00:00:00Z"}};
    respond(server, [&](const QByteArray& line, const QByteArray& headers, const QByteArray&) -> Response {
        if (line.startsWith("POST /v1/auth/login ")) {
            return {"200 OK", "{\"expiresIn\":120,\"profile\":{\"profileId\":\"" + owner
                + "\",\"displayName\":\"Host\",\"visibility\":\"public\"},\"accessToken\":\"" + token + "\"}"};
        }
        if (line.startsWith("GET /v1/me/lobbies ")) {
            authenticated = valueOfHeader(headers, "authorization") == "Bearer " + token;
            return {"200 OK", "{\"lobbies\":[{\"id\":\"" + id + "\",\"owned\":true}]}"};
        }
        if (line.startsWith("GET /v1/me/lobby-invitations "))
            return {"200 OK", "{\"invitations\":[{\"id\":\"1f607fc0-ac02-4ee3-a81f-50bb5b922a74\"}]}"};
        if (line.startsWith("GET /v1/lobbies/" + id + " "))
            return {"200 OK", QJsonDocument(QJsonObject{{"id", QString::fromLatin1(id)},
                {"gameId", QString::fromLatin1(id)}, {"mode", "online_coop"}, {"setup", QJsonObject::fromVariantMap(record)}, {"steamInvitation", steamInvitation},
                {"members", QJsonArray{QJsonObject{{"profileId", QString::fromLatin1(owner)}}}}}).toJson()};
        if (line.startsWith("GET /v1/lobbies/compatibility?gameId=" + id + " "))
            return {"200 OK", QJsonDocument(QJsonObject{{"entries", publishVerifiedSetup ? QJsonArray{QJsonObject::fromVariantMap(record)} : QJsonArray{}}, {"declarations", QJsonArray{declaration}}}).toJson()};
        if (line.startsWith("PUT /v1/lobbies/" + id + "/heartbeat ")) {
            ++renewed;
            return {"200 OK", "{\"expiresAt\":\"2026-01-02T03:04:05Z\"}"};
        }
        return {"204 No Content", {}};
    });

    PlatformAccount account(origin);
    PlatformLobbies lobbies(&account);
    QVariantMap installed{{"id", "installed"}, {"gameId", QString::fromLatin1(id)},
        {"sourceId", "fixture"}, {"version", "1.0"}, {"installPath", directory.path()}};
    lobbies.setInstalledGamesProvider([&]() { return QVariantList{installed}; });
    QSignalSpy launched(&lobbies, &PlatformLobbies::launchRequested);
    account.signIn("host@example.test", "a-test-password");
    QTRY_COMPARE(renewed, 1);
    QTRY_COMPARE(lobbies.invitations().size(), 1);
    QVERIFY(authenticated);
    QCOMPARE(lobbies.myRooms().first().toMap().value("id").toByteArray(), id);
    QVERIFY(lobbies.room().isEmpty());
    lobbies.showRoom(QString::fromLatin1(id));
    QTRY_VERIFY(lobbies.compatibilityLoaded());
    QCOMPARE(lobbies.declarations().size(), 1);
    QCOMPARE(lobbies.declarations().first().toMap().value("publisher").toString(), "Fixture publisher");
    QCOMPARE(lobbies.compatibility().first().toMap().value("instructions").toString(), "Join through the game menu.");
    QTRY_VERIFY(!lobbies.checkingInstallations());
    lobbies.launchInstallation(0, "installed");
    QTRY_COMPARE(launched.size(), 1);
    QCOMPARE(launched.first().first().toString(), "installed");
    QVERIFY(gameFile.open(QIODevice::WriteOnly));
    gameFile.write("changed");
    gameFile.close();
    lobbies.launchInstallation(0, "installed");
    QTRY_VERIFY(!lobbies.checkingInstallations());
    QCOMPARE(launched.size(), 1);
    QVERIFY(!lobbies.error().isEmpty());
    const auto steamRoot = directory.filePath("steamapps/common/Test");
    QVERIFY(QDir().mkpath(steamRoot));
    QVERIFY(QFile::copy(gameFile.fileName(), QDir(steamRoot).filePath("game.bin")));
    QFile manifest(directory.filePath("steamapps/appmanifest_730.acf"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    manifest.write("\"AppState\" { \"appid\" \"730\" \"buildid\" \"1234\" }");
    manifest.close();
    installed = {{"id", "steam-import-730"}, {"sourceId", "steam-import"}, {"installPath", steamRoot}};
    record.insert("adapter", "steam_lobby");
    record.insert("steamAppId", "730");
    record.insert("store", "steam");
    record.insert("runtime", "steam");
    record.insert("installations", QVariantList{QVariantMap{{"sourceId", "steam-import"},
        {"entryId", "steam-import-730"}, {"version", "1234"}, {"file", "game.bin"},
        {"sha256", QString::fromLatin1(QCryptographicHash::hash("changed", QCryptographicHash::Sha256).toHex())}}});
    steamInvitation = "steam://joinlobby/730/109775241012345678/76561198012345678";
    QSignalSpy steamJoined(&lobbies, &PlatformLobbies::steamJoinRequested);
    lobbies.showRoom(QString::fromLatin1(id));
    QTRY_VERIFY(lobbies.compatibilityLoaded() && !lobbies.checkingInstallations());
    lobbies.launchInstallation(0, "steam-import-730");
    QTRY_COMPARE(steamJoined.size(), 1);
    QCOMPARE(steamJoined.first().last().toUrl().toString(), steamInvitation);
    QCOMPARE(launched.size(), 1);
    steamInvitation.replace("/730/", "/440/");
    QTRY_VERIFY(!lobbies.busy());
    lobbies.launchInstallation(0, "steam-import-730");
    QTRY_VERIFY(!lobbies.checkingInstallations() && !lobbies.busy());
    QCOMPARE(steamJoined.size(), 1);
    QVERIFY(!lobbies.error().isEmpty());
    record.insert("status", "pending");
    lobbies.launchInstallation(0, "steam-import-730");
    QTRY_VERIFY(!lobbies.checkingInstallations() && !lobbies.busy());
    QCOMPARE(lobbies.compatibility().first().toMap().value("status").toString(), "pending");
    QCOMPARE(steamJoined.size(), 1);
    publishVerifiedSetup = false;
    lobbies.showRoom(QString::fromLatin1(id));
    QTRY_VERIFY(lobbies.compatibilityLoaded() && !lobbies.checkingInstallations());
    QVERIFY(lobbies.compatibility().isEmpty());
    QCOMPARE(lobbies.declarations().size(), 1);
    lobbies.launchInstallation(0, "steam-import-730");
    QCOMPARE(launched.size(), 1);
    QCOMPARE(steamJoined.size(), 1);
    account.signOut();
    QVERIFY(lobbies.myRooms().isEmpty() && lobbies.room().isEmpty() && lobbies.invite().isEmpty()
            && lobbies.invitations().isEmpty());
    QVERIFY(lobbies.compatibility().isEmpty() && !lobbies.compatibilityLoaded());
    QVERIFY(lobbies.declarations().isEmpty());
}

void PlatformAccountTest::sharesAndRecoversLobbyOnLivePlatform()
{
    const QUrl origin(qEnvironmentVariable("TEST_PLATFORM_API_ORIGIN"));
    if (origin.isEmpty())
        QSKIP("Set TEST_PLATFORM_API_ORIGIN for the live two-account scenario");

    PlatformAccount alice(origin);
    PlatformAccount bob(origin);
    PlatformLobbies aliceLobbies(&alice);
    PlatformLobbies bobLobbies(&bob);
    PlatformFriends aliceFriends(&alice);
    PlatformFriends bobFriends(&bob);
    connect(&bobFriends, &PlatformFriends::lobbyInvitationsChanged, &bobLobbies, &PlatformLobbies::refreshInvitations);
    connect(&aliceFriends, &PlatformFriends::lobbiesChanged, &aliceLobbies, &PlatformLobbies::refresh);
    connect(&bobFriends, &PlatformFriends::lobbiesChanged, &bobLobbies, &PlatformLobbies::refresh);
    const auto email = []() {
        return QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral("@example.test");
    };
    const QString password = QStringLiteral("a-test-password");
    const auto aliceEmail = email();
    const auto bobEmail = email();
    alice.registerAccount(aliceEmail, password, QStringLiteral("Alice"));
    bob.registerAccount(bobEmail, password, QStringLiteral("Bob"));
    QTRY_VERIFY(alice.signedIn() && bob.signedIn());

    QTRY_VERIFY(aliceFriends.loaded() && !aliceFriends.busy() && bobFriends.loaded() && !bobFriends.busy());
    aliceFriends.change(bob.profileId(), QStringLiteral("request"));
    QTRY_VERIFY(!bobFriends.contacts().isEmpty() && !bobFriends.busy());
    const auto relationship = bobFriends.contacts().first().toMap().value("relationshipId").toString();
    bobFriends.change(alice.profileId(), QStringLiteral("accept"), relationship);
    QTRY_VERIFY(!aliceFriends.contacts().isEmpty()
                && aliceFriends.contacts().first().toMap().value("relation").toString() == QLatin1String("friend"));

    aliceLobbies.setActive(true);
    aliceLobbies.openForGame("test", "lobby fixture #1", "Lobby fixture");
    QTRY_VERIFY(aliceLobbies.modes().contains("online_coop") && !aliceLobbies.busy());
    aliceLobbies.createRoom("online_coop", true, 3);
    QTRY_VERIFY(!aliceLobbies.room().isEmpty() && !aliceLobbies.busy());
    const auto id = aliceLobbies.room().value("id").toString();
    const auto expiry = aliceLobbies.room().value("expiresAt").toString();
    QCOMPARE(aliceLobbies.room().value("gameTitle").toString(), "Lobby fixture");
    QCOMPARE(aliceLobbies.room().value("ownerId").toString(), alice.profileId());
    QCOMPARE(aliceLobbies.room().value("capacity").toInt(), 3);

    aliceLobbies.issueInvitation();
    QTRY_VERIFY(!aliceLobbies.invite().isEmpty() && !aliceLobbies.busy());
    const auto invitation = aliceLobbies.invite();
    QVERIFY(invitation.startsWith(id + u' '));

    bobLobbies.setActive(true);
    bobLobbies.openForGame("steam-import", "steam-import-1234555555", "Lobby fixture");
    QTRY_VERIFY(bobLobbies.modes().contains("online_coop") && !bobLobbies.busy());
    QVERIFY(bobLobbies.myRooms().isEmpty());
    bobLobbies.joinInvitation(QStringLiteral("not an invitation"));
    QVERIFY(!bobLobbies.error().isEmpty());
    bobLobbies.setActive(false);
    QSignalSpy invited(&bobLobbies, &PlatformLobbies::invitationReceived);
    aliceLobbies.inviteFriend(bob.profileId());
    QTRY_COMPARE_WITH_TIMEOUT(bobLobbies.invitations().size(), 1, 3500);
    QCOMPARE(invited.size(), 1);
    const auto delivered = bobLobbies.invitations().first().toMap();
    QCOMPARE(delivered.value("lobbyId").toString(), id);
    QCOMPARE(delivered.value("senderName").toString(), "Alice");
    QTRY_COMPARE(aliceLobbies.notice(), QStringLiteral("Lobby invitation sent."));
    bobLobbies.setActive(true);
    QTRY_VERIFY(!bobLobbies.busy());
    bobLobbies.respondToInvitation(delivered.value("id").toString(), true);
    QTRY_COMPARE(bobLobbies.room().value("id").toString(), id);
    QTRY_VERIFY(bobLobbies.invitations().isEmpty());
    QTRY_VERIFY(!bobLobbies.busy());
    bobLobbies.setReady(true);
    const auto isReady = [&](const PlatformLobbies& lobbies) {
        for (const auto& member : lobbies.room().value("members").toList()) {
            const auto view = member.toMap();
            if (view.value("profileId").toString() == bob.profileId())
                return view.value("ready").toBool();
        }
        return false;
    };
    QTRY_VERIFY(isReady(bobLobbies) && !bobLobbies.busy());
    QTRY_VERIFY_WITH_TIMEOUT(isReady(aliceLobbies) && !aliceLobbies.busy(), 3500);
    QSignalSpy sent(&bobLobbies, &PlatformLobbies::messageSent);
    bobLobbies.sendMessage(QStringLiteral("Hello <b>Alice</b>!"));
    QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, 3500);
    QTRY_COMPARE_WITH_TIMEOUT(aliceLobbies.room().value("messages").toList().size(), 1, 3500);
    const auto message = aliceLobbies.room().value("messages").toList().first().toMap();
    QCOMPARE(message.value("body").toString(), "Hello <b>Alice</b>!");
    QCOMPARE(message.value("senderId").toString(), bob.profileId());

    aliceLobbies.setActive(false);
    QVERIFY(aliceLobbies.invite().isEmpty());
    alice.signOut();
    QVERIFY(aliceLobbies.room().isEmpty() && aliceLobbies.myRooms().isEmpty());
    alice.signIn(aliceEmail, password);
    QTRY_VERIFY(alice.signedIn() && !aliceLobbies.myRooms().isEmpty());
    QCOMPARE(aliceLobbies.myRooms().first().toMap().value("id").toString(), id);
    aliceLobbies.openPersonal();
    aliceLobbies.setActive(true);
    QTRY_VERIFY(!aliceLobbies.busy());
    aliceLobbies.showRoom(id);
    QTRY_COMPARE(aliceLobbies.room().value("id").toString(), id);
    QTRY_VERIFY_WITH_TIMEOUT(aliceLobbies.room().value("expiresAt").toString() > expiry, 8000);
    QTRY_VERIFY(!aliceLobbies.busy());

    aliceLobbies.leaveRoom();
    QTRY_VERIFY(aliceLobbies.room().isEmpty() && aliceLobbies.myRooms().isEmpty() && !aliceLobbies.busy());
    QTRY_VERIFY(!bobLobbies.busy());
    QTRY_VERIFY_WITH_TIMEOUT(bobLobbies.room().isEmpty() && bobLobbies.myRooms().isEmpty(), 3500);
}

void PlatformAccountTest::managesDevicesOnLivePlatform()
{
    const QUrl origin(qEnvironmentVariable("TEST_PLATFORM_API_ORIGIN"));
    if (origin.isEmpty())
        QSKIP("Set TEST_PLATFORM_API_ORIGIN for the live device scenario");
    PlatformAccount owner(origin);
    PlatformAccount peer(origin);
    const auto email = QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral("@example.test");
    const auto password = QStringLiteral("a-test-password");
    owner.registerAccount(email, password, QStringLiteral("Devices"));
    QTRY_VERIFY(owner.signedIn());
    peer.signIn(email, password);
    QTRY_VERIFY(peer.signedIn());
    owner.refreshDevices();
    QTRY_COMPARE(owner.devices().size(), 2);
    QTRY_VERIFY(!owner.devicesBusy());
    QCOMPARE(owner.devicesError(), QString());
    QString peerId;
    QString ownId;
    for (const auto& device : owner.devices()) {
        const auto entry = device.toMap();
        QVERIFY(!entry.value("deviceName").toString().isEmpty());
        if (entry.value("current").toBool()) ownId = entry.value("id").toString();
        else peerId = entry.value("id").toString();
    }
    QVERIFY(!peerId.isEmpty() && !ownId.isEmpty());
    owner.revokeDevice(peerId);
    QTRY_COMPARE(owner.devices().size(), 1);
    QTRY_VERIFY(!owner.devicesBusy());
    peer.refreshDevices();
    QTRY_VERIFY(!peer.signedIn());
    QVERIFY(peer.devices().isEmpty());
    peer.signIn(email, password);
    QTRY_VERIFY(peer.signedIn());
    owner.revokeOtherDevices();
    QTRY_VERIFY(!owner.devicesBusy());
    peer.refreshDevices();
    QTRY_VERIFY(!peer.signedIn());
    QVERIFY(owner.signedIn());
    owner.revokeDevice(ownId);
    QTRY_VERIFY(!owner.signedIn());
    QVERIFY(owner.devices().isEmpty() && owner.devicesError().isEmpty());
}

void PlatformAccountTest::confirmsEmailAndRecoversPassword()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl origin(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const auto profile = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto token = QStringLiteral("cg_") + QString(43, u'x');
    const auto verificationCode = QStringLiteral("ce_") + QString(43, u'v');
    const auto recoveryCode = QStringLiteral("ce_") + QString(43, u'r');
    bool verified = false;
    bool passwordChanged = false;
    int requested = 0;
    bool recoveryWasAnonymous = false;
    const auto session = [&]() {
        return QJsonDocument(QJsonObject{{"accessToken", token}, {"expiresIn", 120}, {"emailVerified", verified},
            {"profile", QJsonObject{{"profileId", profile}, {"displayName", "Player"}, {"visibility", "public"}}}}).toJson();
    };
    respond(server, [&](const QByteArray& line, const QByteArray& headers, const QByteArray& body) -> Response {
        const auto input = QJsonDocument::fromJson(body).object();
        if (line.startsWith("POST /v1/auth/login ")) {
            if (passwordChanged && input.value("password").toString() != QLatin1String("a-new-test-password"))
                return {"401 Unauthorized", R"({"status":"invalid_credentials"})"};
            return {"200 OK", session()};
        }
        if (line.startsWith("GET /v1/auth/email "))
            return {"200 OK", QJsonDocument(QJsonObject{{"emailVerified", verified}, {"deliveryConfigured", true}}).toJson()};
        if (line.startsWith("POST /v1/auth/email/request ")) {
            ++requested;
            return {"202 Accepted", R"({"status":"email_requested"})"};
        }
        if (line.startsWith("POST /v1/auth/email/confirm ")) {
            if (input.value("code").toString() != verificationCode)
                return {"400 Bad Request", R"({"status":"invalid_code"})"};
            verified = true;
            return {"204 No Content", {}};
        }
        if (line.startsWith("POST /v1/auth/password-reset/request ")) {
            recoveryWasAnonymous = valueOfHeader(headers, "authorization").isEmpty();
            ++requested;
            return {"202 Accepted", R"({"status":"email_requested"})"};
        }
        if (line.startsWith("POST /v1/auth/password-reset ")) {
            if (input.value("code").toString() != recoveryCode)
                return {"400 Bad Request", R"({"status":"invalid_code"})"};
            passwordChanged = true;
            return {"204 No Content", {}};
        }
        return {"204 No Content", {}};
    });
    PlatformAccount account(origin);
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    QVERIFY(!account.emailVerified());
    account.requestEmailVerification();
    QTRY_VERIFY(!account.securityBusy());
    QCOMPARE(requested, 1);
    QVERIFY(!account.securityNotice().isEmpty());
    account.confirmEmail("invalid");
    QTRY_VERIFY(!account.securityBusy());
    QVERIFY(!account.securityError().isEmpty() && !account.emailVerified());
    account.confirmEmail(verificationCode);
    QTRY_VERIFY(account.emailVerified() && !account.securityBusy());
    QVERIFY(account.securityError().isEmpty());
    account.refreshEmailStatus();
    QTRY_VERIFY(!account.securityBusy());
    QVERIFY(account.emailVerified());
    account.signOut();
    QVERIFY(!account.emailVerified() && account.securityNotice().isEmpty());
    account.requestPasswordReset("player@example.test");
    QTRY_VERIFY(!account.securityBusy());
    QCOMPARE(requested, 2);
    QVERIFY(recoveryWasAnonymous);
    account.resetPassword("invalid", "a-new-test-password");
    QTRY_VERIFY(!account.securityBusy());
    QVERIFY(!account.securityError().isEmpty());
    account.resetPassword(recoveryCode, "a-new-test-password");
    QTRY_VERIFY(!account.securityBusy());
    QVERIFY(passwordChanged && account.securityError().isEmpty());
    QVERIFY(account.securityNotice().contains("Password changed"));
    account.signIn("player@example.test", "a-new-test-password");
    QTRY_VERIFY(account.signedIn());
    QVERIFY(account.emailVerified() && account.securityNotice().isEmpty());
}

void PlatformAccountTest::preservesTheDestinationForIncompleteAccountExports()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("account.jsonl"));
    { QFile previous(path); QVERIFY(previous.open(QIODevice::WriteOnly)); previous.write("previous export"); }
    const auto original = [&]() { QFile file(path); if (!file.open(QIODevice::ReadOnly)) return QByteArray(); return file.readAll(); };
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto profile = QUuid::createUuid().toString(QUuid::WithoutBraces);
    respond(server, [&](const QByteArray& line, const QByteArray&, const QByteArray&) -> Response {
        if (line.startsWith("POST /v1/auth/login "))
            return {"200 OK", QJsonDocument(QJsonObject{{"accessToken", "cg_" + QString(43, u'x')}, {"expiresIn", 120},
                {"profile", QJsonObject{{"profileId", profile}, {"visibility", "public"}}}}).toJson()};
        if (line.startsWith("GET /v1/me/export "))
            return {"200 OK", R"({"kind":"header","format":"corpagames-account","version":1,"profileId":")" + profile.toUtf8()
                + R"("}
{"kind":"profile","data":{}}
)", "application/x-ndjson"};
        return {"204 No Content", {}};
    });
    PlatformAccount account(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    account.exportAccount(QUrl::fromLocalFile(path));
    QTRY_VERIFY(!account.securityBusy());
    QVERIFY(!account.securityError().isEmpty());
    QCOMPARE(original(), QByteArray("previous export"));
    account.exportAccount(QUrl::fromLocalFile(path));
    account.signOut();
    QTRY_VERIFY(!account.securityBusy() && !account.signedIn());
    QCOMPARE(original(), QByteArray("previous export"));
}

void PlatformAccountTest::exportsAndDeletesAccountOnLivePlatform()
{
    const QUrl origin(qEnvironmentVariable("TEST_PLATFORM_API_ORIGIN"));
    if (origin.isEmpty())
        QSKIP("Set TEST_PLATFORM_API_ORIGIN for the live account data scenario");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("account.jsonl"));
    PlatformAccount account(origin);
    const auto email = QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral("@example.test");
    const auto password = QStringLiteral("a-test-password");
    account.registerAccount(email, password, QStringLiteral("Data export"));
    QTRY_VERIFY(account.signedIn());
    const auto profile = account.profileId();
    account.exportAccount(QUrl::fromLocalFile(path));
    QTRY_VERIFY(!account.securityBusy());
    QCOMPARE(account.securityError(), QString());
    QCOMPARE(account.securityNotice(), QStringLiteral("Account export saved."));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto rows = file.readAll().trimmed().split('\n');
    QVERIFY(rows.size() >= 3);
    QCOMPARE(QJsonDocument::fromJson(rows.first()).object().value("profileId").toString(), profile);
    QCOMPARE(QJsonDocument::fromJson(rows.last()).object().value("kind").toString(), "end");
    account.deleteAccount(QUuid::createUuid().toString(QUuid::WithoutBraces), password);
    QVERIFY(account.signedIn() && !account.securityError().isEmpty());
    account.deleteAccount(profile, QStringLiteral("a-wrong-password"));
    QTRY_VERIFY(!account.securityBusy());
    QVERIFY(account.signedIn() && !account.securityError().isEmpty());
    account.deleteAccount(profile, password);
    QTRY_VERIFY(!account.signedIn() && !account.securityBusy());
    QVERIFY(account.securityNotice().contains("Account deleted"));
    QVERIFY(file.exists());
    account.signIn(email, password);
    QTRY_VERIFY(!account.busy());
    QVERIFY(!account.signedIn());
}

void PlatformAccountTest::disconnectsVerifiedProvidersAndClearsTheirPrivateState()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto profile = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto subject = QStringLiteral("private:player/path?edition=1");
    bool linked = true;
    int changes = 0;
    respond(server, [&](const QByteArray& line, const QByteArray&, const QByteArray& body) -> Response {
        if (line.startsWith("POST /v1/auth/login "))
            return {"200 OK", QJsonDocument(QJsonObject{{"accessToken", "cg_" + QString(43, u'x')}, {"expiresIn", 120},
                {"profile", QJsonObject{{"profileId", profile}, {"visibility", "public"}}}}).toJson()};
        if (line.startsWith("GET /v1/me/providers "))
            return {"200 OK", QJsonDocument(QJsonObject{{"providers", linked ? QJsonArray{QJsonObject{
                {"provider", "fixture"}, {"subject", subject}, {"linkedAt", "2026-01-01T00:00:00Z"}}} : QJsonArray{}}}).toJson()};
        if (line.startsWith("DELETE /v1/me/providers/fixture ")) {
            ++changes;
            const auto draft = QJsonDocument::fromJson(body).object();
            if (draft.value("password").toString() != QLatin1String("a-test-password"))
                return {"403 Forbidden", R"({"status":"invalid_password"})"};
            if (draft.value("profileId").toString() != profile || draft.value("subject").toString() != subject)
                return {"409 Conflict", R"({"status":"account_changed"})"};
            linked = false;
            return {"204 No Content", {}};
        }
        return {"204 No Content", {}};
    });
    PlatformAccount account(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    account.refreshProviders();
    QTRY_COMPARE(account.providers().size(), 1);
    QTRY_VERIFY(!account.securityBusy());
    account.signOut();
    QVERIFY(account.providers().isEmpty());
    account.signIn("player@example.test", "a-test-password");
    QTRY_VERIFY(account.signedIn());
    account.refreshProviders();
    QTRY_COMPARE(account.providers().size(), 1);
    QTRY_VERIFY(!account.securityBusy());
    account.unlinkProvider(QUuid::createUuid().toString(QUuid::WithoutBraces), "fixture", subject, "a-test-password");
    QCOMPARE(changes, 0);
    QVERIFY(account.signedIn());
    account.unlinkProvider(profile, "fixture", subject, "a-wrong-password");
    QTRY_VERIFY(!account.securityBusy());
    QCOMPARE(account.providers().size(), 1);
    QVERIFY(!account.securityError().isEmpty());
    QSignalSpy disconnected(&account, &PlatformAccount::providerUnlinked);
    account.unlinkProvider(profile, "fixture", subject, "a-test-password");
    QTRY_COMPARE(disconnected.size(), 1);
    QTRY_VERIFY(account.providers().isEmpty() && !account.securityBusy());
    QVERIFY(account.signedIn() && account.securityError().isEmpty());
    QVERIFY(account.securityNotice().contains("Existing points were preserved"));
}

void PlatformAccountTest::resolvesCloudSaveConflictsAndRetriesWithoutDuplicatingVersions()
{
    using namespace arachnel::core;
    const auto previousOrganization = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName(QStringLiteral("CorpaGamesTests"));
    const auto identity = qScopeGuard([previousOrganization]() { QCoreApplication::setOrganizationName(previousOrganization); });
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto scope = QStringLiteral("cloud-resolution-test/") + QUuid::createUuid().toString(QUuid::Id128);
    const auto cleanup = qScopeGuard([scope]() { QSettings().remove(scope); });
    const auto source = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto head = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto newer = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QStringList ids;
    QVector<QJsonObject> bodies;
    int mode = 0;
    respond(server, [&](const QByteArray& line, const QByteArray& headers, const QByteArray& body) -> Response {
        const auto id = QString::fromLatin1(line.split(' ').value(1).split('/').last());
        ids.append(id);
        bodies.append(QJsonDocument::fromJson(body).object());
        if (!line.startsWith("PUT /v1/me/saves/game/slot/restores/")
            || valueOfHeader(headers, "authorization") != "Bearer qa")
            return {"400 Bad Request", "{}"};
        if (mode == 0)
            return {"503 Unavailable", "{}"};
        if (mode == 2)
            return {"409 Conflict", R"({"status":"head_changed"})"};
        if (mode == 4)
            return {"200 OK", QByteArray(20 * 1024, 'x')};
        if (mode == 5)
            return {"413 Payload Too Large", R"({"status":"quota_exceeded"})"};
        if (mode == 6)
            return {"404 Not Found", R"({"status":"not_found"})"};
        return {"200 OK", QJsonDocument(QJsonObject{{"status", "published"},
            {"revision", QJsonObject{{"id", id}}}, {"head", mode == 3 ? newer : id}}).toJson()};
    });
    QNetworkAccessManager network;
    QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1/v1/me/saves/game/slot").arg(server.serverPort())));
    request.setRawHeader("Authorization", "Bearer qa");
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QList<CloudSaveResolutionResult> results;
    const auto choose = [&]() {
        resolveCloudSaveVersion(network, request, scope, {source, {}, head, "QA desktop"}, this,
            [&](CloudSaveResolutionResult result) { results.append(result); });
    };
    choose();
    QTRY_COMPARE(results.size(), 1);
    QCOMPARE(results.last().status, QStringLiteral("selection_failed"));
    QCOMPARE(ids.size(), 1);
    QVERIFY(!QUuid(ids.first()).isNull());
    QCOMPARE(bodies.first().value("sourceRevision").toString(), source);
    QCOMPARE(bodies.first().value("baseRevision").toString(), head);
    QVERIFY(bodies.first().value("generation").isNull());
    mode = 1;
    choose();
    QTRY_COMPARE(results.size(), 2);
    QCOMPARE(results.last().status, QStringLiteral("selected"));
    QCOMPARE(results.last().revision, ids.first());
    QVERIFY(QSettings().value(scope + QStringLiteral("/automaticPaused")).toBool());
    QCOMPARE(ids.at(0), ids.at(1));
    QCOMPARE(bodies.at(0), bodies.at(1));
    QVERIFY(!QSettings().contains(scope + QStringLiteral("/resolutionId")));
    const QStringList expected{QStringLiteral("selection_conflict"), QStringLiteral("selection_conflict"),
        QStringLiteral("selection_failed"), QStringLiteral("selection_limit"), QStringLiteral("selection_missing")};
    for (mode = 2; mode <= 6; ++mode) {
        choose();
        QTRY_COMPARE(results.size(), mode + 1);
        QCOMPARE(results.last().status, expected.at(mode - 2));
        QVERIFY(results.last().revision.isEmpty());
    }
    QVERIFY(ids.at(2) != ids.first());
    QCOMPARE(QSettings().value(scope + QStringLiteral("/resolutionId")).toString(), ids.last());
    QTemporaryDir blocked;
    QVERIFY(blocked.isValid());
    const auto location = blocked.filePath(QStringLiteral("settings"));
    QFile blocker(location);
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    blocker.close();
    const auto previousFormat = QSettings::defaultFormat();
    QSettings previousIni(QSettings::IniFormat, QSettings::UserScope,
        QCoreApplication::organizationName(), QCoreApplication::applicationName());
    QDir previousRoot = QFileInfo(previousIni.fileName()).dir();
    QVERIFY(previousRoot.cdUp());
    const auto format = qScopeGuard([previousFormat, previousRoot]() {
        QSettings::setDefaultFormat(previousFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, previousRoot.path());
    });
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, location);
    const auto requestCount = ids.size();
    choose();
    QCOMPARE(results.size(), 8);
    QCOMPARE(results.last().status, QStringLiteral("selection_failed"));
    QTest::qWait(50);
    QCOMPARE(ids.size(), requestCount);
}

void PlatformAccountTest::rejectsInsecureRemoteEndpoint()
{
    PlatformAccount account(QUrl("http://api.example.invalid/"));
    QVERIFY(!account.configured());
    account.signIn("player@example.test", "a-test-password");
    QVERIFY(!account.busy());
}

QTEST_GUILESS_MAIN(PlatformAccountTest)
#include "platform_account_test.moc"
