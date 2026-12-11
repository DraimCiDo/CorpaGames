# Library domain

This domain owns the local installed-game library and configured storage roots.
It is the source of truth for entries persisted across application restarts.

## Main types

- `LibraryStore` persists `LibraryGame` records.
- `LibraryModel` exposes games, components and a filtered view to QML.
- `LibraryCollections` stores named collections with stable IDs in `collections.json`.
- `StorageLibrary` and `StorageLibraryModel` represent library locations.
- `LibraryController` performs user-facing library operations.
- `LibraryMaintenanceService` restores and reconciles persisted state.
- `GameUpdateService` compares local entries with current catalog entries.

An install service commits an installed result here only after the plugin has
provided an install path. Controllers notify the façade to synchronize the QML
model rather than allowing QML to mutate stores directly.

## Boundaries

Remote records and feed loading belong to `catalog/`; job lifecycle belongs to
`jobs/`; install policy belongs to `install/`. A source plugin determines
source-specific update rules, while `GameUpdateService` coordinates the common
library-facing flow.

Keep filesystem persistence and QML model synchronization separate.

Search in the library matches titles, genres and source names. Source,
favorites, updates and collection filters can be combined. Manage collections
from the library or a game card. Collections, including empty ones, are
available offline.

Import an existing game from the library by choosing its executable. The
launcher records the path and keeps the original files in place. Imported
entries use the regular native or configured Proton launch path. Removing the
entry preserves the original files. Use game settings to update the executable
path if the game has moved.
