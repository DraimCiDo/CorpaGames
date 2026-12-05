#pragma once

#include "catalog_download_files.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace arachnel::core {

inline constexpr QLatin1StringView catalogPatchCapability("catalog_overlay_patch");

struct CatalogPatch {
    QString baseVersion;
    QString targetVersion;
    QString baseFile;
    QByteArray baseSha256;
};

inline bool patchRelativePath(const QString& path)
{
    const auto parts = path.split(u'/');
    return std::all_of(parts.cbegin(), parts.cend(), [](const QString& name) {
        return !name.isEmpty() && sanitizeDownloadFileName(name) == name;
    });
}

inline std::optional<CatalogPatch> catalogPatch(const QJsonObject& data)
{
    CatalogPatch patch{data.value(QStringLiteral("baseVersion")).toString(),
                       data.value(QStringLiteral("targetVersion")).toString(),
                       data.value(QStringLiteral("baseFile")).toString(), {}};
    const QString sha = data.value(QStringLiteral("baseSha256")).toString();
    if (patch.baseVersion.isEmpty() || patch.targetVersion.isEmpty()
        || patch.baseVersion == patch.targetVersion || !patchRelativePath(patch.baseFile)
        || !QRegularExpression(QStringLiteral("\\A[0-9a-fA-F]{64}\\z")).match(sha).hasMatch())
        return std::nullopt;
    patch.baseSha256 = QByteArray::fromHex(sha.toLatin1());
    return patch;
}

inline std::optional<CatalogPatch> catalogPatch(const QUrl& url)
{
    return catalogPatch(catalogDownloadFileMetadata(url).value(QStringLiteral("patch")).toObject());
}

inline QStringList fullDistributionUrls(const QStringList& urls)
{
    QStringList result;
    for (const QString& url : urls) {
        if (!catalogDownloadFileMetadata(QUrl(url)).contains(QStringLiteral("patch")))
            result.append(url);
    }
    return result;
}

inline bool patchFileMatches(const QString& path, const QByteArray& expected)
{
    const QFileInfo info(path);
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return !expected.isEmpty() && info.isFile() && !info.isSymLink() && file.open(QIODevice::ReadOnly)
        && hash.addData(&file) && hash.result() == expected;
}

inline bool patchBaseMatches(const QString& root, const CatalogPatch& patch)
{
    if (root.isEmpty())
        return false;
    const QFileInfo base(QDir(root).filePath(patch.baseFile));
    const QString canonical = QDir(root).canonicalPath();
    return !canonical.isEmpty() && base.canonicalFilePath() == QDir(canonical).filePath(patch.baseFile)
        && patchFileMatches(base.filePath(), patch.baseSha256);
}

inline QStringList updateDistributionUrls(const QStringList& urls, const QString& currentVersion,
                                          const QString& targetVersion, const QString& installedPath)
{
    for (const QString& url : urls) {
        const auto patch = catalogPatch(QUrl(url));
        if (patch && patch->baseVersion == currentVersion && patch->targetVersion == targetVersion
            && patchBaseMatches(installedPath, *patch))
            return {url};
    }
    return fullDistributionUrls(urls);
}

inline void appendCatalogPatches(const QJsonObject& row, QStringList& urls)
{
    for (const auto& value : row.value(QStringLiteral("patches")).toArray()) {
        QJsonObject patch = value.toObject();
        patch.insert(QStringLiteral("targetVersion"), row.value(QStringLiteral("version")));
        const auto files = catalogDownloadFiles(patch);
        const auto info = catalogPatch(patch);
        if (!info || !files || files->size() != 1)
            continue;
        const QUrl url(files->first());
        const auto file = catalogDownloadFile(url);
        if (!file || file->sha256.isEmpty() || file->size <= 0
            || (!file->name.endsWith(u".zip", Qt::CaseInsensitive) && !file->name.endsWith(u".7z", Qt::CaseInsensitive)))
            continue;
        QJsonObject metadata = catalogDownloadFileMetadata(url);
        metadata.insert(QStringLiteral("patch"), QJsonObject{
            {QStringLiteral("baseVersion"), info->baseVersion}, {QStringLiteral("targetVersion"), info->targetVersion},
            {QStringLiteral("baseFile"), info->baseFile}, {QStringLiteral("baseSha256"), QString::fromLatin1(info->baseSha256.toHex())}});
        QUrl encoded(url);
        encoded.setFragment(kDownloadFileFragment + QString::fromLatin1(
            QJsonDocument(metadata).toJson(QJsonDocument::Compact)
                .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
        const QString candidate = encoded.toString(QUrl::FullyEncoded);
        if (!urls.contains(candidate))
            urls.append(candidate);
    }
}

} // namespace arachnel::core
