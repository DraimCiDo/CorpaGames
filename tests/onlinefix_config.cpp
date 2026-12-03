#include "online_fix_config.h"
#include <QCoreApplication>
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
    return 0;
}
