#include "plugin_interface.h"
#include "http_download_session.h"
#include "catalog_download_files.h"
#include <QEventLoop>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include "archive_installer.h"
#include "catalog_parser.h"
#include "catalog_patch.h"
#include "install_heuristics.h"
#include "install_replacement.h"
#include "installer_runner.h"
#include "plugin_catalog_json.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>
using namespace arachnel::core;
namespace {
bool write(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
bool checkPortableRecovery(const QString& root)
{
    const QString target = root + "/recovery-game";
    if (!write(target + "/Old.exe", "MZ-old") || !write(target + "/save.dat", "save"))
        return false;
    const QString backup = portableReplacementPath(target);
    const QString previous = backup + "/previous";
    const QString state = backup + "/state";

    // Simulate exit just after moving the old installation aside.
    if (!write(state, "pending") || !QDir().rename(target, previous)
        || !recoverPortableReplacement(target) || !QFileInfo::exists(target + "/save.dat")
        || QFileInfo::exists(backup))
        return false;

    // Simulate exit after publishing the new folder, before committing.
    if (!write(state, "pending") || !QDir().rename(target, previous)
        || !write(target + "/New.exe", "MZ-new") || !recoverPortableReplacement(target)
        || !QFileInfo::exists(target + "/Old.exe") || QFileInfo::exists(target + "/New.exe"))
        return false;

    // Simulate exit while rolling back, after setting aside the uncommitted folder.
    if (!write(state, "pending") || !QDir().rename(target, previous)
        || !write(backup + "/discarded/New.exe", "MZ-new") || !recoverPortableReplacement(target)
        || !QFileInfo::exists(target + "/Old.exe") || QFileInfo::exists(backup))
        return false;

    // An interruption during committed cleanup keeps the new executable.
    if (!write(state, "committed") || !QDir().rename(target, previous)
        || !write(target + "/New.exe", "MZ-new") || !recoverPortableReplacement(target)
        || !QFileInfo::exists(target + "/New.exe") || QFileInfo::exists(backup))
        return false;

    // A publish failure must roll back synchronously.
    if (publishPortableReplacement(root + "/missing-stage", target)
        || !QFileInfo::exists(target + "/New.exe") || QFileInfo::exists(backup))
        return false;

    // If a committed installation goes missing, its partly deleted backup is unsafe to restore.
    const QString missingTarget = root + "/missing-game";
    const QString partialBackup = portableReplacementPath(missingTarget);
    if (!write(partialBackup + "/state", "committed")
        || !write(partialBackup + "/previous/data", "partial")
        || recoverPortableReplacement(missingTarget) || QFileInfo::exists(missingTarget)
        || !QFileInfo::exists(partialBackup + "/previous/data"))
        return false;

    // Unknown journal state must preserve both candidates for recovery.
    return write(state, "unknown") && QDir().rename(target, previous)
        && write(target + "/Candidate.exe", "MZ-second") && !recoverPortableReplacement(target)
        && QFileInfo::exists(previous + "/New.exe") && QFileInfo::exists(target + "/Candidate.exe");
}

QString sevenZipExecutable()
{
    const QString sevenZip = QStandardPaths::findExecutable("7zz");
    return sevenZip.isEmpty() ? QStandardPaths::findExecutable("7z") : sevenZip;
}
bool checkCatalogPatch(ISourcePlugin& plugin, const QString& root)
{
    const QString target = root + "/patch-target";
    const QString payload = root + "/patch-files";
    const QString archive = root + "/update.zip";
    if (!write(target + "/Game.exe", "MZ-old") || !write(target + "/.saves/state.dat", "save")
        || !write(payload + "/Game.exe", "MZ-new"))
        return false;
    QProcess pack;
    pack.setWorkingDirectory(payload);
    pack.start(sevenZipExecutable(), {"a", "-tzip", archive, "Game.exe"});
    if (!pack.waitForFinished(10000) || pack.exitStatus() != QProcess::NormalExit || pack.exitCode() != 0)
        return false;
    QFile package(archive);
    QCryptographicHash sha(QCryptographicHash::Sha256);
    if (!package.open(QIODevice::ReadOnly) || !sha.addData(&package))
        return false;
    const qint64 size = package.size();
    package.close();
    const QJsonObject download{{"url", "https://example.test/patch"}, {"name", "update.zip"},
                               {"size", size}, {"sha256", QString::fromLatin1(sha.result().toHex())}};
    const auto baseHash = QCryptographicHash::hash("MZ-old", QCryptographicHash::Sha256).toHex();
    const QJsonObject patch{{"baseVersion", "1"}, {"baseFile", "Game.exe"},
                            {"baseSha256", QString::fromLatin1(baseHash)},
                            {"downloadFiles", QJsonArray{download}}};
    const QString full = QStringLiteral("https://example.test/full.zip");
    const QJsonObject row{{"id", "patch-test"}, {"title", "Patch Test"}, {"version", "2"},
                          {"uris", QJsonArray{full}}, {"patches", QJsonArray{patch}}};
    const auto feed = QJsonDocument(QJsonObject{{"entries", QJsonArray{row}}}).toJson(QJsonDocument::Compact);
    const auto rows = parseCatalogFeed(feed, QStringLiteral("igruha"));
    const auto roundTrip = parsePluginCatalogJson(serializePluginCatalogJson(rows), QStringLiteral("igruha"));
    if (roundTrip.size() != 1)
        return false;
    const QStringList urls = roundTrip.first().magnetUris;
    if (urls.size() != 2 || updateDistributionUrls(urls, "2", "3", target) != QStringList{full}
        || updateDistributionUrls(urls, "1", "2", target) != QStringList{urls.last()})
        return false;
    InstallContext ctx;
    ctx.targetPath = target;
    ctx.downloadPath = archive;
    ctx.magnetUri = urls.last();
    ctx.installMode = portableUpdateMode(QUuid::createUuid().toString(QUuid::Id128));
    if (!write(target + "/Game.exe", "MZ-wrong") || plugin.installFromDownload(ctx).success
        || updateDistributionUrls(urls, "1", "2", target) != QStringList{full}
        || !write(target + "/Game.exe", "MZ-old"))
        return false;
    if (!package.open(QIODevice::ReadOnly))
        return false;
    const QByteArray original = package.readAll();
    package.close();
    QByteArray invalid = original;
    invalid[0] = 'Z';
    if (!write(archive, invalid) || plugin.installFromDownload(ctx).success
        || !patchFileMatches(target + "/Game.exe", QByteArray::fromHex(baseHash))
        || !write(archive, original))
        return false;
    const auto installed = plugin.installFromDownload(ctx);
    const QString receipt = portableUpdateReceipt(ctx.installMode);
    if (!installed.success) {
        qWarning().noquote() << installed.error;
        return false;
    }
    return publishedPortableReplacement(target, receipt) == true
        && patchFileMatches(target + "/Game.exe", QCryptographicHash::hash("MZ-new", QCryptographicHash::Sha256))
        && QFileInfo::exists(target + "/.saves/state.dat")
        && recoverPortableReplacement(target, nullptr, receipt);
}

bool checkMultipartInstall(ISourcePlugin& plugin, const QString& root)
{
    const auto download = root + "/split-download";
    const auto target = root + "/split-installed";
    if (!write(root + "/split-input/Game.exe", QByteArray(65536, 'x'))
        || !write(target + "/Old.exe", "previous") || !QDir().mkpath(download))
        return false;

    const QString sevenZip = sevenZipExecutable();
    if (sevenZip.isEmpty())
        return false;
    QProcess pack;
    pack.setWorkingDirectory(root + "/split-input");
    pack.start(sevenZip, {"a", "-t7z", "-mx=0", "-v16k", download + "/game.7z", "Game.exe"});
    if (!pack.waitForFinished(10000) || pack.exitStatus() != QProcess::NormalExit || pack.exitCode() != 0)
        return false;

    const QString first = download + "/game.7z.001";
    const QString second = download + "/game.7z.002";
    InstallContext install;
    install.targetPath = target;
    install.downloadPath = first;
    const bool detected = plugin.analyzeDownload(install).canInstall
        && plugin.analyzeFileNames({"game.7z.001", "game.7z.002"}).methodId == "portable-archive";
    if (!detected || !QFile::rename(second, second + ".partial"))
        return false;
    QString error;
    if (!freetp::installFromArchiveOrPortable(first, target, &error).isEmpty()
        || !error.contains("game.7z.002") || !QFileInfo::exists(target + "/Old.exe")
        || !QFile::rename(second + ".partial", second))
        return false;

    QProcess overlay;
    overlay.setWorkingDirectory(root + "/split-input");
    const QString addon = download + "/addon.7z";
    overlay.start(sevenZip, {"a", addon, "Game.exe"});
    if (!overlay.waitForFinished(10000) || overlay.exitStatus() != QProcess::NormalExit || overlay.exitCode() != 0)
        return false;
    const QStringList volumes = QDir(download).entryList({"game.7z.*"}, QDir::Files, QDir::Name);
    if (volumes.size() < 3)
        return false;
    const QString last = QDir(download).filePath(volumes.last());
    if (!QFile::rename(last, last + ".partial"))
        return false;
    error.clear();
    if (freetp::installAddonOverlay(download, target, &error)
        || !error.contains("Archive verification failed") || QFileInfo::exists(target + "/Game.exe")
        || !QFileInfo::exists(target + "/Old.exe") || !QFile::rename(last + ".partial", last)
        || !QFile::remove(addon))
        return false;

    if (!QFile::rename(second, second + ".original")
        || !write(second, QByteArray(QFileInfo(second + ".original").size(), 'y')))
        return false;
    error.clear();
    if (!freetp::installFromArchiveOrPortable(second, target, &error).isEmpty()
        || !error.contains("Archive verification failed") || !QFileInfo::exists(target + "/Old.exe")
        || !QFile::remove(second) || !QFile::rename(second + ".original", second))
        return false;

    install.downloadPath = download;
    const auto result = plugin.installFromDownload(install);
    if (!result.success || !QFileInfo::exists(target + "/Game.exe") || QFileInfo::exists(target + "/Old.exe"))
        return false;

    install.downloadPath = second;
    install.targetPath = root + "/split-selected";
    if (!write(download + "/unrelated.rar", "not an archive")
        || !write(download + "/unrelated.IsO", "not an image")
        || plugin.analyzeDownload(install).methodId != "portable-archive")
        return false;
    const auto selected = plugin.installFromDownload(install);
    return selected.success && QFileInfo::exists(install.targetPath + "/Game.exe");
}

bool checkInnoReplacement(ISourcePlugin& plugin, const QString& root, const QString& fixture)
{
    const QString installer = root + "/standalone/setup.exe";
    const QString target = root + "/standalone-game";
    if (!write(root + "/standalone/setup-1.bin", "data")
        || !write(target + "/Old.exe", "working game")
        || !write(root + "/standalone/fail-install", "failure mode"))
        return false;
    WindowsRunEnv environment;
#if defined(Q_OS_WIN)
    if (!QFile::copy(fixture, installer))
        return false;
#else
    Q_UNUSED(fixture);
    const QString runner = root + "/mock-proton";
    if (!write(installer, "MZ-Inno Setup") || !write(runner, R"(#!/bin/sh
set -eu
[ "$1" = run ]
[ -f setup-1.bin ]
shift 2
for argument in "$@"; do
    case "$argument" in
        /DIR=*) destination=${argument#/DIR=} ;;
    esac
done
printf '#!/bin/sh\nprintf CORPA_INSTALL_PROBE_OK\n' > "$destination/New.exe"
chmod +x "$destination/New.exe"
[ ! -f fail-install ]
)"))
        return false;
    if (!QFile::setPermissions(runner, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        return false;
    environment.protonExecutable = runner;
#endif
    QString error;
    if (!freetp::installInnoSetup(installer, target, &error, environment).isEmpty()
        || !QFileInfo::exists(target + "/Old.exe") || QFileInfo::exists(target + "/New.exe"))
        return false;
    const QString failedReceipt = QUuid::createUuid().toString(QUuid::Id128);
    if (!freetp::installInnoSetup(installer, target, &error, environment, failedReceipt).isEmpty()
        || !QFileInfo::exists(target + "/Old.exe") || QFileInfo::exists(target + "/New.exe")
        || !QFile::remove(root + "/standalone/fail-install"))
        return false;
    const QString receipt = QUuid::createUuid().toString(QUuid::Id128);
    const QString isolated = externalReplacementPath(target, receipt);
    error.clear();
    if (freetp::installInnoSetup(installer, target, &error, environment, receipt) != isolated
        || !QFileInfo::exists(target + "/Old.exe") || !QFileInfo::exists(isolated + "/New.exe"))
        return false;
    error.clear();
    if (freetp::installInnoSetup(installer, target, &error, environment) != target
        || QFileInfo::exists(target + "/Old.exe") || !QFileInfo::exists(target + "/New.exe"))
        return false;

    const QString packageDirectory = root + "/installer-package";
    if (!QDir().mkpath(packageDirectory))
        return false;
    const QString package = packageDirectory + "/installer.7z";
    QProcess pack;
    pack.setWorkingDirectory(QFileInfo(installer).absolutePath());
    pack.start(sevenZipExecutable(), {"a", package, "setup.exe", "setup-1.bin"});
    if (!pack.waitForFinished(10000) || pack.exitStatus() != QProcess::NormalExit || pack.exitCode() != 0)
        return false;
    const QString archiveTarget = root + "/archive-installed";
    error.clear();
    if (freetp::installFromArchiveOrPortable(package, archiveTarget, &error, environment) != archiveTarget
        || !QFileInfo::exists(archiveTarget + "/New.exe"))
        return false;

    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return false;
    QHash<QByteArray, QByteArray> content;
    for (const auto& name : {"setup.exe", "setup-1.bin"}) {
        QFile file(QFileInfo(installer).absoluteDir().filePath(QString::fromLatin1(name)));
        if (!file.open(QIODevice::ReadOnly)) return false;
        content.insert('/' + QByteArray(name), file.readAll());
    }
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&]() {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
            if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n")) return;
            const auto path = socket->readAll().split(' ').value(1);
            const auto body = content.value(path);
            socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size())
                + "\r\nConnection: close\r\n\r\n" + body);
            socket->disconnectFromHost();
        });
    });
    QJsonArray files;
    for (const auto& name : {"setup.exe", "setup-1.bin"}) {
        const auto body = content.value('/' + QByteArray(name));
        files.append(QJsonObject{{"url", QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()) + QLatin1String(name)},
            {"name", QLatin1String(name)}, {"size", body.size()},
            {"sha256", QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex())}});
    }
    const auto urls = catalogDownloadFiles(QJsonObject{{"downloadFiles", files}});
    if (!urls || urls->size() != 2) return false;
    HttpDownloadSession download;
    QEventLoop loop;
    QString downloaded;
    QObject::connect(&download, &HttpDownloadSession::httpFinished, &loop, [&](const QString&, const QString& path) {
        downloaded = path;
        loop.quit();
    });
    QObject::connect(&download, &HttpDownloadSession::httpFailed, &loop, &QEventLoop::quit);
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    if (!download.addBundle(QStringLiteral("installer-package"), *urls, {}, root + "/http-package")) return false;
    loop.exec();
    if (downloaded.isEmpty()) return false;
    InstallContext install;
    install.entryId = QStringLiteral("http-installation-probe");
    install.title = QStringLiteral("Installation probe");
    install.sourceId = plugin.id();
    install.downloadPath = downloaded;
    install.targetPath = root + "/http-installed";
    install.installMode = portableUpdateMode(QUuid::createUuid().toString(QUuid::Id128));
    install.protonExecutable = environment.protonExecutable;
    if (!plugin.analyzeDownload(install).canInstall) return false;
    const auto result = plugin.installFromDownload(install);
    if (!result.success || !QFileInfo::exists(result.installPath + "/New.exe")) return false;
    QProcess game;
    game.start(result.installPath + "/New.exe", {QStringLiteral("--corpa-install-probe")});
    if (!game.waitForStarted(5000) || (game.state() != QProcess::NotRunning && !game.waitForFinished(5000)))
        return false;
    return game.exitStatus() == QProcess::NormalExit && game.exitCode() == 0
        && game.readAllStandardOutput().contains("CORPA_INSTALL_PROBE_OK");
}

#if defined(Q_OS_LINUX)
bool waitForFile(const QString& path)
{
    QElapsedTimer timer;
    timer.start();
    while (!QFileInfo::exists(path) && timer.elapsed() < 5000)
        QThread::msleep(25);
    return QFileInfo::exists(path);
}

bool checkInterruptedInnoReplacement(const QString& root)
{
    const QString target = root + "/interrupted-inno";
    const QString installer = root + "/interrupted-package/setup.exe";
    const QString runner = root + "/interrupted-proton";
    if (!write(target + "/Old.exe", "previous") || !write(installer, "MZ-Inno Setup")
        || !write(runner, R"(#!/bin/sh
set -eu
for argument in "$@"; do
    case "$argument" in /DIR=*) destination=${argument#/DIR=} ;; esac
done
printf partial > "$destination/partial.dat"
for attempt in $(seq 1 50); do
    if [ -f "$destination/finish" ]; then
        printf MZ > "$destination/New.exe"
        exit 0
    fi
    sleep 0.1
done
exit 1
)") || !QFile::setPermissions(runner, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        return false;
    const QString receipt = QUuid::createUuid().toString(QUuid::Id128);
    const QString alternate = externalReplacementPath(target, receipt);
    QProcess launcher;
    launcher.start(QCoreApplication::applicationFilePath(),
                   {"--inno-worker", installer, target, runner, receipt});
    const bool started = launcher.waitForStarted(5000) && waitForFile(alternate + "/partial.dat");
    launcher.kill();
    if (!started || !launcher.waitForFinished(5000) || !write(alternate + "/finish", "continue"))
        return false;
    return waitForFile(alternate + "/New.exe")
        && patchFileMatches(target + "/Old.exe", QCryptographicHash::hash("previous", QCryptographicHash::Sha256))
        && !QFileInfo::exists(target + "/New.exe") && !QFileInfo::exists(portableReplacementPath(target));
}
#endif

}
int main(int argc, char** argv)
{
    QTemporaryDir tmp;
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
    QCoreApplication app(argc, argv);
    app.setApplicationName("corpagames-igruha-test");
#if defined(Q_OS_LINUX)
    if (argc == 6 && app.arguments().at(1) == "--inno-worker") {
        const auto args = app.arguments();
        WindowsRunEnv environment;
        environment.protonExecutable = args.at(4);
        return freetp::installInnoSetup(args.at(2), args.at(3), nullptr, environment, args.at(5)).isEmpty();
    }
#endif
    if (argc < 3 || argc > 4 || !tmp.isValid()) return 1;
    const QString fixture = argc == 4 ? QString::fromLocal8Bit(argv[3]) : QString();
    QLibrary lib(QString::fromLocal8Bit(argv[1]));
    using Create = ISourcePlugin* (*)(const char*);
    using Destroy = void (*)(ISourcePlugin*);
    auto create = reinterpret_cast<Create>(lib.resolve("arachnel_plugin_create"));
    auto destroy = reinterpret_cast<Destroy>(lib.resolve("arachnel_plugin_destroy"));
    if (!create || !destroy) return 2;
    const QString root = tmp.path() + "/plugin";
    if (!write(root + "/games-arachnel.json", R"({"entries":[{"id":"igruha-17934","title":"Hela: of Mice & Magic","installKind":1,"version":"","uploadDate":"2026-12-01T17:39:40+02:00","sourcePageUrl":"https://itorrents-igruha.org/17934-hela.html","uris":[]}]})")) return 3;
    auto* p = create(root.toUtf8().constData());
    bool ok = p && p->id() == "igruha" && p->capabilities().contains("resolve_download");
    if (ok && !checkPortableRecovery(tmp.path())) {
        qWarning("Portable replacement recovery check failed");
        ok = false;
    }
    if (ok && !checkCatalogPatch(*p, tmp.path())) {
        qWarning("Catalog patch check failed");
        ok = false;
    }
#if defined(Q_OS_LINUX)
    if (ok && !checkInterruptedInnoReplacement(tmp.path())) {
        qWarning("Interrupted Inno replacement check failed");
        ok = false;
    }
#endif
    const auto installerRoot = tmp.path() + "/installer-image";
    ok = ok && write(installerRoot + "/setup.exe", "MZ-Inno Setup")
        && write(installerRoot + "/RUNE/fix.dll", "fixture")
        && freetp::findDownloadContentRoot(installerRoot) == installerRoot;
    if (ok) {
        InstallContext setup;
        setup.downloadPath = installerRoot + "/setup.exe";
        ok = p->analyzeDownload(setup).canInstall && p->analyzeDownload(setup).methodId == "inno-setup"
            && write(installerRoot + "/other.exe", "MZ-generic");
        setup.downloadPath = installerRoot + "/other.exe";
        ok = ok && !p->analyzeDownload(setup).canInstall;
        ok = ok && checkInnoReplacement(*p, tmp.path(), fixture);
        if (!ok)
            qWarning("Standalone installer detection or rollback check failed");
    }
    if (ok) {
        const auto rows = p->catalog();
        ok = rows.size() == 1 && rows.first().sourceId == "igruha"
            && rows.first().installKind == InstallKind::Installer && rows.first().version.isEmpty()
            && p->search("hela").size() == 1;
    }
    const auto download = tmp.path() + "/download";
    ok = ok && write(download + "/Hela/Binaries/Hela.exe", "MZ-fixture")
        && write(download + "/Hela/Content/asset.dat", "fixture asset");
    if (ok) {
        InstallContext ctx;
        ctx.downloadPath = download;
        ctx.targetPath = tmp.path() + "/installed";
        ctx.installKind = InstallKind::PortableArchive;
        const auto result = p->installFromDownload(ctx);
        ok = result.success && QFileInfo::exists(result.installPath + "/Hela/Binaries/Hela.exe")
            && QFileInfo::exists(result.installPath + "/Hela/Content/asset.dat")
            && QFileInfo::exists(download + "/Hela/Content/asset.dat");
        LibraryGame game; game.installPath = result.installPath;
        const auto launch = p->launchInfo(game);
        ok = ok && QFileInfo(launch.executable).fileName() == "Hela.exe"
            && !launch.environmentExtras.contains("SteamAppId") && launch.wineDllOverrides.isEmpty();
    }
    if (ok) {
        const QString target = tmp.path() + "/atomic-update";
        ok = write(target + "/Old.exe", "MZ-old") && write(target + "/save.dat", "keep-save");
        const QString empty = tmp.path() + "/empty";
        QDir().mkpath(empty);
        InstallContext ctx; ctx.targetPath = target; ctx.downloadPath = empty;
        const auto failed = p->installFromDownload(ctx);
        ok = ok && !failed.success && QFileInfo::exists(target + "/Old.exe")
            && QFileInfo::exists(target + "/save.dat");
        const auto image = tmp.path() + "/download-iso/game.IsO";
        QDir().mkpath(QFileInfo(image).absolutePath());
        ok = ok && QFile::copy(QString::fromLocal8Bit(argv[2]), image);
        ctx.downloadPath = QFileInfo(image).absolutePath();
        const auto analysis = p->analyzeDownload(ctx);
        ok = ok && analysis.canInstall && analysis.kind == InstallKind::Installer
            && !p->analyzeFileNames({"game.IsO", "disc2.iso"}).canInstall;
        const QString receipt = QUuid::createUuid().toString(QUuid::Id128);
        ctx.installMode = portableUpdateMode(receipt);
        const auto interrupted = p->installFromDownload(ctx);
        ok = ok && interrupted.success && publishedPortableReplacement(target, receipt) == true
            && QFileInfo::exists(target + "/Game.exe")
            && recoverPortableReplacement(target) && QFileInfo::exists(target + "/Old.exe")
            && QFileInfo::exists(target + "/save.dat") && !QFileInfo::exists(target + "/Game.exe");
        const auto installed = p->installFromDownload(ctx);
        ok = ok && installed.success && QFileInfo::exists(target + "/Game.exe")
            && publishedPortableReplacement(target, receipt) == true
            && recoverPortableReplacement(target, nullptr, receipt)
            && !QFileInfo::exists(portableReplacementPath(target))
            && !QFileInfo::exists(target + "/Old.exe");
        ctx.installMode.clear();
        ok = ok && write(ctx.downloadPath + "/disc2.iso", "second image")
            && !p->analyzeDownload(ctx).canInstall && !p->installFromDownload(ctx).success
            && QFileInfo::exists(target + "/Game.exe");
        ctx.downloadPath = image;
        ok = ok && p->analyzeDownload(ctx).canInstall && p->installFromDownload(ctx).success;
    }
#if defined(Q_OS_LINUX)
    if (ok) {
        const auto gdk = tmp.path() + "/gdk";
        ok = write(gdk + "/MicrosoftGame.config", "<Game/>")
            && write(gdk + "/Dungeons.exe", "MZ-bootstrap")
            && write(gdk + "/Dungeons/Binaries/WinGDK/Dungeons-WinGDK-Shipping.exe", "MZ-game");
        LibraryGame game; game.installPath = gdk;
        ok = ok && p->launchInfo(game).executable.endsWith("Dungeons-WinGDK-Shipping.exe");
        ok = ok && write(gdk + "/Other/Binaries/WinGDK/Other-WinGDK-Shipping.exe", "MZ-other");
        ok = ok && p->launchInfo(game).executable == gdk + "/Dungeons.exe";
    }
#endif
    if (ok) {
        CatalogEntry request;
        request.id = "igruha-23112";
        request.title = "Minecraft Dungeons 2 (II)";
        request.sourceId = "igruha";
        request.sourcePageUrl = "https://itorrents-igruha.org/23112-minecraft-dungeons-ii.html";
        const auto script = root + "/tools/catalog_sync.py";
        ok = write(script, "import json,sys\np=sys.argv[sys.argv.index('--output')+1]\n"
            "open(p,'w').write(json.dumps({'entries':[{'id':'igruha-10','title':'Dead Rising 3','sourcePageUrl':'https://itorrents-igruha.org/10-05-dead-rising-3-536.html','uris':[]}]}))\n");
        auto resolved = p->resolveDownload(request);
        ok = ok && resolved.title == request.title && resolved.sourcePageUrl == request.sourcePageUrl;
        ok = ok && write(script, "import sys\nraise RuntimeError('Empty URL must not run this script')\n");
        request.sourcePageUrl.clear();
        resolved = p->resolveDownload(request);
        ok = ok && resolved.sourcePageUrl.isEmpty() && resolved.id == request.id;
    }
    if (ok) {
        ok = firstArchiveVolumeName("Game.PART003.RAR") == "Game.PART001.RAR"
            && firstArchiveVolumeName("Game.part2.rar") == "Game.part1.rar"
            && firstArchiveVolumeName("Game.r00") == "Game.rar"
            && firstArchiveVolumeName("Game.zip.002") == "Game.zip.001"
            && checkMultipartInstall(*p, tmp.path());
        if (!ok)
            qWarning("Multipart archive installation or rollback check failed");
    }
    destroy(p);
    return ok ? 0 : 4;
}
