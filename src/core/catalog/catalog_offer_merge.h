#pragma once
#include "catalog_types.h"
#include <QHash>
#include <QSet>

namespace arachnel::core {
struct CatalogOfferMerge {
    QVector<CatalogEntry> merged;
    QHash<QString, QVector<CatalogEntry>> installOffers;
    QHash<QString, QString> entryIdToOfferGroup;
};
QString catalogIdentityTitle(const QString& title);
bool catalogOfferPreferred(const CatalogEntry& a, const CatalogEntry& b,
                           const QSet<QString>& ownedDownloadSources = {});
CatalogOfferMerge mergeCatalogOffers(const QHash<QString, QVector<CatalogEntry>>& sources,
                                    const QStringList& activeIds,
                                    const QSet<QString>& ownedDownloadSources = {});
}
