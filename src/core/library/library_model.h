#pragma once

#include "install_kind.h"

#include <QAbstractListModel>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace arachnel::core {

class LibraryFilter;

struct InstalledComponent {
    QString id;
    QString title;
    QString uploadDate;
    bool installed = false;
    /** Unlock for the game (steamidra lua). Off keeps files on disk. */
    bool enabled = true;
};

struct GameLaunchOption {
    QString id;
    QString title;
    QString executable;
    QString workingDirectory;
    QStringList arguments;
    QString type;
    bool isDefault = false;
};

struct LibraryGame {
    QString id;
    QString title;
    QString coverUrl;
    QString sourceId;
    QString sourceName;
    QString version;
    QString installPath;
    QString description;
    QString genres;
    QString sizeLabel;
    InstallKind installKind = InstallKind::PortableArchive;
    bool hasUpdate = false;
    bool autoUpdate = true;
    QString uploadDate;
    QString magnetUri;
    QString downloadPath;
    QString libraryId;
    QString lastPlayedAt;
    QString launchArgs;
    QString executableOverride;
    QString protonId;
    QString steamAppId;
    QString platformGameId;
    QVector<InstalledComponent> components;
    QString selectedLaunchOptionId;
    QVector<GameLaunchOption> launchOptions;

    bool isSteamImport() const { return sourceId == QLatin1String("steam-import"); }
    bool isLocalImport() const { return sourceId == QLatin1String("local-import") || isSteamImport(); }
};

class LibraryModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel* filtered READ filtered CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        GameIdRole = Qt::UserRole + 1,
        TitleRole,
        CoverUrlRole,
        SourceIdRole,
        SourceNameRole,
        VersionRole,
        InstallPathRole,
        DescriptionRole,
        GenresRole,
        SizeLabelRole,
        InstallKindRole,
        InstallKindLabelRole,
        HasUpdateRole,
        UploadDateRole,
        DownloadPathRole,
        LibraryIdRole,
        ComponentCountRole,
        InstalledComponentCountRole,
    };
    Q_ENUM(Role)

    explicit LibraryModel(QObject* parent = nullptr);

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_games.size(); }

    void setGames(QVector<LibraryGame> games);
    /** Prefer dataChanged over reset when ids/order match; falls back to setGames. */
    void setGamesIncremental(QVector<LibraryGame> games);
    // Surgical update — avoids beginResetModel() which can crash QML mid-click.
    bool replaceGame(const LibraryGame& game);
    const LibraryGame* gameById(const QString& id) const;
    Q_INVOKABLE QVariantMap gameAt(int row) const;
    Q_INVOKABLE QVariantMap mostRecentGame() const;
    Q_INVOKABLE QVariantMap gameInfo(const QString& id) const;
    Q_INVOKABLE int updateCount() const;
    Q_INVOKABLE QVariantList sourceOptions() const;
    Q_INVOKABLE QString entryForPlatformGame(const QString& platformId) const;
    QAbstractItemModel* filtered() const;
    Q_INVOKABLE void setFilters(const QString& query, const QString& sourceId, bool updatesOnly,
                                bool favoritesOnly, const QStringList& favorites,
                                bool collectionOnly, const QStringList& collection);

signals:
    void countChanged();
    void libraryChanged();

private:
    QVariantMap toMap(const LibraryGame& game) const;

    QVector<LibraryGame> m_games;
    LibraryFilter* m_filter;
};

} // namespace arachnel::core
