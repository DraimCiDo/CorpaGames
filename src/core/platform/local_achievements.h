#pragma once

#include <QStringList>
#include <QVariantMap>

namespace arachnel::core {

QVariantMap readLocalAchievements(const QStringList& definitions, const QStringList& progress,
                                  const QVariantMap& catalog);

} // namespace arachnel::core
