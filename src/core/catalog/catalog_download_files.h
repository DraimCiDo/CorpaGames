#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

#include <optional>

namespace arachnel::core {

inline constexpr QLatin1String kDownloadFileFragment("corpagames-file=");

struct CatalogDownloadFile {
    QString name;
    qint64 size = -1;
    QByteArray sha256;
};

inline QString sanitizeDownloadFileName(QString name)
{
    static const QRegularExpression invalid(QStringLiteral(R"([<>:"/\\|?*\p{Cc}])"));
    static const QRegularExpression reserved(QStringLiteral(R"(^(CON|PRN|AUX|NUL|(?:COM|LPT)[1-9\x{00B9}\x{00B2}\x{00B3}])$)"));
    name.replace(invalid, QStringLiteral("_"));
    name = name.trimmed();
    while (name.endsWith(u'.') || name.endsWith(u' '))
        name.chop(1);
    if (reserved.match(name.section(u'.', 0, 0).trimmed().toUpper()).hasMatch())
        return {};
    return name;
}

inline bool isHttpDownloadUrl(const QUrl& url)
{
    return url.isValid() && !url.host().isEmpty()
        && (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"));
}

inline std::optional<CatalogDownloadFile> catalogDownloadFile(const QJsonObject& data)
{
    CatalogDownloadFile file;
    file.name = data.value(QStringLiteral("name")).toString();
    if (file.name.isEmpty() || sanitizeDownloadFileName(file.name) != file.name)
        return std::nullopt;
    if (data.contains(QStringLiteral("size"))) {
        const auto size = data.value(QStringLiteral("size"));
        bool ok = false;
        if (size.isString())
            file.size = size.toString().toLongLong(&ok);
        else if (size.isDouble() && size.toDouble() <= 9007199254740991.0) {
            file.size = size.toInteger(-1);
            ok = true;
        }
        if (!ok || file.size <= 0)
            return std::nullopt;
    }
    if (data.contains(QStringLiteral("sha256"))) {
        static const QRegularExpression hexadecimal(QStringLiteral("\\A[0-9a-fA-F]{64}\\z"));
        const auto hash = data.value(QStringLiteral("sha256")).toString();
        if (!hexadecimal.match(hash).hasMatch())
            return std::nullopt;
        file.sha256 = QByteArray::fromHex(hash.toLatin1());
    }
    return file;
}

inline bool hasCatalogDownloadFile(const QUrl& url)
{
    return url.fragment().startsWith(kDownloadFileFragment);
}

inline QJsonObject catalogDownloadFileMetadata(const QUrl& url)
{
    if (!hasCatalogDownloadFile(url))
        return {};
    const auto encoded = url.fragment().mid(kDownloadFileFragment.size()).toLatin1();
    const auto json = QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding
                                                      | QByteArray::AbortOnBase64DecodingErrors);
    return QJsonDocument::fromJson(json).object();
}

inline std::optional<CatalogDownloadFile> catalogDownloadFile(const QUrl& url)
{
    if (!hasCatalogDownloadFile(url))
        return CatalogDownloadFile{};
    return catalogDownloadFile(catalogDownloadFileMetadata(url));
}

inline std::optional<QStringList> catalogDownloadFiles(const QJsonObject& row)
{
    const auto field = QStringLiteral("downloadFiles");
    if (!row.contains(field))
        return std::nullopt;
    QStringList urls;
    for (const auto& value : row.value(field).toArray()) {
        const auto item = value.toObject();
        const QString url = item.value(QStringLiteral("url")).toString();
        const auto file = catalogDownloadFile(item);
        if (!isHttpDownloadUrl(QUrl(url)) || !file)
            return QStringList{};
        QJsonObject metadata{{QStringLiteral("name"), file->name}};
        if (file->size > 0)
            metadata.insert(QStringLiteral("size"), QString::number(file->size));
        if (!file->sha256.isEmpty())
            metadata.insert(QStringLiteral("sha256"), QString::fromLatin1(file->sha256.toHex()));
        const auto data = QJsonDocument(metadata).toJson(QJsonDocument::Compact)
                              .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        urls.append(url.section(u'#', 0, 0) + u'#' + kDownloadFileFragment + QString::fromLatin1(data));
    }
    return urls;
}

} // namespace arachnel::core
