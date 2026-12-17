import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root
    anchors.fill: parent
    property string gameId: ""
    property var game: ({})
    property string selectedSource: ""
    property string selectedSourceName: ""
    readonly property bool running: Core.gameRunning && Core.runningGameId === gameId
    readonly property bool busy: running || !!Core.jobs.jobForEntry(gameId).inProgress
    signal openDetails(string gameId)
    signal requestUpdate(string gameId)
    signal manageCollections(string gameId)
    readonly property bool imported: game.sourceId === "local-import" || game.sourceId === "steam-import"

    function openForGame(id, position) {
        gameId = id
        game = Core.library.gameInfo(id)
        const point = root.mapFromItem(null, position.x, position.y)
        actions.popup(point.x, point.y)
    }

    MD.Menu {
        id: actions
        autoClose: true
        MD.MenuItem {
            text: root.running ? qsTr("Stop") : qsTr("Play")
            enabled: root.running || (Core.isEntryPlayable(root.gameId) && !root.busy)
            onTriggered: root.running ? Core.stopRunningGame() : Core.launchGame(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Details")
            onTriggered: root.openDetails(root.gameId)
        }
        MD.MenuItem {
            text: {
                void Core.settings.bookmarkedEntryIds
                return Core.settings.isBookmarked(root.gameId) ? qsTr("Remove from favorites") : qsTr("Add to favorites")
            }
            onTriggered: Core.settings.toggleBookmark(root.gameId, root.game.title || "",
                                                      root.game.coverUrl || "", root.game.sourceName || "")
        }
        MD.MenuItem {
            text: qsTr("Manage collections")
            onTriggered: root.manageCollections(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Game settings")
            onTriggered: settings.openForGame(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Update")
            enabled: !!root.game.hasUpdate && !root.busy
            onTriggered: root.requestUpdate(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Change source…")
            enabled: !root.busy && Core.installOffersForEntry(root.gameId).length > 1
            onTriggered: sources.openForEntry(root.gameId, root.game.title || "")
        }
        MD.MenuItem {
            text: qsTr("Open game folder")
            enabled: !!root.game.installPath
            onTriggered: Core.openGameFolder(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Create desktop shortcut")
            enabled: Core.isEntryPlayable(root.gameId)
            onTriggered: Core.createGameDesktopShortcut(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Add to Steam")
            enabled: Core.isEntryPlayable(root.gameId)
            onTriggered: Core.addGameToSteam(root.gameId)
        }
        MD.MenuItem {
            text: qsTr("Delete…")
            enabled: !root.busy
            onTriggered: { deleteFiles.checked = !root.imported; removeDialog.open() }
        }
    }

    GameSettingsSheet { id: settings }
    InstallSourceSheet {
        id: sources
        onSourceChosen: function(entryId, offerEntryId, sourceId, title) {
            root.selectedSource = sourceId
            root.selectedSourceName = sourceId
            for (const offer of offers)
                if (offer.sourceId === sourceId)
                    root.selectedSourceName = offer.sourceName || sourceId
            changeDialog.open()
        }
    }
    MD.Dialog {
        id: changeDialog
        title: qsTr("Change download source?")
        modal: true
        width: Math.min(440, root.width - 32)
        MD.Label {
            width: changeDialog.availableWidth
            text: qsTr("Reinstall %1 from %2? The game files will be replaced. Saves and multiplayer compatibility depend on the selected release.").arg(root.game.title || "").arg(root.selectedSourceName)
            wrapMode: Text.WordWrap
        }
        footer: MD.DialogButtonBox {
            MD.Button {
                text: qsTr("Cancel")
                onClicked: changeDialog.close()
            }
            MD.Button {
                text: qsTr("Reinstall")
                onClicked: { changeDialog.close(); Core.reinstallGameFromSource(root.gameId, root.selectedSource) }
            }
        }
    }
    MD.Dialog {
        id: removeDialog
        title: qsTr("Remove %1?").arg(root.game.title || "")
        modal: true
        width: Math.min(440, root.width - 32)
        ColumnLayout {
            width: removeDialog.availableWidth
            MD.Label {
                Layout.fillWidth: true
                text: root.imported ? qsTr("Remove the library entry and keep the game files.")
                                    : qsTr("Remove this game from your library. Deleting its files cannot be undone.")
                wrapMode: Text.WordWrap
            }
            MD.CheckBox { id: deleteFiles; visible: !root.imported; text: qsTr("Delete game files") }
        }
        footer: MD.DialogButtonBox {
            MD.Button { text: qsTr("Cancel"); onClicked: removeDialog.close() }
            MD.Button {
                text: qsTr("Remove")
                onClicked: { removeDialog.close(); Core.removeEntry(root.gameId, deleteFiles.checked) }
            }
        }
    }
}
