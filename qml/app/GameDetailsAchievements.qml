import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC

import Arachnel.Core 1.0
import Qcm.Material as MD

DetailsSection {
    id: root

    required property string appId
    required property string gameId
    readonly property string language: Core.settings.uiLanguage.startsWith("ru") ? "russian" : "english"
    property bool expanded: false
    property var catalog: ({})
    property int progressRevision: 0
    property bool comparing: false
    property bool comparisonBusy: false
    property var comparison: ({})
    property int shown: 12
    readonly property var progress: {
        void progressRevision
        return expanded ? Core.localAchievements(gameId, appId, catalog) : ({})
    }
    readonly property var achievements: progress.achievements ?? []
    readonly property var friends: comparison.friends ?? []
    readonly property var friend: friends[friendPicker.currentIndex] ?? null

    title: qsTr("Achievements")
    visible: appId.length > 0

    function loadCatalog() {
        shown = 12
        progressRevision++
        catalog = expanded && appId.length && Core.steamAchievements
            ? Core.steamAchievements.load(appId, language) : ({})
    }

    onAppIdChanged: loadCatalog()
    onLanguageChanged: loadCatalog()
    onExpandedChanged: loadCatalog()
    onGameIdChanged: {
        comparing = false
        comparisonBusy = false
        comparison = ({})
    }

    Connections {
        target: Core.steamAchievements
        function onCatalogChanged(appId, language, catalog) {
            if (root.expanded && root.appId === appId && root.language === language)
                root.catalog = catalog
        }
        function onComparisonChanged(appId, comparison) {
            if (root.appId !== appId || !root.comparing)
                return
            root.comparison = comparison.status === "unavailable"
                ? Object.assign({}, root.comparison, comparison) : comparison
            root.comparisonBusy = false
        }
    }

    Connections {
        target: Core
        function onLaunchSessionEnded(gameId, elapsedMs, suppressQuickExitLog) {
            if (root.expanded && root.gameId === gameId)
                root.progressRevision++
        }
    }

    Timer {
        interval: 5000
        repeat: true
        running: root.expanded && root.visible && Core.runningGameId === root.gameId && Core.gameRunning
        onTriggered: root.progressRevision++
    }

    Connections {
        target: Core.account
        function onStateChanged() {
            if (!Core.account.signedIn) {
                root.comparing = false
                root.comparisonBusy = false
                root.comparison = ({})
            }
        }
    }

    MD.Button {
        text: root.expanded ? qsTr("Hide achievements") : qsTr("Show achievements")
        mdState.type: MD.Enum.BtText
        onClicked: root.expanded = !root.expanded
    }

    MD.Label {
        Layout.fillWidth: true
        visible: root.expanded && text.length > 0
        text: {
            switch (root.catalog.status) {
            case "loading": return qsTr("Loading achievements…")
            case "unavailable":
            case "not_supported": return root.achievements.length ? "" : qsTr("Achievements are unavailable for this installation")
            case "stale": return qsTr("Showing saved achievements")
            case "available": return root.achievements.length ? "" : qsTr("This game has no Steam achievements")
            default: return ""
            }
        }
        wrapMode: Text.WordWrap
        color: MD.Token.color.on_surface_variant
    }

    MD.Label {
        Layout.fillWidth: true
        visible: root.expanded && !!root.progress.progressFound
        text: qsTr("%1 opened · %2 local points").arg((root.progress.unlockedIds ?? []).length).arg(root.progress.points ?? 0)
        wrapMode: Text.WordWrap
    }

    Repeater {
        model: root.expanded ? root.achievements.slice(0, root.shown) : []

        delegate: ColumnLayout {
            required property var modelData
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            MD.Label {
                Layout.fillWidth: true
                text: modelData.concealed ? qsTr("Hidden achievement") : modelData.name
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }

            MD.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: modelData.description ?? ""
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: MD.Token.color.on_surface_variant
            }

            MD.Label {
                Layout.fillWidth: true
                visible: !modelData.concealed && text.length > 0
                text: {
                    const bits = []
                    if (modelData.unlocked)
                        bits.push(qsTr("Opened locally"))
                    if (modelData.percent !== undefined)
                        bits.push(qsTr("%1% of players · %2 points").arg(Number(modelData.percent).toLocaleString(Qt.locale(), 'f', 2)).arg(modelData.points))
                    if (root.friend && root.friend.unlockedIds.includes(modelData.id))
                        bits.push(qsTr("Opened by friend"))
                    return bits.join(" · ")
                }
                wrapMode: Text.WordWrap
                color: MD.Token.color.on_surface_variant
            }
        }
    }

    MD.Button {
        visible: root.expanded && root.achievements.length > root.shown
        text: qsTr("Show more")
        mdState.type: MD.Enum.BtText
        onClicked: root.shown += 12
    }

    MD.Button {
        visible: root.expanded
        text: qsTr("Refresh achievements")
        mdState.type: MD.Enum.BtText
        onClicked: root.loadCatalog()
    }

    MD.Button {
        visible: root.expanded && !!Core.account?.signedIn
        enabled: !root.comparisonBusy
        text: qsTr("Compare with friends")
        mdState.type: MD.Enum.BtText
        onClicked: {
            root.comparing = true
            root.comparisonBusy = true
            Core.steamAchievements.compare(root.appId)
        }
    }

    QQC.ComboBox {
        id: friendPicker
        Layout.fillWidth: true
        visible: root.expanded && root.comparing && root.friends.length > 0
        model: root.friends.map(row => row.displayName || row.profileId)
    }

    MD.Label {
        visible: root.expanded && root.comparing && text.length > 0
        Layout.fillWidth: true
        text: {
            if (root.comparisonBusy)
                return qsTr("Loading comparison…")
            if (root.comparison.status === "unavailable")
                return qsTr("Comparison is temporarily unavailable")
            if (root.friend)
                return qsTr("Friend opened %1 achievements locally").arg(root.friend.unlockedIds.length)
            return qsTr("No friends have shared achievements for this game")
        }
        wrapMode: Text.WordWrap
    }

    MD.Button {
        visible: root.expanded && root.comparing && !!Core.account?.signedIn
            && !!root.progress.progressFound
        enabled: !root.comparisonBusy
        text: root.comparison.shared ? qsTr("Update shared progress") : qsTr("Share local progress with friends")
        mdState.type: MD.Enum.BtText
        onClicked: {
            root.comparisonBusy = true
            Core.steamAchievements.share(root.appId, root.progress.unlockedIds, true)
        }
    }

    MD.Button {
        visible: root.expanded && root.comparing && !!root.comparison.shared
        enabled: !root.comparisonBusy
        text: qsTr("Stop sharing progress")
        mdState.type: MD.Enum.BtText
        onClicked: {
            root.comparisonBusy = true
            Core.steamAchievements.share(root.appId, [], false)
        }
    }
}
