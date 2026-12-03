#include "catalog_filter_service.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QThreadPool>
#include <QTimer>
#include <algorithm>

namespace arachnel { void logDiagnostic(const QString&) {} }
using namespace arachnel::core;

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QVector<CatalogEntry> entries;
    for (int i = 0; i < 4; ++i) {
        CatalogEntry e;
        e.id = QString::number(i);
        e.title = QStringLiteral("Game %1").arg(i);
        e.sourceId = i % 2 ? "freetp" : "igruha";
        prepareCatalogEntry(e);
        entries.append(e);
    }
    entries[0].sizeBytes = 0;
    entries[1].sizeBytes = 2LL << 30;
    entries[2].sizeBytes = 50LL << 30;
    entries[3].sizeBytes = 100LL << 30;
    entries[1].playModeMask = kPlayModeSingle;
    entries[2].playModeMask = kPlayModeCoop;
    entries[3].playModeMask = kPlayModeMulti;
    entries[1].recommendationsTotal = 100;
    entries[2].metacriticScore = 90;
    entries[3].releaseDay = 20000;
    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&entries);
    auto apply = [&](int size, int players, int sort = 0, int type = -1) {
        QEventLoop loop;
        auto connection = QObject::connect(&model, &CatalogModel::countChanged, &loop, &QEventLoop::quit);
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        filters.applyPresentation(sort, type, size, 0, false, {}, players);
        loop.exec();
        QObject::disconnect(connection);
        QThreadPool::globalInstance()->waitForDone();
    };
    apply(2, 0);
    if (model.count() != 1 || model.entryInfo("1").isEmpty()) return 1;
    apply(6, 0);
    if (model.count() != 1 || model.entryInfo("2").isEmpty()) return 2;
    apply(7, 0);
    if (model.count() != 1 || model.entryInfo("3").isEmpty()) return 3;
    apply(8, 0);
    if (model.count() != 1 || model.entryInfo("0").isEmpty()) return 4;
    apply(0, 3);
    if (model.count() != 1 || model.entryInfo("2").isEmpty()) return 5;
    apply(0, 4);
    if (model.count() != 1 || model.entryInfo("0").isEmpty()) return 6;
    apply(0, 1);
    if (model.count() != 1 || model.entryInfo("1").isEmpty()) return 7;
    for (const auto& pair : {qMakePair(8, "1"), qMakePair(9, "2"), qMakePair(10, "3")}) {
        apply(0, 0, pair.first);
        if (model.data(model.index(0), CatalogModel::EntryIdRole).toString() != pair.second) return 8;
    }
    apply(0, 0, 11);
    if (model.data(model.index(0), CatalogModel::SourceIdRole).toString() != "freetp") return 9;
    filters.setFixOfferEntryIds({"0"});
    apply(0, 0, 0, 2);
    if (model.count() != 1 || model.data(model.index(0), CatalogModel::EntryIdRole).toString() != "0") return 10;
    entries[2].installKind = InstallKind::BundledFix;
    filters.invalidateTable();
    apply(0, 0, 0, 2);
    if (model.count() != 2) return 11;
    filters.clearFilters();
    QThreadPool::globalInstance()->waitForDone();
    return 0;
}
