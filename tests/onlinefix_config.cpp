#include "online_fix_config.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
using namespace arachnel::core;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const QByteArray xbox = "[Main]\nProductId=9P5786PJB9RP\nIsPackaged=false\nEmulateToken=true\n[DLC]\nABC=DLC\n[Hashes]\n0=keep\n";
    if (!isMicrosoftStoreOnlineFixConfig(xbox) || patchOnlineFixSteamConfig(xbox, QStringLiteral("123")) != xbox)
        return 1;
    const QByteArray steam = "[Main]\r\nRealAppId=111\r\nFakeAppId=480\r\n#keep comment\r\n[DLC]\r\n123=keep dlc\r\n[Hashes]\r\n0=keep hash\r\n";
    const auto patched = patchOnlineFixSteamConfig(steam, QStringLiteral("222"));
    if (patched != QByteArray(steam).replace("RealAppId=111", "RealAppId=222"))
        return 2;
    const QByteArray missing = "[Main]\nFakeAppId=480\n[DLC]\n123=keep\n";
    if (!patchOnlineFixSteamConfig(missing, QStringLiteral("222")).contains("RealAppId=222\n[DLC]"))
        return 3;
    if (patchOnlineFixSteamConfig(steam, QStringLiteral("../../bad")) != steam)
        return 4;
    QTemporaryDir tmp;
    const auto write = [](const QString& path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write("fixture") == 7;
    };
    const QString bin = tmp.path() + "/Dungeons/Binaries/WinGDK";
    if (!tmp.isValid() || !write(tmp.path() + "/MicrosoftGame.config")
        || !write(bin + "/winmm.dll") || isOfflineMicrosoftStoreInstall(tmp.path()))
        return 5;
    if (!write(bin + "/ms_emu.json") || !write(bin + "/RUNE.dll")
        || !isOfflineMicrosoftStoreInstall(tmp.path()))
        return 6;
    if (!write(bin + "/OnlineFix64.dll") || isOfflineMicrosoftStoreInstall(tmp.path()))
        return 7;
    return 0;
}
