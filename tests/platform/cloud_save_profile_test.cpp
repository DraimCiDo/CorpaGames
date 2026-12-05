#include "cloud_save_profile.h"
#include "cloud_save_snapshot.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <filesystem>

using namespace arachnel::core;

namespace {

void writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}

} // namespace

class CloudSaveProfileTest : public QObject
{
    Q_OBJECT

private slots:
    void validatesSignedSelectorAndRejectsTampering();
    void acceptsOnlyPortableRelativePaths();
    void snapshotsOnlyAllowedFiles();
    void refusesLinksAndOversizedSaves();
};

void CloudSaveProfileTest::validatesSignedSelectorAndRejectsTampering()
{
    QVERIFY2(cloudSaveCryptoAvailable(), "OpenSSL 3 libcrypto is required for the signature tests");
    QFile fixtures(QFINDTESTDATA("fixtures/cloud-save-profiles.json"));
    QVERIFY(fixtures.open(QIODevice::ReadOnly));
    const auto fixture = QJsonDocument::fromJson(fixtures.readAll()).object();
    const auto key = QByteArray::fromBase64(fixture.value(QStringLiteral("publicKey")).toString().toLatin1(), QByteArray::Base64UrlEncoding);
    const auto valid = fixture.value(QStringLiteral("valid")).toObject();
    const auto pack = [](const QJsonObject& value) { return QJsonDocument(value).toJson(QJsonDocument::Compact); };
    const auto profiles = verifiedSaveProfiles(pack(valid), key);
    QCOMPARE(profiles.size(), 2);

    SaveInstallation install{QStringLiteral("4ac535fd-b4e2-459b-8fe1-386f1f1b8c20"),
                             QStringLiteral("fixture-source"), QStringLiteral("fixture-edition"), QStringLiteral("1.2.3"),
                             QStringLiteral("linux"), QStringLiteral("default")};
    const auto* linuxProfile = selectSaveProfile(profiles, install);
    QVERIFY(linuxProfile);
    QCOMPARE(linuxProfile->slot, QStringLiteral("fixture-v1"));
    QCOMPARE(linuxProfile->root, QStringLiteral("data"));
    install.runtime = QStringLiteral("proton");
    const auto* proton = selectSaveProfile(profiles, install);
    QVERIFY(proton);
    QCOMPARE(proton->root, QStringLiteral("roaming"));
    install.version = QStringLiteral("2.0");
    QVERIFY(!selectSaveProfile(profiles, install));
    install.version = QStringLiteral("1.2.3");
    install.source = QStringLiteral("different-source");
    QVERIFY(!selectSaveProfile(profiles, install));
    install.source = QStringLiteral("fixture-source");
    install.launchOption.clear();
    QVERIFY(!selectSaveProfile(profiles, install));

    auto tampered = valid;
    auto payload = tampered.value(QStringLiteral("payload")).toString();
    payload[3] = payload[3] == u'A' ? u'B' : u'A';
    tampered.insert(QStringLiteral("payload"), payload);
    QVERIFY(verifiedSaveProfiles(pack(tampered), key).isEmpty());
    QVERIFY(verifiedSaveProfiles(pack(valid), QByteArray(32, 'a')).isEmpty());
    for (const auto& test : {"invalidPath", "invalidRoot", "ambiguous"})
        QVERIFY(verifiedSaveProfiles(pack(fixture.value(QString::fromLatin1(test)).toObject()), key).isEmpty());
}

void CloudSaveProfileTest::acceptsOnlyPortableRelativePaths()
{
    QVERIFY(portableSavePath(QStringLiteral("Профиль/slot-1.sav")));
    for (const auto& invalid : {"", "/", "../other", "x/..", "x//file", "x\\save", "C:/file",
                                "file:stream", "Con.txt", "saves/COM1", "aux.dat", "file. ", "dir/*.sav"}) {
        QVERIFY2(!portableSavePath(QString::fromUtf8(invalid)), invalid);
    }
}

void CloudSaveProfileTest::snapshotsOnlyAllowedFiles()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QDir root(directory.path());
    QVERIFY(root.mkpath(QStringLiteral("Game/Saves/slots")));
    const auto saves = checkedSaveDirectory(directory.path(), QStringLiteral("Game/Saves"));
    QVERIFY(!saves.isEmpty());
    writeFile(QDir(saves).filePath(QStringLiteral("slots/slot1.sav")), "player-data");
    writeFile(QDir(saves).filePath(QStringLiteral("slots/log.txt")), "private");
    writeFile(QDir(saves).filePath(QStringLiteral("profile.json")), "{}");
    const auto result = captureCloudSave(saves, {QStringLiteral("slots/*.sav"), QStringLiteral("profile.json")});
    QCOMPARE(result.status, QStringLiteral("ready"));
    QCOMPARE(result.files.size(), 2);
    const auto first = result.files.at(0).toObject();
    QCOMPARE(first.value(QStringLiteral("path")).toString(), QStringLiteral("profile.json"));
    const auto second = result.files.at(1).toObject();
    QCOMPARE(second.value(QStringLiteral("path")).toString(), QStringLiteral("slots/slot1.sav"));
    QCOMPARE(second.value(QStringLiteral("size")).toInt(), 11);
    QCOMPARE(QByteArray::fromBase64(second.value(QStringLiteral("data")).toString().toLatin1()), QByteArray("player-data"));
    QCOMPARE(second.value(QStringLiteral("sha256")).toString(),
             QString::fromLatin1(QCryptographicHash::hash("player-data", QCryptographicHash::Sha256).toHex()));
    QCOMPARE(captureCloudSave(saves, {QStringLiteral("missing/*.sav")}).status, QStringLiteral("empty"));
}

void CloudSaveProfileTest::refusesLinksAndOversizedSaves()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QDir root(directory.path());
    QVERIFY(root.mkdir(QStringLiteral("saves")));
    const auto saves = root.filePath(QStringLiteral("saves"));
    const auto outside = root.filePath(QStringLiteral("outside"));
    writeFile(outside, "private");
    const auto hard = QDir(saves).filePath(QStringLiteral("hard.sav"));
    std::error_code error;
    std::filesystem::create_hard_link(outside.toStdU16String(), hard.toStdU16String(), error);
    QVERIFY(!error);
    QCOMPARE(captureCloudSave(saves, {QStringLiteral("*.sav")}).status, QStringLiteral("unsafe"));
    QVERIFY(QFile::remove(hard));
#ifdef Q_OS_UNIX
    const auto link = QDir(saves).filePath(QStringLiteral("link.sav"));
    QVERIFY(QFile::link(outside, link));
    QCOMPARE(captureCloudSave(saves, {QStringLiteral("*.sav")}).status, QStringLiteral("unsafe"));
    QVERIFY(QFile::remove(link));
    const auto alias = root.filePath(QStringLiteral("alias"));
    QVERIFY(QFile::link(saves, alias));
    QVERIFY(checkedSaveDirectory(directory.path(), QStringLiteral("alias")).isEmpty());
#endif
    QFile huge(QDir(saves).filePath(QStringLiteral("huge.sav")));
    QVERIFY(huge.open(QIODevice::WriteOnly));
    QVERIFY(huge.resize(8 * 1024 * 1024 + 1));
    huge.close();
    QCOMPARE(captureCloudSave(saves, {QStringLiteral("*.sav")}).status, QStringLiteral("limit"));
}

QTEST_GUILESS_MAIN(CloudSaveProfileTest)
#include "cloud_save_profile_test.moc"
