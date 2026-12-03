#include "online_fix_config.h"
#include <QSet>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

namespace arachnel::core {
bool isOfflineMicrosoftStoreInstall(const QString& installPath)
{
    if (!QFileInfo::exists(QDir(installPath).filePath(QStringLiteral("MicrosoftGame.config"))))
        return false;
    QDirIterator entries(installPath, {QStringLiteral("ms_emu.json")}, QDir::Files, QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        const QDir folder = QFileInfo(entries.next()).dir();
        if (folder.exists(QStringLiteral("RUNE.dll"))
            && !folder.exists(QStringLiteral("OnlineFix.ini"))
            && !folder.exists(QStringLiteral("OnlineFix64.dll"))
            && !folder.exists(QStringLiteral("SteamFix.ini")))
            return true;
    }
    return false;
}

bool isMicrosoftStoreOnlineFixConfig(const QByteArray& config)
{
    static const QSet<QByteArray> keys = {"productid", "titleid", "msaappid", "ispackaged", "emulatetoken"};
    for (const auto& line : config.split('\n')) {
        const auto text = line.trimmed();
        const int equals = text.indexOf('=');
        if (equals > 0 && keys.contains(text.left(equals).trimmed().toLower()))
            return true;
    }
    return false;
}

QByteArray patchOnlineFixSteamConfig(const QByteArray& config, const QString& realAppId)
{
    bool valid = !realAppId.isEmpty() && realAppId != QLatin1String("0") && realAppId != QLatin1String("480");
    for (const auto ch : realAppId)
        valid = valid && ch.isDigit();
    if (!valid || isMicrosoftStoreOnlineFixConfig(config))
        return config;
    auto lines = config.split('\n');
    bool inMain = false;
    int mainEnd = -1;
    int realLine = -1;
    bool hasFake = false;
    for (int i = 0; i < lines.size(); ++i) {
        const auto line = lines[i].trimmed();
        if (line.startsWith('[')) {
            if (inMain)
                mainEnd = i;
            inMain = line.toLower() == "[main]";
        } else if (inMain) {
            const qsizetype equals = line.indexOf('=');
            if (equals < 0)
                continue;
            const auto key = line.first(equals).trimmed().toLower();
            if (key == "realappid")
                realLine = i;
            if (key == "fakeappid")
                hasFake = true;
        }
    }
    if (inMain)
        mainEnd = lines.size();
    if (mainEnd < 0 || (realLine < 0 && !hasFake))
        return config;
    const QByteArray cr = config.contains("\r\n") ? QByteArray("\r") : QByteArray();
    const QByteArray replacement = "RealAppId=" + realAppId.toUtf8() + cr;
    if (realLine >= 0)
        lines[realLine] = replacement;
    else
        lines.insert(mainEnd++, replacement);
    if (!hasFake)
        lines.insert(mainEnd, "FakeAppId=480" + cr);
    return lines.join('\n');
}
}
