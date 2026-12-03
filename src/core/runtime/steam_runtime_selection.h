#pragma once
#include <QString>
#include <QStringList>

namespace arachnel::core {
QStringList steamRuntimeNames(const QString& toolManifest, const QString& protonVersion,
                             const QString& architecture);
}
