#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstdio>

int main(int argc, char** argv)
{
    const QCoreApplication app(argc, argv);
    if (!QFileInfo::exists(QStringLiteral("setup-1.bin"))) {
        std::fputs("Inno Setup fixture did not find setup-1.bin\n", stderr);
        return 2;
    }
    for (const QString& argument : app.arguments()) {
        if (!argument.startsWith(QLatin1String("/DIR=")))
            continue;
        QFile game(QDir(argument.sliced(5)).filePath(QStringLiteral("New.exe")));
        if (!game.open(QIODevice::WriteOnly) || game.write("MZ") != 2)
            return 3;
        return QFileInfo::exists(QStringLiteral("fail-install")) ? 4 : 0;
    }
    return 5;
}
