#include "steam_runtime_selection.h"
#include <QRegularExpression>

namespace arachnel::core {
QStringList steamRuntimeNames(const QString& toolManifest, const QString& protonVersion,
                             const QString& architecture)
{
    static const QRegularExpression requirement(QStringLiteral("\"require_tool_appid\"\\s*\"(\\d+)\""));
    const auto required = requirement.match(toolManifest);
    if (required.hasMatch()) {
        const QString appId = required.captured(1);
        if (appId == QLatin1String("4183110"))
            return {QStringLiteral("SteamLinuxRuntime_4")};
        if (appId == QLatin1String("4185400"))
            return {QStringLiteral("SteamLinuxRuntime_4-arm64")};
        if (appId == QLatin1String("1628350"))
            return {QStringLiteral("SteamLinuxRuntime_sniper")};
        if (appId == QLatin1String("1391110"))
            return {QStringLiteral("SteamLinuxRuntime_soldier")};
        return {};
    }
    static const QRegularExpression geVersion(QStringLiteral("GE-Proton(\\d+)[.-]"), QRegularExpression::CaseInsensitiveOption);
    const auto ge = geVersion.match(protonVersion);
    if (ge.hasMatch()) {
        const int major = ge.captured(1).toInt();
        if (major >= 11)
            return {architecture == QLatin1String("arm64") || architecture == QLatin1String("aarch64")
                        ? QStringLiteral("SteamLinuxRuntime_4-arm64") : QStringLiteral("SteamLinuxRuntime_4")};
        if (major >= 8)
            return {QStringLiteral("SteamLinuxRuntime_sniper")};
        return {QStringLiteral("SteamLinuxRuntime_soldier")};
    }
    return {QStringLiteral("SteamLinuxRuntime_sniper"), QStringLiteral("SteamLinuxRuntime_soldier"), QStringLiteral("SteamLinuxRuntime")};
}
}
