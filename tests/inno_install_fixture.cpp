#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstdio>

int main(int argc, char** argv)
{
    const QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--corpa-install-probe"))) {
        std::fputs("CORPA_INSTALL_PROBE_OK", stdout);
        return 0;
    }
    if (!QFileInfo::exists(QStringLiteral("setup-1.bin"))) {
        std::fputs("Inno Setup fixture did not find setup-1.bin\n", stderr);
        return 2;
    }
    for (const QString& argument : app.arguments()) {
        if (!argument.startsWith(QLatin1String("/DIR=")))
            continue;
        const auto game = QDir(argument.sliced(5)).filePath(QStringLiteral("New.exe"));
        if (!QFile::copy(QCoreApplication::applicationFilePath(), game))
            return 3;
        return QFileInfo::exists(QStringLiteral("fail-install")) ? 4 : 0;
    }
    return 5;
}
