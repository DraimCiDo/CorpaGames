#include "catalog_offer_merge.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDebug>
#include <QFile>
#include "catalog_parser.h"
using namespace arachnel::core;

CatalogEntry offer(QString id, QString source, QString title, QString version, QString date, QString appId = {})
{
    CatalogEntry row;
    row.id = id; row.sourceId = source; row.title = title; row.version = version;
    row.uploadDate = date; row.steamAppId = appId;
    row.magnetUris = {QStringLiteral("magnet:?xt=urn:btih:0123456789012345678901234567890123456789")};
    return row;
}
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    auto ft = offer("freetp-7434", "freetp", "Hela: of Mice & Magic", "1.2.0.28735", "2026-12-01T17:16:23+03:00", "3161310");
    auto of = offer("online-fix-18315", "online-fix", "Hela of Mice and Magic", "1.2.0.28735", "2026-12-02T18:29:56+03:00");
    auto result = mergeCatalogOffers({{"freetp", {ft}}, {"online-fix", {of}}}, {"freetp", "online-fix"});
    if (result.merged.size() != 1 || result.merged.first().id != of.id || result.installOffers.size() != 1)
        return 1;
    auto key = result.entryIdToOfferGroup.value(ft.id);
    if (key != result.entryIdToOfferGroup.value(of.id) || result.installOffers.value(key).size() != 2)
        return 2;
    if (result.installOffers.value(key).first().sourceId != "online-fix")
        return 3;
    auto lazy = offer("igruha-23112", "igruha", "Minecraft Dungeons 2 (II)", "", "2026-12-03T12:02:50+02:00", "1912410");
    lazy.magnetUris.clear();
    lazy.sourcePageUrl = "https://itorrents-igruha.org/23112-minecraft-dungeons-ii.html";
    const auto sourcePage = lazy.sourcePageUrl;
    const auto sourceDate = lazy.uploadDate;
    prepareCatalogEntry(lazy);
    prepareCatalogEntry(lazy);
    if (lazy.sourcePageUrl != sourcePage || lazy.uploadDate != sourceDate || !lazy.magnetUris.isEmpty())
        return 14;
    auto conflicting = ft; conflicting.id = "another-app"; conflicting.steamAppId = "999";
    result = mergeCatalogOffers({{"freetp", {ft, conflicting}}, {"online-fix", {of}}}, {"freetp", "online-fix"});
    if (result.merged.size() != 3)
        return 4;
    auto newest = ft; newest.version = "1.10.0"; newest.uploadDate = "2026-12-03T12:00:00Z";
    auto older = newest; older.version = "1.9.9";
    if (!catalogOfferPreferred(newest, older))
        return 5;
    older.uploadDate = "2026-12-03T15:00:00+03:00"; older.version = newest.version;
    if (catalogOfferPreferred(newest, older) || catalogOfferPreferred(older, newest))
        return 6;
    auto browser = newest; browser.magnetUris.clear();
    if (!catalogOfferPreferred(browser, ft))
        return 7;
    if (catalogOfferPreferred(browser, newest))
        return 8;
    if (argc >= 3) {
        QFile ftFile(QString::fromLocal8Bit(argv[1])), ofFile(QString::fromLocal8Bit(argv[2]));
        if (!ftFile.open(QIODevice::ReadOnly) || !ofFile.open(QIODevice::ReadOnly))
            return 10;
        QHash<QString, QVector<CatalogEntry>> sourceRows{
            {"freetp", parseCatalogFeed(ftFile.readAll(), "freetp")},
            {"online-fix", parseCatalogFeed(ofFile.readAll(), "online-fix")}};
        QStringList active{"freetp", "online-fix"};
        if (argc == 4) {
            QFile igFile(QString::fromLocal8Bit(argv[3]));
            if (!igFile.open(QIODevice::ReadOnly)) return 12;
            sourceRows.insert("igruha", parseCatalogFeed(igFile.readAll(), "igruha"));
            active.append("igruha");
        }
        auto real = mergeCatalogOffers(sourceRows, active, {"online-fix", "igruha"});
        const auto group = real.entryIdToOfferGroup.value("freetp-7434");
        const auto rows = real.installOffers.value(group);
        if (group.isEmpty() || group != real.entryIdToOfferGroup.value("online-fix-18315")
            || rows.size() != (argc == 4 ? 3 : 2) || rows.first().sourceId != "online-fix")
            return 11;
        if (argc == 4 && group != real.entryIdToOfferGroup.value("igruha-17934")) return 13;
        printf("Hela offers: %lld\n", static_cast<long long>(rows.size()));
        printf("Live Hela source selection: %s %s\n", qPrintable(rows.first().sourceId), qPrintable(rows.first().version));
        printf("Unified full catalog: %lld cards; %lld multi-source games\n", static_cast<long long>(real.merged.size()), static_cast<long long>(real.installOffers.size()));
    }
    QHash<QString, QVector<CatalogEntry>> large;
    auto& rows = large["source"];
    for (int i = 0; i < 65000; ++i) {
        auto row = ft; row.id = QString::number(i); row.title = "Game " + row.id; row.steamAppId = row.id;
        rows.append(row);
    }
    QElapsedTimer timer; timer.start();
    result = mergeCatalogOffers(large, {"source"});
    printf("Merged %lld entries in %lld ms\n", static_cast<long long>(result.merged.size()), static_cast<long long>(timer.elapsed()));
    return result.merged.size() == 65000 ? 0 : 9;
}
