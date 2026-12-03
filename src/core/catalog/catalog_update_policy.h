#pragma once
#include "catalog_types.h"
#include "library_model.h"
#include <QDate>
#include <QDateTime>
#include <QRegularExpression>
#include <optional>

namespace arachnel::core {
inline std::optional<int> compareSourceVersions(QString remote, QString local)
{
    remote = remote.trimmed();
    local = local.trimmed();
    if (remote.isEmpty() || local.isEmpty())
        return std::nullopt;
    const auto rd = QDate::fromString(remote, Qt::ISODate);
    const auto ld = QDate::fromString(local, Qt::ISODate);
    if (rd.isValid() || ld.isValid()) {
        if (!rd.isValid() || !ld.isValid())
            return std::nullopt;
        return rd == ld ? 0 : (rd > ld ? 1 : -1);
    }
    static const QRegularExpression pattern(QStringLiteral("^(?:v|build\\s+)?(\\d+(?:\\.\\d+)*)$"), QRegularExpression::CaseInsensitiveOption);
    const auto rm = pattern.match(remote), lm = pattern.match(local);
    if (!rm.hasMatch() || !lm.hasMatch())
        return std::nullopt;
    const auto rp = rm.captured(1).split(QLatin1Char('.'));
    const auto lp = lm.captured(1).split(QLatin1Char('.'));
    // Build IDs and semantic versions are different numbering systems.
    if ((rp.size() == 1) != (lp.size() == 1))
        return std::nullopt;
    for (qsizetype i = 0; i < qMax(rp.size(), lp.size()); ++i) {
        const auto r = rp.value(i).toULongLong(), l = lp.value(i).toULongLong();
        if (r != l)
            return r > l ? 1 : -1;
    }
    return 0;
}
inline bool sourceUploadDateNewer(const QString& remote, const QString& local)
{
    if (remote.isEmpty() || local.isEmpty())
        return false;
    const auto r = QDateTime::fromString(remote, Qt::ISODate);
    const auto l = QDateTime::fromString(local, Qt::ISODate);
    if (r.isValid() && l.isValid())
        return r > l;
    const auto rd = QDate::fromString(remote.left(10), Qt::ISODate);
    const auto ld = QDate::fromString(local.left(10), Qt::ISODate);
    return rd.isValid() && ld.isValid() && rd > ld;
}
inline bool sourceReleaseIsNewer(const LibraryGame& local, const CatalogEntry& remote)
{
    if (!local.sourceId.isEmpty() && !remote.sourceId.isEmpty() && local.sourceId != remote.sourceId)
        return false;
    if (const auto version = compareSourceVersions(remote.version, local.version))
        return *version > 0;
    return sourceUploadDateNewer(remote.uploadDate, local.uploadDate);
}
}
