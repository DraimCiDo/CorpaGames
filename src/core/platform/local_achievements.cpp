#include "local_achievements.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace arachnel::core {
namespace {

QJsonDocument readFile(const QString& path)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly))
        return {};
    constexpr qint64 maxBytes = 2 * 1024 * 1024;
    const auto data = file.read(maxBytes + 1);
    return data.size() <= maxBytes ? QJsonDocument::fromJson(data) : QJsonDocument();
}

bool validId(const QString& id)
{
    return !id.trimmed().isEmpty() && id.size() <= 250
        && std::none_of(id.cbegin(), id.cend(), [](QChar ch) { return ch.category() == QChar::Other_Control; });
}

bool setFlag(const QJsonValue& value)
{
    return value.toBool() || value.toInt() == 1;
}

} // namespace

QVariantMap readLocalAchievements(const QStringList& definitions, const QStringList& progress,
                                  const QVariantMap& catalog)
{
    QHash<QString, QVariantMap> rows;
    for (const auto& value : catalog.value(QStringLiteral("achievements")).toList()) {
        const auto row = value.toMap();
        const auto id = row.value(QStringLiteral("id")).toString();
        if (validId(id))
            rows.insert(id, row);
    }

    for (const auto& path : definitions) {
        for (const auto& value : readFile(path).array()) {
            const auto entry = value.toObject();
            const auto id = entry.value(QStringLiteral("name")).toString();
            if (!validId(id))
                continue;
            auto& row = rows[id];
            row.insert(QStringLiteral("id"), id);
            row.insert(QStringLiteral("hidden"), row.value(QStringLiteral("hidden")).toBool() || setFlag(entry.value(QStringLiteral("hidden"))));
            if (row.value(QStringLiteral("name")).toString().isEmpty())
                row.insert(QStringLiteral("name"), entry.value(QStringLiteral("displayName")).toString().left(250));
            if (row.value(QStringLiteral("description")).toString().isEmpty())
                row.insert(QStringLiteral("description"), entry.value(QStringLiteral("description")).toString().left(2000));
        }
    }

    QHash<QString, qint64> earned;
    bool progressFound = false;
    const auto record = [&](const QString& id, const QJsonObject& item) {
        if (!validId(id) || !setFlag(item.value(QStringLiteral("earned"))))
            return;
        const auto time = qMax<qint64>(0, item.value(QStringLiteral("earned_time")).toInteger());
        const auto previous = earned.value(id);
        if (!previous || (time && time < previous))
            earned.insert(id, time);
    };
    for (const auto& path : progress) {
        const auto data = readFile(path);
        progressFound |= !data.isNull();
        if (data.isObject()) {
            const auto object = data.object();
            for (auto it = object.begin(); it != object.end(); ++it)
                record(it.key(), it.value().toObject());
        }
        for (const auto& value : data.array()) {
            const auto item = value.toObject();
            record(item.value(QStringLiteral("name")).toString(), item);
        }
    }
    for (auto it = earned.cbegin(); it != earned.cend(); ++it)
        rows[it.key()].insert(QStringLiteral("id"), it.key());

    const auto rarity = catalog.value(QStringLiteral("rarity")).toMap();
    int total = 0;
    QVariantList achievements;
    for (auto it = rows.begin(); it != rows.end(); ++it) {
        auto& row = it.value();
        const bool unlocked = earned.contains(it.key());
        const bool concealed = row.value(QStringLiteral("hidden")).toBool() && !unlocked;
        row.insert(QStringLiteral("unlocked"), unlocked);
        row.insert(QStringLiteral("concealed"), concealed);
        if (concealed) {
            row.remove(QStringLiteral("name"));
            row.remove(QStringLiteral("description"));
        } else {
            if (row.value(QStringLiteral("name")).toString().isEmpty())
                row.insert(QStringLiteral("name"), it.key());
            const auto score = rarity.value(it.key()).toMap();
            if (!score.isEmpty()) {
                row.insert(QStringLiteral("percent"), score.value(QStringLiteral("percent")));
                row.insert(QStringLiteral("points"), score.value(QStringLiteral("points")));
                if (unlocked)
                    total += score.value(QStringLiteral("points")).toInt();
            }
        }
        if (unlocked)
            row.insert(QStringLiteral("earnedAt"), earned.value(it.key()));
        achievements.append(row);
    }
    std::sort(achievements.begin(), achievements.end(), [](const QVariant& a, const QVariant& b) {
        const auto first = a.toMap();
        const auto second = b.toMap();
        const auto rank = [](const QVariantMap& row) {
            if (row.value(QStringLiteral("concealed")).toBool())
                return 102.0;
            return row.value(QStringLiteral("percent"), 101).toDouble();
        };
        const double left = rank(first);
        const double right = rank(second);
        return left == right ? first.value(QStringLiteral("id")).toString() < second.value(QStringLiteral("id")).toString()
                             : left < right;
    });
    auto ids = earned.keys();
    ids.sort();
    return {{QStringLiteral("achievements"), achievements}, {QStringLiteral("unlockedIds"), ids},
            {QStringLiteral("points"), total}, {QStringLiteral("progressFound"), progressFound}};
}

} // namespace arachnel::core
