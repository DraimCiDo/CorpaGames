#pragma once

#include "library_model.h"

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVector>

namespace arachnel::core {

class LibraryStore : public QObject
{
    Q_OBJECT

public:
    explicit LibraryStore(QObject* parent = nullptr);
    ~LibraryStore() override;

    QVector<LibraryGame> games() const { return m_games; }
    void setGames(QVector<LibraryGame> games);

    const LibraryGame* gameById(const QString& id) const;
    void upsertGame(const LibraryGame& game);
    bool commitInstalledGame(const LibraryGame& game);
    bool commitPortableReplacement(const LibraryGame& game, const QString& receipt);
    QString portableReplacementReceipt(const QString& gameId) const;
    void removeGame(const QString& id);
    QString importLocalExecutable(const QString& path);
    int importSteamLibraries(const QStringList& libraries);

    void load();
    /** Marks the library dirty; the file is written shortly after (coalesces bursts of changes). */
    void save();
    /** Write now if there are unsaved changes (also runs on quit and from the destructor). */
    void flush();

signals:
    void gamesChanged();

private:
    bool write(const QVector<LibraryGame>& games, const QHash<QString, QString>& receipts);
    bool commitGame(const LibraryGame& game, const QString& receipt);

    QVector<LibraryGame> m_games;
    QHash<QString, QString> m_portableReplacementReceipts;
    QTimer m_saveTimer;
    bool m_dirty = false;
};

} // namespace arachnel::core
