#include "plugin_interface.h"
#include "archive_installer.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QTemporaryDir>
using namespace arachnel::core;
namespace {
bool write(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}
int main(int argc, char** argv)
{
    QTemporaryDir tmp;
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
    QCoreApplication app(argc, argv);
    app.setApplicationName("corpagames-igruha-test");
    if (argc != 3 || !tmp.isValid()) return 1;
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
    const auto installerRoot = tmp.path() + "/installer-image";
    ok = ok && write(installerRoot + "/setup.exe", "MZ-Inno Setup")
        && write(installerRoot + "/RUNE/fix.dll", "fixture")
        && freetp::findDownloadContentRoot(installerRoot) == installerRoot;
    if (ok) {
        const auto rows = p->catalog();
        ok = rows.size() == 1 && rows.first().sourceId == "igruha"
            && rows.first().installKind == InstallKind::Installer && rows.first().version.isEmpty()
            && p->search("hela").size() == 1;
    }
    const auto download = tmp.path() + "/download";
    ok = ok && write(download + "/Hela.exe", "MZ-fixture");
    if (ok) {
        InstallContext ctx;
        ctx.downloadPath = download;
        ctx.targetPath = tmp.path() + "/installed";
        ctx.installKind = InstallKind::PortableArchive;
        const auto result = p->installFromDownload(ctx);
        ok = result.success && QFileInfo::exists(result.installPath + "/Hela.exe");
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
        const auto image = tmp.path() + "/download-iso/game.iso";
        QDir().mkpath(QFileInfo(image).absolutePath());
        ok = ok && QFile::copy(QString::fromLocal8Bit(argv[2]), image);
        ctx.downloadPath = QFileInfo(image).absolutePath();
        const auto analysis = p->analyzeDownload(ctx);
        ok = ok && analysis.canInstall && analysis.kind == InstallKind::Installer;
        const auto installed = p->installFromDownload(ctx);
        ok = ok && installed.success && QFileInfo::exists(target + "/Game.exe")
            && !QFileInfo::exists(target + "/Old.exe");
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
    destroy(p);
    return ok ? 0 : 4;
}
