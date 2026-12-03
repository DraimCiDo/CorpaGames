#include "steam_runtime_selection.h"
#include <QCoreApplication>
#include <QDebug>
using arachnel::core::steamRuntimeNames;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    struct Case { QString manifest, version, arch, expected; };
    const Case cases[] = {
        {QStringLiteral("\"require_tool_appid\" \"4183110\""), QStringLiteral("GE-Proton9-1"), QStringLiteral("x86_64"), QStringLiteral("SteamLinuxRuntime_4")},
        {{}, QStringLiteral("GE-Proton11-2"), QStringLiteral("x86_64"), QStringLiteral("SteamLinuxRuntime_4")},
        {{}, QStringLiteral("GE-Proton11-2"), QStringLiteral("arm64"), QStringLiteral("SteamLinuxRuntime_4-arm64")},
        {{}, QStringLiteral("GE-Proton10-10"), QStringLiteral("x86_64"), QStringLiteral("SteamLinuxRuntime_sniper")},
        {{}, QStringLiteral("GE-Proton7-55"), QStringLiteral("x86_64"), QStringLiteral("SteamLinuxRuntime_soldier")},
    };
    for (const auto& test : cases) {
        const auto result = steamRuntimeNames(test.manifest, test.version, test.arch);
        if (result != QStringList{test.expected}) {
            qCritical() << test.version << result << test.expected;
            return 1;
        }
    }
    return steamRuntimeNames(QStringLiteral("\"require_tool_appid\" \"999999\""), {}, {}).isEmpty() ? 0 : 2;
}
