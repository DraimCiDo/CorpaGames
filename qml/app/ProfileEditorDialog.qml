import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC
import QtQuick.Dialogs as NativeDialogs
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root
    required property real scrollHeight
    readonly property var account: Core.account
    property bool loadingDraft: true
    property var draftGenres: []
    property url avatarPath: ""
    property url coverPath: ""
    signal saved()
    title: qsTr("Edit profile")
    modal: true
    onOpened: {
        loadingDraft = true
        avatarPath = ""
        coverPath = ""
        removeAvatar.checked = false
        removeCover.checked = false
        nickname.text = account.displayName
        account.loadCustomization()
    }
    onClosed: {
        avatarPath = ""
        coverPath = ""
        summary.clear()
        nickname.clear()
    }
    Connections {
        target: root.account
        function onCustomizationChanged() {
            if (root.opened && root.loadingDraft && !root.account.customizationBusy && !root.account.customizationError) {
                const style = root.account.customization
                summary.text = style.summary || ""
                root.draftGenres = style.favoriteGenres || []
                theme.currentIndex = Math.max(0, ProfileAppearance.themes.findIndex(entry => entry.id === style.theme))
                showFriends.checked = !!style.showFriends
                root.loadingDraft = false
            }
        }
        function onCustomizationSaved() {
            if (root.opened) { root.saved(); root.close() }
        }
    }
    QQC.ScrollView {
        id: scroll
        width: root.availableWidth
        implicitHeight: Math.min(root.scrollHeight - 160, content.implicitHeight)
        height: implicitHeight
        contentWidth: availableWidth
        clip: true
        QQC.ScrollBar.horizontal.policy: QQC.ScrollBar.AlwaysOff
        ColumnLayout {
            id: content
            width: scroll.availableWidth
            spacing: MD.Token.spacing.medium
            MD.Label {
                Layout.fillWidth: true
                text: root.account.customizationError || root.account.error || (root.loadingDraft ? qsTr("Loading profile…") : "")
                visible: text.length > 0
                wrapMode: Text.WordWrap
            }
            MD.Label { text: qsTr("Nickname") }
            AppTextField { id: nickname; Layout.fillWidth: true; maximumLength: 128; Accessible.name: qsTr("Nickname") }
            MD.Button {
                text: qsTr("Save nickname")
                enabled: !root.account.busy && nickname.text.trim().length > 0
                onClicked: root.account.setDisplayName(nickname.text)
            }
            MD.Label { text: qsTr("About me") }
            QQC.TextArea {
                id: summary
                Layout.fillWidth: true
                Layout.preferredHeight: 110
                wrapMode: TextEdit.Wrap
                color: MD.Token.color.on_surface
                textFormat: TextEdit.PlainText
                Accessible.name: qsTr("About me")
                background: Rectangle { radius: 8; color: MD.Token.color.surface; border.color: MD.Token.color.outline }
            }
            MD.Label { text: qsTr("%1 / 500 characters").arg(Array.from(summary.text).length) }
            MD.Label { text: qsTr("Profile theme") }
            MD.ComboBox { id: theme; Layout.fillWidth: true; model: ProfileAppearance.themes.map(entry => entry.label) }
            MD.Label { text: qsTr("Favorite genres · up to six") }
            Flow {
                Layout.fillWidth: true
                Repeater {
                    model: ProfileAppearance.genres
                    MD.CheckBox {
                        required property var modelData
                        text: modelData.label
                        checked: root.draftGenres.includes(modelData.id)
                        enabled: checked || root.draftGenres.length < 6
                        onClicked: root.draftGenres = checked ? root.draftGenres.concat([modelData.id])
                            : root.draftGenres.filter(id => id !== modelData.id)
                    }
                }
            }
            MD.Label { text: qsTr("Avatar") }
            Image {
                Layout.preferredWidth: 96; Layout.preferredHeight: 96
                source: removeAvatar.checked ? "" : (root.avatarPath.toString() && !root.avatarPath.toString().toLowerCase().endsWith(".webp") ? root.avatarPath : root.account.customization.avatar || "")
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: 256; sourceSize.height: 256
                visible: source.toString().length > 0
            }
            MD.Button { text: qsTr("Choose avatar"); onClicked: { filePicker.cover = false; filePicker.open() } }
            MD.CheckBox { id: removeAvatar; text: qsTr("Remove avatar") }
            MD.Label { text: qsTr("Profile cover") }
            Image {
                Layout.fillWidth: true; Layout.preferredHeight: 110
                source: removeCover.checked ? "" : (root.coverPath.toString() && !root.coverPath.toString().toLowerCase().endsWith(".webp") ? root.coverPath : root.account.customization.cover || "")
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: 1280; sourceSize.height: 320
                visible: source.toString().length > 0
            }
            MD.Button { text: qsTr("Choose cover"); onClicked: { filePicker.cover = true; filePicker.open() } }
            MD.CheckBox { id: removeCover; text: qsTr("Remove cover") }
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("PNG, JPEG or WebP, up to 2 MiB each. Images are cropped to fit.")
                wrapMode: Text.WordWrap
            }
            MD.Label {
                Layout.fillWidth: true
                visible: root.avatarPath.toString().toLowerCase().endsWith(".webp") || root.coverPath.toString().toLowerCase().endsWith(".webp")
                text: qsTr("Image selected. Preview updates after saving.")
                wrapMode: Text.WordWrap
            }
            MD.CheckBox { id: showFriends; text: qsTr("Show friend count and public friend profiles") }
            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Appearance and favorite genres follow profile visibility. Time and activity use their separate privacy settings.")
                wrapMode: Text.WordWrap
            }
        }
    }
    NativeDialogs.FileDialog {
        id: filePicker
        property bool cover: false
        nameFilters: [qsTr("Images (*.png *.jpg *.jpeg *.webp)")]
        onAccepted: {
            if (cover) { root.coverPath = selectedFile; removeCover.checked = false }
            else { root.avatarPath = selectedFile; removeAvatar.checked = false }
        }
    }
    footer: MD.DialogButtonBox {
        MD.Button {
            text: qsTr("Save profile")
            enabled: !root.account.customizationBusy && !root.loadingDraft && Array.from(summary.text).length <= 500
            onClicked: root.account.saveCustomization({summary: summary.text, theme: ProfileAppearance.themes[theme.currentIndex].id,
                favoriteGenres: root.draftGenres, showFriends: showFriends.checked}, root.avatarPath, root.coverPath,
                removeAvatar.checked, removeCover.checked)
        }
        MD.Button { text: qsTr("Cancel"); onClicked: root.close() }
    }
}
