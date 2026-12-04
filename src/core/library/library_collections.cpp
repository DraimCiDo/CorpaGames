#include "library_collections.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace arachnel::core {

void LibraryCollections::load(const QString& path)
{
    m_path = path;
    m_items.clear();
    m_loaded = false;
    QFile file(path);
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) {
            fail(tr("Could not read the saved collections."));
            return;
        }
        const auto document = QJsonDocument::fromJson(file.readAll());
        if (!document.isArray()) {
            fail(tr("Could not read the saved collections."));
            return;
        }
        for (const auto& value : document.array()) {
            const auto row = value.toObject();
            const auto id = row.value("id").toString();
            const auto name = row.value("name").toString();
            if (QUuid(id).isNull() || name.trimmed().isEmpty() || indexOf(id) >= 0)
                continue;
            Collection collection{id, name, {}};
            for (const auto& member : row.value("gameIds").toArray()) {
                const auto game = member.toString();
                if (!game.isEmpty() && !collection.gameIds.contains(game))
                    collection.gameIds.append(game);
            }
            m_items.append(std::move(collection));
        }
    }
    m_loaded = true;
    m_error.clear();
    emit changed();
}

QVariantList LibraryCollections::items() const
{
    QVariantList list;
    for (const auto& collection : m_items)
        list.append(QVariantMap{{"id", collection.id}, {"name", collection.name}, {"gameIds", collection.gameIds}});
    return list;
}

qsizetype LibraryCollections::indexOf(const QString& id) const
{
    for (qsizetype i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).id == id)
            return i;
    }
    return -1;
}

QString LibraryCollections::validName(const QString& name, const QString& ownId)
{
    const QString clean = name.simplified().normalized(QString::NormalizationForm_C);
    if (clean.isEmpty() || clean.size() > 64) {
        fail(tr("Enter a collection name of 1–64 characters."));
        return {};
    }
    for (const auto& collection : m_items) {
        if (collection.id != ownId && collection.name.compare(clean, Qt::CaseInsensitive) == 0) {
            fail(tr("A collection with this name already exists."));
            return {};
        }
    }
    return clean;
}

QString LibraryCollections::create(const QString& name, const QString& gameId)
{
    const QString clean = validName(name);
    if (clean.isEmpty())
        return {};
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto next = m_items;
    next.append(Collection{id, clean, gameId.isEmpty() ? QStringList() : QStringList{gameId}});
    return write(std::move(next)) ? id : QString();
}

bool LibraryCollections::rename(const QString& id, const QString& name)
{
    const auto index = indexOf(id);
    if (index < 0)
        return fail(tr("Collection not found."));
    const auto clean = validName(name, id);
    if (clean.isEmpty())
        return false;
    auto next = m_items;
    next[index].name = clean;
    return write(std::move(next));
}

bool LibraryCollections::remove(const QString& id)
{
    const auto index = indexOf(id);
    if (index < 0)
        return fail(tr("Collection not found."));
    auto next = m_items;
    next.removeAt(index);
    return write(std::move(next));
}

bool LibraryCollections::setMembership(const QString& id, const QString& gameId, bool member)
{
    const auto index = indexOf(id);
    if (index < 0 || gameId.isEmpty())
        return fail(tr("Collection or game not found."));
    auto next = m_items;
    auto& games = next[index].gameIds;
    if (member && !games.contains(gameId))
        games.append(gameId);
    else if (!member)
        games.removeAll(gameId);
    return write(std::move(next));
}

bool LibraryCollections::write(QList<Collection> next)
{
    if (!m_loaded || !QDir().mkpath(QFileInfo(m_path).absolutePath()))
        return fail(tr("Could not save your collections."));
    QJsonArray rows;
    for (const auto& collection : next)
        rows.append(QJsonObject{{"id", collection.id}, {"name", collection.name},
                                {"gameIds", QJsonArray::fromStringList(collection.gameIds)}});

    QSaveFile file(m_path);
    const auto data = QJsonDocument(rows).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        return fail(tr("Could not save your collections."));
    m_items = std::move(next);
    m_error.clear();
    emit changed();
    return true;
}

bool LibraryCollections::fail(const QString& message)
{
    m_error = message;
    emit changed();
    return false;
}

}
