import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

DetailsSection {
    id: root

    required property string gameId
    required property int revision
    property int saveRevision: 0
    property string status: ""
    readonly property var save: {
        void revision
        void saveRevision
        void Core.account.signedIn
        return gameId.length ? Core.cloudSaveInfo(gameId) : ({})
    }

    title: qsTr("Cloud saves")

    onGameIdChanged: status = ""

    Connections {
        target: Core
        function onCloudSaveChanged(gameId, status) {
            if (root.gameId === gameId)
                root.status = status
            root.saveRevision++
        }
        function onLaunchSessionEnded(gameId, elapsedMs, suppressQuickExitLog) {
            if (root.gameId === gameId)
                root.saveRevision++
        }
    }

    MD.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        text: !root.save.supported ? qsTr("This installation has no verified save profile.")
            : !Core.account.signedIn ? qsTr("Sign in to back up this game's saves.")
            : !root.save.ready ? qsTr("The save folder is unavailable. Play the game and check again.")
            : Core.gameRunning ? qsTr("Close the game before uploading its saves.")
            : ""
    }

    RowLayout {
        Layout.fillWidth: true
        visible: !!root.save.supported && Core.account.signedIn
        MD.Label {
            Layout.fillWidth: true
            text: qsTr("Allow cloud backup for this installation")
            wrapMode: Text.WordWrap
        }
        MD.Switch {
            enabled: !root.save.busy
            checked: !!root.save.enabled
            onToggled: Core.setCloudSaveEnabled(root.gameId, checked)
        }
    }

    MD.Button {
        visible: !!root.save.enabled && Core.account.signedIn
        enabled: !!root.save.ready && !root.save.busy && !Core.gameRunning
        text: root.save.canRestart ? qsTr("Back up after cloud reset") : qsTr("Upload saves")
        onClicked: Core.uploadCloudSave(root.gameId, !!root.save.canRestart)
    }

    MD.Label {
        Layout.fillWidth: true
        visible: Core.account.signedIn && text.length > 0
        wrapMode: Text.WordWrap
        text: {
            switch (root.status) {
            case "capturing": return qsTr("Checking local saves…")
            case "uploading": return qsTr("Uploading saves…")
            case "published": return qsTr("Cloud backup saved.")
            case "unchanged": return qsTr("The local saves match the last uploaded copy.")
            case "conflict_saved": return qsTr("Both versions are in the cloud. The previous current version is still active.")
            case "generation_changed": return qsTr("The cloud saves were reset. You can upload a new backup.")
            case "version_deleted": return qsTr("The previous cloud copy was deleted. Upload again to create a backup.")
            case "changed": return qsTr("The saves changed while they were being read. Try again after the game closes.")
            case "empty": return qsTr("No matching save files were found.")
            case "unsafe": return qsTr("The save folder contains an unsupported file or link.")
            case "limit": return qsTr("The backup exceeds the cloud save limits.")
            case "cancelled": return qsTr("The backup was cancelled because the game or account changed.")
            case "unavailable": return qsTr("The backup could not be uploaded. Try again.")
            default: return ""
            }
        }
    }
}
