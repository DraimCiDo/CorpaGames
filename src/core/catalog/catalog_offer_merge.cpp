#include "catalog_offer_merge.h"
#include <QDateTime>
#include <QRegularExpression>
#include <algorithm>

namespace arachnel::core {
namespace {
QVector<qulonglong> numericVersion(const QString& version)
{
    static const QRegularExpression pattern(QStringLiteral("^v?(\\d+(?:\\.\\d+){1,6})$"), QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(version.trimmed());
    QVector<qulonglong> result;
    if (match.hasMatch())
        for (const auto& part : match.captured(1).split(QLatin1Char('.')))
            result.append(part.toULongLong());
    return result;
}
qint64 timestamp(const QString& text)
{
    auto date = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!date.isValid())
        date = QDateTime::fromString(text, Qt::ISODate);
    if (!date.isValid())
        return 0;
    if (date.timeSpec() == Qt::LocalTime)
        date.setTimeSpec(Qt::UTC);
    return date.toSecsSinceEpoch();
}
}
QString catalogIdentityTitle(const QString& title)
{
    QString key = title.normalized(QString::NormalizationForm_KC).toCaseFolded();
    key.replace(QLatin1Char('&'), QStringLiteral(" and "));
    key.remove(QRegularExpression(QStringLiteral("[™®©]")));
    key.remove(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")));
    return key;
}
bool catalogOfferPreferred(const CatalogEntry& a, const CatalogEntry& b,
                           const QSet<QString>& ownedDownloadSources)
{
    const bool readyA = !a.magnetUris.isEmpty() || ownedDownloadSources.contains(a.sourceId);
    const bool readyB = !b.magnetUris.isEmpty() || ownedDownloadSources.contains(b.sourceId);
    const auto da = timestamp(a.uploadDate), db = timestamp(b.uploadDate);
    if (da != db)
        return da > db;
    const auto va = numericVersion(a.version), vb = numericVersion(b.version);
    if (va.isEmpty() != vb.isEmpty())
        return !va.isEmpty();
    if (!va.isEmpty()) {
        for (int i = 0; i < qMax(va.size(), vb.size()); ++i) {
            if (va.value(i) != vb.value(i))
                return va.value(i) > vb.value(i);
        }
    }
    if (readyA != readyB)
        return readyA;
    if (a.sourceId != b.sourceId)
        return a.sourceId < b.sourceId;
    return a.id < b.id;
}
CatalogOfferMerge mergeCatalogOffers(const QHash<QString, QVector<CatalogEntry>>& sources,
                                    const QStringList& activeIds,
                                    const QSet<QString>& ownedDownloadSources)
{
    CatalogOfferMerge result;
    QHash<QString, QSet<QString>> titleAppIds;
    for (const auto& source : activeIds)
        for (const auto& entry : sources.value(source))
            if (!entry.steamAppId.trimmed().isEmpty() && entry.itemKind == CatalogItemKind::Game)
                titleAppIds[catalogIdentityTitle(entry.title)].insert(entry.steamAppId.trimmed());
    QHash<QString, QVector<CatalogEntry>> groups;
    QStringList order;
    for (const auto& source : activeIds) {
        for (const auto& entry : sources.value(source)) {
            const QString title = catalogIdentityTitle(entry.title);
            QString appId = entry.steamAppId.trimmed();
            if (appId.isEmpty() && titleAppIds.value(title).size() == 1)
                appId = *titleAppIds.value(title).cbegin();
            QString key = appId.isEmpty() ? QStringLiteral("title:") + title : QStringLiteral("steam:") + appId;
            if (title.isEmpty() && appId.isEmpty())
                key = QStringLiteral("id:") + entry.id;
            key = QString::number(static_cast<int>(entry.itemKind)) + QLatin1Char(':') + key;
            if (entry.itemKind != CatalogItemKind::Game)
                key += QLatin1Char(':') + entry.parentEntryId;
            if (!groups.contains(key))
                order.append(key);
            groups[key].append(entry);
            result.entryIdToOfferGroup.insert(entry.id, key);
        }
    }
    for (const auto& key : order) {
        auto offers = groups.take(key);
        std::stable_sort(offers.begin(), offers.end(), [&ownedDownloadSources](const auto& a, const auto& b) {
            return catalogOfferPreferred(a, b, ownedDownloadSources);
        });
        QVector<CatalogEntry> unique;
        QSet<QString> seen;
        for (const auto& offer : offers) {
            if (!seen.contains(offer.sourceId)) {
                seen.insert(offer.sourceId);
                unique.append(offer);
            }
        }
        auto showcase = unique.first();
        for (const auto& offer : unique) {
            if (catalogIdentityTitle(offer.title) != catalogIdentityTitle(showcase.title))
                continue;
            if (showcase.remoteCoverUrl.isEmpty())
                showcase.remoteCoverUrl = offer.remoteCoverUrl;
            if (showcase.coverUrl.isEmpty())
                showcase.coverUrl = offer.coverUrl;
            if (showcase.steamAppId.isEmpty())
                showcase.steamAppId = offer.steamAppId;
        }
        result.merged.append(std::move(showcase));
        if (unique.size() > 1)
            result.installOffers.insert(key, std::move(unique));
    }
    return result;
}
}
