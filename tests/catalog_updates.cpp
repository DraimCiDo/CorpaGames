#include "catalog_update_policy.h"
#include "plugin_catalog_json.h"
#include <QCoreApplication>
#include <cstdio>
using namespace arachnel::core;
int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    LibraryGame local;
    local.id = "igruha-23112";
    local.sourceId = "igruha";
    local.version = "Build 25041023";
    local.uploadDate = "2026-12-03T12:02:50+02:00";
    CatalogEntry remote;
    remote.id = local.id;
    remote.sourceId = local.sourceId;
    remote.uploadDate = local.uploadDate;
    if (sourceReleaseIsNewer(local, remote)) return 1;
    const auto json = serializePluginCatalogJson({remote});
    const auto rows = parsePluginCatalogJson(json, "igruha");
    if (rows.size() != 1 || !rows.first().version.isEmpty()) return 2;
    remote.version = "2026-12-03";
    if (sourceReleaseIsNewer(local, remote)) return 3;
    remote.version = "Build 25041024";
    if (!sourceReleaseIsNewer(local, remote)) return 4;
    remote.version = "Build 25041022";
    remote.uploadDate = "2026-12-04T12:02:50+02:00";
    if (sourceReleaseIsNewer(local, remote)) return 5;
    remote.version = local.version;
    if (sourceReleaseIsNewer(local, remote)) return 6;
    remote.version = "Build 25041024";
    remote.sourceId = "online-fix";
    if (sourceReleaseIsNewer(local, remote)) return 7;
    local.version = "1.9.9";
    remote.sourceId = local.sourceId;
    remote.version = "1.10.0";
    if (!sourceReleaseIsNewer(local, remote)) return 8;
    remote.version = "1.9.8";
    if (sourceReleaseIsNewer(local, remote)) return 9;
    remote.version.clear();
    remote.uploadDate = "2026-12-03T10:02:50Z";
    if (sourceReleaseIsNewer(local, remote)) return 10;
    remote.uploadDate = "2026-12-04T10:02:50Z";
    if (!sourceReleaseIsNewer(local, remote)) return 11;
    local.version = "500";
    remote.version = "499";
    if (sourceReleaseIsNewer(local, remote)) return 12;
    remote.version = "501";
    if (!sourceReleaseIsNewer(local, remote)) return 13;
    local.version = "Latest";
    remote.version = "Latest";
    remote.uploadDate = "2026-12-04T10:02:50Z";
    if (!sourceReleaseIsNewer(local, remote)) return 14;
    std::puts("Source update policy and unknown-version JSON round-trip passed");
    return 0;
}
