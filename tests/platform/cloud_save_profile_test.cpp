#include "cloud_save_profile.h"
#include "cloud_save_restore.h"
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

QByteArray readFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QJsonObject manifestEntry(const QString& path, const QByteArray& bytes)
{
    return {{QStringLiteral("path"), path}, {QStringLiteral("size"), bytes.size()},
            {QStringLiteral("sha256"), QString::fromLatin1(
                 QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())}};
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
    void verifiesDownloadedBytesAndProfilePaths();
    void restoresUsingBackupAndPreservesUnrelatedFiles();
    void recoversAnInterruptedDirectorySwap();
    void migratesInstallationSavesWithoutChangingUnrelatedFiles();
    void restoresBeforeTheFirstLaunchWithoutFollowingLinks();
    void omitsOnlyFilesMatchingTheBaseManifest();
};

void CloudSaveProfileTest::restoresBeforeTheFirstLaunchWithoutFollowingLinks()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const auto target = root.filePath(QStringLiteral("New/Game/Saves"));
    QVERIFY(checkedSaveDirectory(root.path(), QStringLiteral("New/Game/Saves")).isEmpty());
    QCOMPARE(checkedSaveDirectory(root.path(), QStringLiteral("New/Game/Saves"), true), target);
    QVERIFY(recoverCloudSaveDirectory(target));
    QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("New"))));
    const CloudSaveFiles files{{QStringLiteral("slot.sav"), QByteArray("cloud progress")}};
    QCOMPARE(restoreCloudSaveDirectory(target, files, {QStringLiteral("*.sav")}), QStringLiteral("restored"));
    QCOMPARE(readFile(QDir(target).filePath(QStringLiteral("slot.sav"))), QByteArray("cloud progress"));
    QVERIFY(recoverCloudSaveDirectory(target));
    const auto invalid = root.filePath(QStringLiteral("Invalid/Game/Saves"));
    QCOMPARE(restoreCloudSaveDirectory(invalid, {{QStringLiteral("../outside.sav"), "bad"}}, {QStringLiteral("*.sav")}), QStringLiteral("invalid_cloud_save"));
    QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("Invalid"))));
    const auto cancelled = root.filePath(QStringLiteral("Cancelled/Game/Saves"));
    const std::atomic_bool stop(true);
    QCOMPARE(restoreCloudSaveDirectory(cancelled, files, {QStringLiteral("*.sav")}, &stop), QStringLiteral("cancelled"));
    QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("Cancelled"))));
    const auto blocked = root.filePath(QStringLiteral("File"));
    writeFile(blocked, "keep this file");
    QVERIFY(checkedSaveDirectory(root.path(), QStringLiteral("File/Game/Saves"), true).isEmpty());
    QVERIFY(!recoverCloudSaveDirectory(QDir(blocked).filePath(QStringLiteral("Game/Saves"))));
    QCOMPARE(restoreCloudSaveDirectory(QDir(blocked).filePath(QStringLiteral("Game/Saves")), files, {QStringLiteral("*.sav")}), QStringLiteral("restore_failed"));
    QCOMPARE(readFile(blocked), QByteArray("keep this file"));
#ifndef Q_OS_WIN
    QTemporaryDir outside;
    QVERIFY(outside.isValid());
    QVERIFY(QFile::link(outside.path(), root.filePath(QStringLiteral("Alias"))));
    QVERIFY(checkedSaveDirectory(root.path(), QStringLiteral("Alias/Game/Saves"), true).isEmpty());
    const auto linked = root.filePath(QStringLiteral("Alias/Game/Saves"));
    QVERIFY(!recoverCloudSaveDirectory(linked));
    QCOMPARE(restoreCloudSaveDirectory(linked, files, {QStringLiteral("*.sav")}), QStringLiteral("restore_failed"));
    QVERIFY(!QFileInfo::exists(outside.filePath(QStringLiteral("Game"))));
#endif
}

void CloudSaveProfileTest::migratesInstallationSavesWithoutChangingUnrelatedFiles()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto source = directory.filePath(QStringLiteral("old-saves"));
    const auto target = directory.filePath(QStringLiteral("new-saves"));
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(target));
    writeFile(QDir(source).filePath(QStringLiteral("slot.sav")), "player progress");
    writeFile(QDir(source).filePath(QStringLiteral("obsolete.dll")), "old binary");
    writeFile(QDir(target).filePath(QStringLiteral("slot.sav")), "installer default");
    writeFile(QDir(target).filePath(QStringLiteral("settings.json")), "new settings");
    QCOMPARE(migrateInstallationSaveDirectory(source, target, {"*.sav"}, {"*.sav"}), QStringLiteral("restored_backup"));
    QCOMPARE(readFile(QDir(target).filePath(QStringLiteral("slot.sav"))), QByteArray("player progress"));
    QCOMPARE(readFile(QDir(target).filePath(QStringLiteral("settings.json"))), QByteArray("new settings"));
    QVERIFY(!QFileInfo::exists(QDir(target).filePath(QStringLiteral("obsolete.dll"))));
    QCOMPARE(readFile(QDir(source).filePath(QStringLiteral("slot.sav"))), QByteArray("player progress"));
    const auto backups = QDir(directory.path()).entryList({QStringLiteral(".corpagames-update-saves-*")}, QDir::Dirs | QDir::Hidden);
    QCOMPARE(backups.size(), 1);
    QCOMPARE(readFile(QDir(directory.path()).filePath(backups.first() + QStringLiteral("/previous/slot.sav"))), QByteArray("player progress"));
    QCOMPARE(migrateInstallationSaveDirectory(source, target, {"*.sav"}, {"*.sav"}), QStringLiteral("unchanged"));
    QCOMPARE(migrateInstallationSaveDirectory(source, target, {"*.sav"}, {"*.dat"}), QStringLiteral("unavailable"));
    QCOMPARE(readFile(QDir(target).filePath(QStringLiteral("slot.sav"))), QByteArray("player progress"));
    QCOMPARE(migrateInstallationSaveDirectory(directory.filePath(QStringLiteral("missing")), target, {"*.sav"}, {"*.sav"}), QStringLiteral("empty"));
    const auto unsupported = directory.filePath(QStringLiteral("new-version/missing-parent/saves"));
    QCOMPARE(migrateInstallationSaveDirectory(source, unsupported, {"*.sav"}, {"*.sav"}, directory.path(), true), QStringLiteral("backed_up"));
    QVERIFY(!QFileInfo::exists(unsupported));
    const auto allBackups = QDir(directory.path()).entryList({QStringLiteral(".corpagames-update-saves-*")}, QDir::Dirs | QDir::Hidden);
    QCOMPARE(allBackups.size(), 2);
    for (const auto& backup : allBackups)
        QCOMPARE(readFile(QDir(directory.path()).filePath(backup + QStringLiteral("/previous/slot.sav"))), QByteArray("player progress"));
    const auto blocked = directory.filePath(QStringLiteral("not-a-directory"));
    writeFile(blocked, "keep this file");
    QCOMPARE(migrateInstallationSaveDirectory(source, blocked, {"*.sav"}, {"*.sav"}), QStringLiteral("unavailable"));
    QCOMPARE(readFile(blocked), QByteArray("keep this file"));
#ifndef Q_OS_WIN
    const auto alias = directory.filePath(QStringLiteral("linked-saves"));
    QVERIFY(QFile::link(source, alias));
    QCOMPARE(migrateInstallationSaveDirectory(alias, target, {"*.sav"}, {"*.sav"}), QStringLiteral("unavailable"));
#endif
    QFile huge(QDir(source).filePath(QStringLiteral("large.sav")));
    QVERIFY(huge.open(QIODevice::WriteOnly));
    QVERIFY(huge.resize(cloudSaveMaxBytes + 1));
    huge.close();
    QCOMPARE(migrateInstallationSaveDirectory(source, target, {"*.sav"}, {"*.sav"}), QStringLiteral("unavailable"));
    QCOMPARE(readFile(QDir(target).filePath(QStringLiteral("slot.sav"))), QByteArray("player progress"));
}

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
    const auto empty = parseVerifiedSaveProfiles(pack(fixture.value(QStringLiteral("empty")).toObject()), key);
    QVERIFY(empty.has_value());
    QVERIFY(empty->isEmpty());
    QVERIFY(!parseVerifiedSaveProfiles(pack(fixture.value(QStringLiteral("missingProfiles")).toObject()), key));
    auto unsignedEmpty = fixture.value(QStringLiteral("empty")).toObject();
    unsignedEmpty.insert(QStringLiteral("signature"), QString(86, u'A'));
    QVERIFY(!parseVerifiedSaveProfiles(pack(unsignedEmpty), key));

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

void CloudSaveProfileTest::verifiesDownloadedBytesAndProfilePaths()
{
    const QStringList patterns{QStringLiteral("slots/*.sav"), QStringLiteral("profile.json")};
    const QJsonArray manifest{manifestEntry(QStringLiteral("slots/slot.sav"), "slot"),
                              manifestEntry(QStringLiteral("profile.json"), "{}")};
    const auto files = verifyCloudSave(manifest, "slot{}", patterns);
    QVERIFY(files);
    QCOMPARE(files->value(QStringLiteral("slots/slot.sav")), QByteArray("slot"));
    QVERIFY(!verifyCloudSave(manifest, "slot", patterns));
    QVERIFY(!verifyCloudSave(manifest, "slot{}extra", patterns));
    QVERIFY(!verifyCloudSave(manifest, "Slot{}", patterns));
    QVERIFY(!verifyCloudSave({manifestEntry(QStringLiteral("slots/../outside.sav"), "X")}, "X", patterns));
    QVERIFY(!verifyCloudSave({manifestEntry(QStringLiteral("slots/nested/injected.sav"), "X")}, "X", patterns));
    QVERIFY(!verifyCloudSave({manifestEntry(QStringLiteral("notes.txt"), "X")}, "X", patterns));
    QVERIFY(!verifyCloudSave({manifestEntry(QStringLiteral("slots/profile.sav"), "X"),
                              manifestEntry(QStringLiteral("slots/PROFILE.sav"), "Y")}, "XY", patterns));
    QVERIFY(!verifyCloudSave({manifestEntry(QStringLiteral("slots/file.sav"), "X"),
                              manifestEntry(QStringLiteral("slots/file.sav/nested.sav"), "Y")}, "XY",
                             {QStringLiteral("slots/*.sav"), QStringLiteral("slots/file.sav/*.sav")}));
}

void CloudSaveProfileTest::restoresUsingBackupAndPreservesUnrelatedFiles()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QDir root(QFileInfo(directory.path()).canonicalFilePath());
    const auto target = root.filePath(QStringLiteral("saves"));
    QVERIFY(root.mkpath(QStringLiteral("saves/slots")));
    writeFile(root.filePath(QStringLiteral("saves/slots/old.sav")), "previous");
    writeFile(root.filePath(QStringLiteral("saves/settings.ini")), "unrelated");
    const auto patterns = QStringList{QStringLiteral("slots/*.sav")};
    const CloudSaveFiles files{{QStringLiteral("slots/new.sav"), QByteArray("downloaded")}};
    const std::atomic_bool cancelled{true};
    QCOMPARE(restoreCloudSaveDirectory(target, files, patterns, &cancelled), QStringLiteral("cancelled"));
    QCOMPARE(readFile(root.filePath(QStringLiteral("saves/slots/old.sav"))), QByteArray("previous"));
    QCOMPARE(restoreCloudSaveDirectory(target, files, patterns), QStringLiteral("restored_backup"));
    QCOMPARE(readFile(root.filePath(QStringLiteral("saves/slots/new.sav"))), QByteArray("downloaded"));
    QCOMPARE(readFile(root.filePath(QStringLiteral("saves/settings.ini"))), QByteArray("unrelated"));
    QVERIFY(!QFileInfo::exists(root.filePath(QStringLiteral("saves/slots/old.sav"))));
    const auto backups = root.entryList({QStringLiteral(".corpagames-save-backup-*")}, QDir::Dirs | QDir::Hidden);
    QCOMPARE(backups.size(), 1);
    QCOMPARE(readFile(root.filePath(backups.first() + QStringLiteral("/previous/slots/old.sav"))), QByteArray("previous"));
    QCOMPARE(restoreCloudSaveDirectory(root.filePath(QStringLiteral("fresh")), files, patterns), QStringLiteral("restored"));
    QCOMPARE(readFile(root.filePath(QStringLiteral("fresh/slots/new.sav"))), QByteArray("downloaded"));
#ifdef Q_OS_UNIX
    QVERIFY(QFile::link(root.filePath(QStringLiteral("saves/settings.ini")), root.filePath(QStringLiteral("saves/alias"))));
    QCOMPARE(restoreCloudSaveDirectory(target, {{QStringLiteral("slots/new.sav"), "malformed"}}, patterns),
             QStringLiteral("restore_failed"));
    QCOMPARE(readFile(root.filePath(QStringLiteral("saves/slots/new.sav"))), QByteArray("downloaded"));
#endif
}

void CloudSaveProfileTest::recoversAnInterruptedDirectorySwap()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QDir root(QFileInfo(directory.path()).canonicalFilePath());
    const auto target = root.filePath(QStringLiteral("saves"));
#ifdef Q_OS_WIN
    const auto identity = QByteArrayLiteral("SAVES");
#else
    const auto identity = QByteArrayLiteral("saves");
#endif
    const auto hash = QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(24);
    const auto work = QStringLiteral(".corpagames-save-restore-") + QString::fromLatin1(hash);
    QVERIFY(root.mkpath(work + QStringLiteral("/previous")));
    QVERIFY(root.mkpath(work + QStringLiteral("/candidate")));
    writeFile(root.filePath(work + QStringLiteral("/state")), "CorpaGames save restore 1\n");
    writeFile(root.filePath(work + QStringLiteral("/previous/a.sav")), "original");
    writeFile(root.filePath(work + QStringLiteral("/candidate/a.sav")), "new");
    QVERIFY(recoverCloudSaveDirectory(target));
    QCOMPARE(readFile(root.filePath(QStringLiteral("saves/a.sav"))), QByteArray("original"));
    QVERIFY(!QFileInfo::exists(root.filePath(work)));
    QVERIFY(root.mkpath(work + QStringLiteral("/previous")));
    writeFile(root.filePath(work + QStringLiteral("/state")), "CorpaGames save restore 1\n");
    QVERIFY(QFile::rename(root.filePath(QStringLiteral("saves/a.sav")),
                          root.filePath(work + QStringLiteral("/previous/a.sav"))));
    writeFile(root.filePath(QStringLiteral("saves/a.sav")), "published");
    QVERIFY(recoverCloudSaveDirectory(target));
    QCOMPARE(readFile(root.filePath(QStringLiteral("saves/a.sav"))), QByteArray("published"));
    const auto backups = root.entryList({QStringLiteral(".corpagames-save-backup-*")}, QDir::Dirs | QDir::Hidden);
    QCOMPARE(backups.size(), 1);
    QCOMPARE(readFile(root.filePath(backups.first() + QStringLiteral("/previous/a.sav"))), QByteArray("original"));
    QVERIFY(checkedSaveDirectory(root.path(), QStringLiteral("unused"), true).endsWith(QStringLiteral("/unused")));
}

void CloudSaveProfileTest::omitsOnlyFilesMatchingTheBaseManifest()
{
    const auto unchanged = manifestEntry(QStringLiteral("a.sav"), "same");
    const auto previous = manifestEntry(QStringLiteral("b.sav"), "old");
    auto first = unchanged;
    first.insert(QStringLiteral("data"), QStringLiteral("c2FtZQ=="));
    auto second = manifestEntry(QStringLiteral("b.sav"), "changed");
    second.insert(QStringLiteral("data"), QStringLiteral("Y2hhbmdlZA=="));
    const QJsonArray files{first, second};
    const auto delta = cloudSaveUploadFiles(files, {unchanged, previous});
    QCOMPARE(delta.at(0).toObject(), unchanged);
    QCOMPARE(delta.at(1).toObject(), second);
    QCOMPARE(cloudSaveUploadFiles(files, {}), files);
    auto differentSize = unchanged;
    differentSize.insert(QStringLiteral("size"), 100);
    QCOMPARE(cloudSaveUploadFiles({first}, {differentSize}), QJsonArray{first});
    auto differentPath = unchanged;
    differentPath.insert(QStringLiteral("path"), QStringLiteral("different.sav"));
    QCOMPARE(cloudSaveUploadFiles({first}, {differentPath}), QJsonArray{first});
}

QTEST_GUILESS_MAIN(CloudSaveProfileTest)
#include "cloud_save_profile_test.moc"
