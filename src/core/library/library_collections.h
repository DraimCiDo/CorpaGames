#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

namespace arachnel::core {

class LibraryCollections final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    using QObject::QObject;

    void load(const QString& path);
    QVariantList items() const;
    QString error() const { return m_error; }

    Q_INVOKABLE QString create(const QString& name, const QString& gameId = {});
    Q_INVOKABLE bool rename(const QString& id, const QString& name);
    Q_INVOKABLE bool remove(const QString& id);
    Q_INVOKABLE bool setMembership(const QString& id, const QString& gameId, bool member);

signals:
    void changed();

private:
    struct Collection {
        QString id;
        QString name;
        QStringList gameIds;
    };

    qsizetype indexOf(const QString& id) const;
    QString validName(const QString& name, const QString& ownId = {});
    bool write(QList<Collection> next);
    bool fail(const QString& message);

    QString m_path;
    QString m_error;
    QList<Collection> m_items;
    bool m_loaded = false;
};

}
