import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC

import Arachnel.Core 1.0
import Qcm.Material as MD

DetailsSection {
    id: root

    required property string gameId
    required property int revision
    property int saveRevision: 0
    property string status: ""
    property string profileStatus: ""
    property real transferFraction: -1
    property var history: ({})
    readonly property var versions: (history.versions ?? []).map(version => {
        const date = new Date(version.createdAt)
        const time = isNaN(date.getTime()) ? "" : Qt.formatDateTime(date, Qt.locale(), Locale.ShortFormat)
        const badge = version.id === history.head ? qsTr("Current")
            : !version.published ? qsTr("Conflict") : qsTr("Previous")
        return { id: version.id, label: [time, version.device, badge].filter(Boolean).join(" · ") }
    })
    readonly property var save: {
        void revision
        void saveRevision
        void Core.account.signedIn
        return gameId.length ? Core.cloudSaveInfo(gameId) : ({})
    }
    readonly property string historyScope: save.scope ?? ""

    title: qsTr("Cloud saves")

    onGameIdChanged: {
        status = ""
        transferFraction = -1
        history = ({})
        restoreDialog.close()
        deleteDialog.close()
        selectDialog.close()
    }
    onHistoryScopeChanged: {
        status = ""
        transferFraction = -1
        history = ({})
        restoreDialog.close()
        deleteDialog.close()
        selectDialog.close()
    }

    Connections {
        target: Core.account
        function onStateChanged() {
            if (!Core.account.signedIn) {
                root.history = ({})
                restoreDialog.close()
                deleteDialog.close()
                selectDialog.close()
            }
        }
    }

    Connections {
        target: Core
        function onCloudSaveChanged(gameId, status) {
            if (root.gameId === gameId) {
                root.status = status
                root.transferFraction = -1
            }
            root.saveRevision++
        }
        function onCloudSaveTransferProgress(gameId, transferred, total) {
            if (root.gameId === gameId && Core.account.signedIn)
                root.transferFraction = total > 0 ? Math.min(1, transferred / total) : -1
        }
        function onCloudSaveHistoryChanged(gameId, history) {
            if (root.gameId === gameId && Core.account.signedIn)
                root.history = history
        }
        function onCloudSaveProfilesChanged(status) {
            root.profileStatus = status
            root.saveRevision++
        }
        function onLaunchSessionEnded(gameId, elapsedMs, suppressQuickExitLog) {
            if (root.gameId === gameId)
                root.saveRevision++
        }
    }

    MD.Label {
        Layout.fillWidth: true
        visible: root.profileStatus === "unavailable"
        wrapMode: Text.WordWrap
        text: qsTr("Save support could not be updated. Try again when a connection is available.")
    }

    MD.Button {
        visible: !!root.save.canRefresh
        enabled: !root.save.busy && !Core.gameRunning && root.profileStatus !== "loading"
        text: root.profileStatus === "loading" ? qsTr("Updating save support…") : qsTr("Refresh save support")
        onClicked: Core.refreshCloudSaveProfiles()
    }

    MD.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        text: !root.save.supported ? qsTr("This installation has no verified save profile.")
            : !Core.account.signedIn ? qsTr("Sign in to back up this game's saves.")
            : !root.save.ready && root.save.canRestore ? qsTr("There are no local saves yet. Choose a cloud version to restore.")
            : !root.save.ready ? qsTr("The save folder is unavailable. Play the game and check again.")
            : Core.gameRunning ? qsTr("Close the game before uploading or restoring its saves.")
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

    Flow {
        Layout.fillWidth: true
        visible: !!root.save.enabled && Core.account.signedIn
        spacing: 8
        MD.Button {
            enabled: !!root.save.ready && !root.save.busy && !Core.gameRunning
            text: root.save.canRestart ? qsTr("Back up after cloud reset") : qsTr("Upload saves")
            onClicked: Core.uploadCloudSave(root.gameId, !!root.save.canRestart)
        }
        MD.Button {
            enabled: !root.save.busy
            text: root.history.versions ? qsTr("Refresh versions") : qsTr("Show cloud versions")
            onClicked: Core.loadCloudSaveHistory(root.gameId)
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: !!root.save.enabled && Core.account.signedIn && root.versions.length > 0
        QQC.ComboBox {
            id: versionPicker
            Layout.fillWidth: true
            model: root.versions
            textRole: "label"
            valueRole: "id"
            Accessible.name: qsTr("Cloud save version")
        }
        MD.Button {
            text: qsTr("Restore locally")
            enabled: !!root.save.canRestore && !root.save.busy && !Core.gameRunning && !!versionPicker.currentValue
            onClicked: {
                restoreDialog.revisionId = versionPicker.currentValue
                restoreDialog.open()
            }
        }
    }

    MD.Dialog {
        id: restoreDialog
        property string revisionId: ""
        title: qsTr("Restore cloud saves?")
        modal: true
        width: Math.min(420, root.width)
        standardButtons: QQC.Dialog.Ok | QQC.Dialog.Cancel
        onAccepted: Core.restoreCloudSave(root.gameId, revisionId)
        MD.Label {
            width: parent.width
            wrapMode: Text.WordWrap
            text: qsTr("The selected version will replace local files covered by this profile. The launcher keeps the previous save folder on this device.")
        }
    }

    MD.Button {
        visible: !!root.save.enabled && Core.account.signedIn && root.versions.length > 0
        enabled: !!root.save.canRestore && !root.save.busy && !Core.gameRunning
            && !!root.history.head && !!versionPicker.currentValue && versionPicker.currentValue !== root.history.head
        text: qsTr("Use selected version for synchronization")
        onClicked: {
            selectDialog.revisionId = versionPicker.currentValue
            selectDialog.generation = root.history.generation ?? ""
            selectDialog.head = root.history.head
            selectDialog.open()
        }
    }

    MD.Dialog {
        id: selectDialog
        property string revisionId: ""
        property string generation: ""
        property string head: ""
        title: qsTr("Use this save version?")
        modal: true
        width: Math.min(420, root.width)
        standardButtons: QQC.Dialog.Ok | QQC.Dialog.Cancel
        onAccepted: Core.useCloudSaveVersion(root.gameId, revisionId, generation, head)
        MD.Label {
            width: parent.width
            wrapMode: Text.WordWrap
            text: qsTr("This makes a copy of the selected version current in the cloud and restores it on this device. Other cloud versions and a local backup remain available. Other devices will see the change before their next launch.")
        }
    }

    MD.Label {
        Layout.fillWidth: true
        visible: !!root.save.enabled && Core.account.signedIn && !!root.history.quota
        text: qsTr("%1 of %2 stored versions").arg(root.versions.length).arg(root.history.quota?.slotVersions ?? 0)
    }

    MD.Button {
        visible: !!root.save.enabled && Core.account.signedIn && root.versions.length > 0
        enabled: !root.save.busy && !!versionPicker.currentValue && versionPicker.currentValue !== root.history.head
        text: qsTr("Delete selected cloud version")
        onClicked: {
            deleteDialog.revisionId = versionPicker.currentValue
            deleteDialog.generation = root.history.generation ?? ""
            deleteDialog.open()
        }
    }

    MD.Dialog {
        id: deleteDialog
        property string revisionId: ""
        property string generation: ""
        title: qsTr("Delete this cloud version?")
        modal: true
        width: Math.min(420, root.width)
        standardButtons: QQC.Dialog.Ok | QQC.Dialog.Cancel
        onAccepted: Core.deleteCloudSaveVersion(root.gameId, revisionId, generation)
        MD.Label {
            width: parent.width
            wrapMode: Text.WordWrap
            text: qsTr("This removes the selected backup from cloud history and frees space for another version.")
        }
    }

    MD.Label {
        Layout.fillWidth: true
        visible: !!root.save.enabled && Core.account.signedIn
        wrapMode: Text.WordWrap
        text: root.save.paused ? qsTr("Automatic backup needs your attention. Review the cloud versions before continuing.")
            : root.save.pending ? qsTr("A backup is waiting. It will upload after the game closes and a connection is available.")
            : qsTr("Saves upload automatically after the game closes.")
    }

    MD.Label {
        Layout.fillWidth: true
        visible: Core.account.signedIn && (root.status === "uploading" || root.status === "downloading_save")
            && root.transferFraction >= 0
        text: qsTr("%1% transferred").arg(Math.floor(root.transferFraction * 100))
    }

    QQC.ProgressBar {
        Layout.fillWidth: true
        visible: Core.account.signedIn && (root.status === "uploading" || root.status === "downloading_save")
        indeterminate: root.transferFraction < 0
        value: Math.max(0, root.transferFraction)
        Accessible.name: qsTr("Cloud save transfer progress")
    }

    MD.Label {
        Layout.fillWidth: true
        visible: Core.account.signedIn && text.length > 0
        wrapMode: Text.WordWrap
        text: {
            switch (root.status) {
            case "capturing": return qsTr("Checking local saves…")
            case "uploading": return qsTr("Uploading saves…")
            case "deleting_version": return qsTr("Deleting the selected version…")
            case "selecting_version": return qsTr("Selecting the version for synchronization…")
            case "selection_conflict": return qsTr("Cloud saves changed. Refresh the versions and choose again.")
            case "selection_missing": return qsTr("The selected cloud version is no longer available. Refresh the versions.")
            case "selection_limit": return qsTr("Cloud history is full. Delete an older version and try again.")
            case "selection_failed": return qsTr("The cloud version could not be selected. Try again; an unacknowledged request will be retried safely.")
            case "settings_failed": return qsTr("Cloud synchronization settings could not be saved. Check that the launcher can write to its settings folder.")
            case "loading_history": return qsTr("Loading cloud versions…")
            case "checking_before_launch": return qsTr("Checking cloud saves before launch…")
            case "history_ready": return root.versions.length === 0 ? qsTr("There are no cloud versions yet.") : ""
            case "history_failed": return qsTr("Cloud versions could not be loaded.")
            case "downloading_save": return qsTr("Downloading the selected version…")
            case "applying_save": return qsTr("Restoring saves…")
            case "download_failed": return qsTr("The selected version could not be downloaded.")
            case "invalid_cloud_save": return qsTr("The downloaded save failed verification.")
            case "restore_failed": return qsTr("The save could not be restored.")
            case "recovery_pending": return qsTr("The local restore needs recovery before you can launch this game.")
            case "restored": return qsTr("Cloud saves restored.")
            case "restored_backup": return qsTr("Cloud saves restored. The previous folder was kept as a local backup.")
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
