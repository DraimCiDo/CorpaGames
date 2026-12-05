import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

DetailsSection {
    id: root

    required property string appId
    readonly property string language: Core.settings.uiLanguage.startsWith("ru") ? "russian" : "english"
    property bool expanded: false
    property var catalog: ({})
    property int shown: 12
    readonly property var achievements: catalog.achievements ?? []

    title: qsTr("Steam achievements")
    visible: appId.length > 0

    function loadCatalog() {
        shown = 12
        catalog = expanded && appId.length && Core.steamAchievements
            ? Core.steamAchievements.load(appId, language) : ({})
    }

    onAppIdChanged: loadCatalog()
    onLanguageChanged: loadCatalog()
    onExpandedChanged: loadCatalog()

    Connections {
        target: Core.steamAchievements
        function onCatalogChanged(appId, language, catalog) {
            if (root.expanded && root.appId === appId && root.language === language)
                root.catalog = catalog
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
            case "unavailable": return qsTr("Steam achievements are temporarily unavailable")
            case "not_supported": return qsTr("Steam achievements are unavailable for this game")
            case "stale": return qsTr("Showing saved achievements")
            case "available": return root.achievements.length ? "" : qsTr("This game has no Steam achievements")
            default: return ""
            }
        }
        wrapMode: Text.WordWrap
        color: MD.Token.color.on_surface_variant
    }

    Repeater {
        model: root.expanded ? root.achievements.slice(0, root.shown) : []

        delegate: ColumnLayout {
            required property var modelData
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            MD.Label {
                Layout.fillWidth: true
                text: modelData.hidden ? qsTr("Hidden achievement") : modelData.name
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }

            MD.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: modelData.hidden ? "" : modelData.description
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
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
        visible: root.expanded && root.catalog.status === "unavailable"
        text: qsTr("Retry")
        mdState.type: MD.Enum.BtText
        onClicked: root.loadCatalog()
    }
}
