#pragma once

#include "catalog_patch.h"
#include "catalog_types.h"

#include <limits>

namespace arachnel::core {

struct CatalogOfferFiles {
    qint64 size = 0;
    bool checksums = false;
};

inline CatalogOfferFiles describeCatalogOfferFiles(const QStringList& candidates)
{
    const auto urls = fullDistributionUrls(candidates);
    if (urls.isEmpty())
        return {};
    CatalogOfferFiles result{0, true};
    bool allSizesKnown = true;
    for (const QString& value : urls) {
        const QUrl url(value);
        if (!isHttpDownloadUrl(url) || !hasCatalogDownloadFile(url))
            return {};
        const auto file = catalogDownloadFile(url);
        if (!file)
            return {};
        if (file->size <= 0 || file->size > std::numeric_limits<qint64>::max() - result.size)
            allSizesKnown = false;
        else
            result.size += file->size;
        result.checksums &= !file->sha256.isEmpty();
    }
    if (!allSizesKnown)
        result.size = 0;
    return result;
}

inline bool sameExplicitSteamEdition(const CatalogEntry& first, const CatalogEntry& second)
{
    const auto title = first.title.simplified();
    return !first.steamAppId.isEmpty() && first.steamAppId == second.steamAppId && !title.isEmpty()
        && title.compare(second.title.simplified(), Qt::CaseInsensitive) == 0;
}

} // namespace arachnel::core
