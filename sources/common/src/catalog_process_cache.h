#pragma once
#include <QByteArray>
#include <QString>
#include "catalog_types.h"

namespace corpagames {
QString findSourcePython();
QByteArray readSourceCatalog(const QString& pluginRoot, const QString& sourceId, bool force = false);
arachnel::core::CatalogEntry resolveSourceDownload(const QString& pluginRoot, const QString& sourceId,
                                                   const arachnel::core::CatalogEntry& entry);
}
