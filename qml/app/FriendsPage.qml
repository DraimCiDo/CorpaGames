import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    signal openGame(string gameId)
    signal openLibraryGame(string gameId)
    signal openSettings()

    property bool showLegacy: false
    readonly property bool serverConfigured: !!Core.account && Core.account.configured

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        MD.Button {
            visible: root.serverConfigured && root.showLegacy
            Layout.leftMargin: Appearance.pageMargin
            text: qsTr("Account friends")
            mdState.type: MD.Enum.BtText
            onClicked: root.showLegacy = false
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            sourceComponent: root.serverConfigured && !root.showLegacy ? platformPage : localPage
        }
    }

    Component {
        id: platformPage
        AccountFriendsPage {
            onOpenSettings: root.openSettings()
            onOpenLegacy: root.showLegacy = true
            onOpenGame: gameId => root.openLibraryGame(gameId)
        }
    }

    Component {
        id: localPage
        LegacyFriendsPage {
            onOpenGame: gameId => root.openGame(gameId)
            onOpenSettings: root.openSettings()
        }
    }
}
