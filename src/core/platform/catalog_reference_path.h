#pragma once

#include <QRegularExpression>
#include <QString>
#include <QUrl>

namespace arachnel::core {

inline QString catalogReferencePath(const QString& sourceId, const QString& externalId)
{
    static const QRegularExpression sourceNamespace(QStringLiteral("\\A[a-z][a-z0-9_-]{0,31}\\z"));
    if (!sourceNamespace.match(sourceId).hasMatch() || externalId.isEmpty() || externalId.size() > 200
        || externalId == QLatin1String(".") || externalId == QLatin1String(".."))
        return {};
    return QStringLiteral("/v1/catalog/references/%1/%2")
        .arg(sourceId, QString::fromLatin1(QUrl::toPercentEncoding(externalId)));
}

}
