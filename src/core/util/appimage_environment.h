#pragma once
#include <QProcessEnvironment>
#include <QStringList>

namespace arachnel::core {
inline void restoreAppImageHostEnvironment(QProcessEnvironment& environment)
{
    const auto root = environment.value(QStringLiteral("CORPAGAMES_APPDIR"));
    if (root.isEmpty())
        return;
    const auto keys = environment.keys();
    const QString prefix = QStringLiteral("CORPAGAMES_HOST_");
    for (const auto& key : keys) {
        if (!key.startsWith(prefix))
            continue;
        const auto name = key.mid(prefix.size());
        const auto original = environment.value(key);
        if (original.isEmpty())
            environment.remove(name);
        else
            environment.insert(name, original);
        environment.remove(key);
    }
    environment.insert(QStringLiteral("PATH"), root + QStringLiteral("/usr/host-tools:")
        + environment.value(QStringLiteral("PATH")));
    for (const auto* key : {"CORPAGAMES_APPDIR", "APPDIR", "APPIMAGE", "ARGV0", "APPIMAGE_EXTRACT_AND_RUN"})
        environment.remove(QString::fromLatin1(key));
}
}
