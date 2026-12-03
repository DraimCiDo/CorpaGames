#include "plugin_interface.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QTemporaryDir>
#include <QDebug>

namespace {
bool writeFile(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}
int main(int argc, char** argv)
{
    QTemporaryDir temporary;
    if (!temporary.isValid())
        return 1;
    qputenv("XDG_DATA_HOME", temporary.path().toUtf8());
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("corpagames-plugin-test"));
    if (argc != 3)
        return 2;
    QLibrary library(QString::fromLocal8Bit(argv[1]));
    using Create = arachnel::core::ISourcePlugin* (*)(const char*);
    using Destroy = void (*)(arachnel::core::ISourcePlugin*);
    auto create = reinterpret_cast<Create>(library.resolve("arachnel_plugin_create"));
    auto destroy = reinterpret_cast<Destroy>(library.resolve("arachnel_plugin_destroy"));
    if (!create || !destroy) {
        qCritical() << library.errorString();
        return 3;
    }
    const QString root = temporary.path() + QStringLiteral("/plugin");
    if (!writeFile(root + QStringLiteral("/tools/catalog.py"), "# Offline fixture\n")
        || !writeFile(root + QStringLiteral("/games-arachnel.json"),
            R"({"entries":[{"id":"online-fix-fixture","title":"Fixture","needsOnlineFix":true,"uris":["magnet:?xt=urn:btih:0123456789012345678901234567890123456789"]}]})"))
        return 4;
    auto* plugin = create(root.toUtf8().constData());
    bool valid = plugin && plugin->id() == QStringLiteral("online-fix")
        && plugin->capabilities().contains(QStringLiteral("install"));
    if (valid) {
        const auto entries = plugin->catalog();
        valid = entries.size() == 1 && entries.first().sourceId == QStringLiteral("online-fix")
            && entries.first().installKind == arachnel::core::InstallKind::BundledFix;
    }
    const QString gamePath = temporary.path() + QStringLiteral("/game");
    valid = valid && writeFile(gamePath + QStringLiteral("/MicrosoftGame.config"),
        "<Game><ExecutableList><Executable Name=\"Dungeons.exe\"/></ExecutableList></Game>")
        && writeFile(gamePath + QStringLiteral("/Dungeons.exe"), "MZ-fixture")
        && writeFile(gamePath + QStringLiteral("/Unrelated.exe"), QByteArray(100, 'x'));
    if (valid) {
        arachnel::core::LibraryGame game;
        game.installPath = gamePath;
        const auto info = plugin->launchInfo(game);
        valid = QFileInfo(info.executable).fileName() == QStringLiteral("Dungeons.exe");
    }
    destroy(plugin);
    return valid ? 0 : 5;
}
