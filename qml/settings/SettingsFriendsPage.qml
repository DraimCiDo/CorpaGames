import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Controls as QQC

import Arachnel.Core 1.0
import Qcm.Material as MD

Flickable {
    id: root

    property int contentMargin: MD.Token.spacing.large
    property string draftDisplayName: Core.social.displayName
    property string draftRelayUrl: Core.social.relayBaseUrl
    readonly property var account: Core.account
    property bool registering: false
    property bool recovering: false
    readonly property string settingsOwner: account ? account.profileId : ""
    onSettingsOwnerChanged: {
        if (accountPassword) accountPassword.clear()
        if (emailCode) emailCode.clear()
        if (resetCode) resetCode.clear()
        if (resetPassword) resetPassword.clear()
        if (resetEmail) resetEmail.clear()
        if (accountEmail) accountEmail.clear()
        root.recovering = false
        if (deleteAccountDialog) deleteAccountDialog.close()
        if (exportAccountDialog) exportAccountDialog.close()
        if (settingsOwner.length) Qt.callLater(() => root.account.refreshProviders())
    }

    Connections {
        target: root.account
        function onStateChanged() {
            if (!root.account.signedIn)
                accountNickname.clear()
        }
    }

    function saveIdentity() {
        const next = draftDisplayName.trim()
        if (next.length && next !== Core.social.displayName)
            Core.social.displayName = next
    }

    function saveRelay() {
        Core.social.relayBaseUrl = draftRelayUrl.trim()
        Core.refreshFriends()
    }

    Connections {
        target: Core.social
        function onIdentityChanged() {
            root.draftDisplayName = Core.social.displayName
        }
        function onRelayBaseUrlChanged() {
            root.draftRelayUrl = Core.social.relayBaseUrl
        }
    }

    contentWidth: width
    contentHeight: body.implicitHeight + MD.Token.spacing.extra_large
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    flickableDirection: Flickable.VerticalFlick

    Connections {
        target: root.account
        function onProviderUnlinked() { deleteAccountDialog.close() }
    }

    NativeDialogs.FileDialog {
        id: exportAccountDialog
        title: qsTr("Export account data")
        fileMode: NativeDialogs.FileDialog.SaveFile
        nameFilters: [qsTr("JSON Lines (*.jsonl)")]
        defaultSuffix: "jsonl"
        onAccepted: root.account.exportAccount(selectedFile)
    }

    MD.Dialog {
        id: deleteAccountDialog
        property string confirmedProfile: ""
        property var providerTarget: null
        width: Math.min(520, root.width - 40)
        title: providerTarget ? qsTr("Disconnect verified account") : qsTr("Delete CorpaGames account")
        modal: true
        closePolicy: root.account.securityBusy ? QQC.Popup.NoAutoClose : QQC.Popup.CloseOnEscape
        onOpened: {
            confirmedProfile = root.account.profileId
            deletionPassword.clear()
            deletionConfirmation.clear()
        }
        onClosed: {
            deletionPassword.clear()
            deletionConfirmation.clear()
        }
        ColumnLayout {
            width: deleteAccountDialog.availableWidth
            spacing: MD.Token.spacing.medium
            MD.Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                text: deleteAccountDialog.providerTarget
                    ? qsTr("Disconnect %1 account %2 from profile %3. New rewards from this provider will stop. Existing points and local achievements stay available.")
                        .arg(deleteAccountDialog.providerTarget.provider).arg(deleteAccountDialog.providerTarget.subject)
                        .arg(deleteAccountDialog.confirmedProfile)
                    : qsTr("Permanently delete profile %1, its messages, achievements and cloud saves. All devices will be signed out. Local game installations stay on this computer. Export your data first if you need a copy.")
                        .arg(deleteAccountDialog.confirmedProfile)
            }
            MD.Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                text: root.account ? root.account.securityError : ""
                visible: text.length > 0
                color: MD.Token.color.error
            }
            AppTextField {
                id: deletionPassword
                Layout.fillWidth: true
                placeholderText: qsTr("CorpaGames password")
                echoMode: TextInput.Password
                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                maximumLength: 128
            }
            AppTextField {
                id: deletionConfirmation
                Layout.fillWidth: true
                placeholderText: deleteAccountDialog.providerTarget ? qsTr("Type UNLINK to confirm") : qsTr("Type DELETE to confirm")
                maximumLength: 6
                inputMethodHints: Qt.ImhNoPredictiveText
            }
        }
        footer: MD.DialogButtonBox {
            MD.Button {
                text: qsTr("Cancel")
                enabled: !root.account.securityBusy
                onClicked: deleteAccountDialog.close()
            }
            MD.Button {
                text: deleteAccountDialog.providerTarget ? qsTr("Disconnect account") : qsTr("Permanently delete account")
                enabled: !root.account.securityBusy && deletionConfirmation.text === (deleteAccountDialog.providerTarget ? "UNLINK" : "DELETE") && deletionPassword.text.length >= 12
                onClicked: {
                    const provider = deleteAccountDialog.providerTarget
                    if (provider)
                        root.account.unlinkProvider(deleteAccountDialog.confirmedProfile, provider.provider, provider.subject, deletionPassword.text)
                    else
                        root.account.deleteAccount(deleteAccountDialog.confirmedProfile, deletionPassword.text)
                    deletionPassword.clear()
                }
            }
        }
    }

    SettingsColumn {
        id: body
        margin: root.contentMargin

        SettingsGroup {
            visible: !!root.account && root.account.configured
            title: qsTr("CorpaGames account")

            SettingsRow {
                visible: root.account && root.account.signedIn
                iconName: MD.Token.icon.person
                title: root.account ? root.account.displayName || qsTr("Signed in") : ""
                subtitle: root.account ? root.account.error || root.account.profileId : ""
                MD.Button {
                    text: qsTr("Sign out")
                    onClicked: root.account.signOut()
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn
                title: qsTr("Account nickname")
                below: ColumnLayout {
                    Layout.fillWidth: true
                    AppTextField {
                        id: accountNickname
                        Layout.fillWidth: true
                        placeholderText: root.account ? root.account.displayName : ""
                        Accessible.name: qsTr("New account nickname")
                        maximumLength: 128
                        onAccepted: {
                            if (root.account && !root.account.busy)
                                root.account.setDisplayName(text)
                        }
                    }
                    MD.Button {
                        text: qsTr("Save nickname")
                        enabled: !!root.account && !root.account.busy && accountNickname.text.trim().length > 0
                        onClicked: root.account.setDisplayName(accountNickname.text)
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn
                title: qsTr("Profile visibility")
                below: Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small

                    Repeater {
                        model: [
                            { value: "public", label: qsTr("Everyone") },
                            { value: "friends", label: qsTr("Friends only") },
                            { value: "private", label: qsTr("Hidden") }
                        ]

                        MD.Button {
                            required property var modelData
                            text: modelData.label
                            enabled: !!root.account && !root.account.busy
                            mdState.type: root.account && root.account.profileVisibility === modelData.value
                                ? MD.Enum.BtFilledTonal : MD.Enum.BtText
                            onClicked: root.account.setProfileVisibility(modelData.value)
                        }
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn && root.account.profileVisibility !== "private"
                title: qsTr("Profile link")
                subtitle: visible ? root.account.profileUrl.toString() : ""
                MD.Button {
                    text: qsTr("Open on website")
                    onClicked: Qt.openUrlExternally(root.account.profileUrl)
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn
                title: qsTr("Verified game accounts")
                subtitle: qsTr("Manage accounts verified for rewards. Disconnecting preserves existing points.")
                below: ColumnLayout {
                    Layout.fillWidth: true
                    MD.Button {
                        text: qsTr("Refresh verified accounts")
                        enabled: !!root.account && !root.account.securityBusy
                        onClicked: root.account.refreshProviders()
                    }
                    Repeater {
                        model: root.account ? root.account.providers : []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            MD.Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                text: modelData.provider + " · " + modelData.subject
                            }
                            MD.Button {
                                text: qsTr("Disconnect")
                                enabled: !!root.account && !root.account.securityBusy
                                onClicked: {
                                    deleteAccountDialog.providerTarget = modelData
                                    deleteAccountDialog.open()
                                }
                            }
                        }
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn
                title: qsTr("Account data")
                subtitle: root.account ? root.account.securityError || root.account.securityNotice : ""
                below: Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small
                    MD.Button {
                        text: qsTr("Export account data")
                        enabled: !!root.account && !root.account.securityBusy
                        onClicked: exportAccountDialog.open()
                    }
                    MD.Button {
                        text: qsTr("Delete account")
                        enabled: !!root.account && !root.account.securityBusy
                        mdState.type: MD.Enum.BtText
                        onClicked: { deleteAccountDialog.providerTarget = null; deleteAccountDialog.open() }
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn
                title: qsTr("Signed-in devices")
                subtitle: root.account ? root.account.devicesError : ""
                below: ColumnLayout {
                    Layout.fillWidth: true
                    RowLayout {
                        MD.Button {
                            text: qsTr("Refresh devices")
                            enabled: !!root.account && !root.account.devicesBusy
                            onClicked: root.account.refreshDevices()
                        }
                        MD.Button {
                            text: qsTr("Sign out other devices")
                            enabled: !!root.account && !root.account.devicesBusy
                            onClicked: root.account.revokeOtherDevices()
                        }
                    }
                    Repeater {
                        model: root.account ? root.account.devices : []
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            ColumnLayout {
                                Layout.fillWidth: true
                                MD.Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    wrapMode: Text.WordWrap
                                    text: modelData.deviceName + (modelData.current ? qsTr(" (this device)") : "")
                                }
                                MD.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Last active %1 · expires %2")
                                        .arg(new Date(modelData.lastUsedAt).toLocaleString())
                                        .arg(new Date(modelData.expiresAt).toLocaleString())
                                }
                            }
                            MD.Button {
                                text: qsTr("Sign out")
                                enabled: !!root.account && !root.account.devicesBusy
                                onClicked: root.account.revokeDevice(modelData.id)
                            }
                        }
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && root.account.signedIn
                title: root.account && root.account.emailVerified ? qsTr("Email confirmed") : qsTr("Confirm your email")
                subtitle: root.account ? root.account.securityError || root.account.securityNotice : ""
                below: ColumnLayout {
                    Layout.fillWidth: true
                    Flow {
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.small
                        MD.Button {
                            text: qsTr("Check email status")
                            enabled: !!root.account && !root.account.securityBusy
                            onClicked: root.account.refreshEmailStatus()
                        }
                        MD.Button {
                            visible: !!root.account && !root.account.emailVerified
                            text: qsTr("Send confirmation code")
                            enabled: !!root.account && !root.account.securityBusy
                            onClicked: root.account.requestEmailVerification()
                        }
                    }
                    AppTextField {
                        id: emailCode
                        visible: !!root.account && !root.account.emailVerified
                        Layout.fillWidth: true
                        placeholderText: qsTr("Code from the confirmation email")
                        maximumLength: 46
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                    }
                    MD.Button {
                        visible: !!root.account && !root.account.emailVerified
                        text: qsTr("Confirm email")
                        enabled: !!root.account && !root.account.securityBusy && emailCode.text.trim().length === 46
                        onClicked: {
                            root.account.confirmEmail(emailCode.text)
                            emailCode.clear()
                        }
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && !root.account.signedIn && root.recovering
                title: qsTr("Recover account")
                subtitle: root.account ? root.account.securityError || root.account.securityNotice : ""
                below: ColumnLayout {
                    Layout.fillWidth: true
                    AppTextField {
                        id: resetEmail
                        Layout.fillWidth: true
                        placeholderText: qsTr("Account email")
                        inputMethodHints: Qt.ImhEmailCharactersOnly
                        maximumLength: 254
                    }
                    MD.Button {
                        text: qsTr("Send password reset code")
                        enabled: !!root.account && !root.account.securityBusy && resetEmail.text.trim().length > 0
                        onClicked: root.account.requestPasswordReset(resetEmail.text)
                    }
                    AppTextField {
                        id: resetCode
                        Layout.fillWidth: true
                        placeholderText: qsTr("Code from the password reset email")
                        maximumLength: 46
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                    }
                    AppTextField {
                        id: resetPassword
                        Layout.fillWidth: true
                        placeholderText: qsTr("New password (12–128 characters)")
                        echoMode: TextInput.Password
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                        maximumLength: 128
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.small
                        MD.Button {
                            text: qsTr("Change password")
                            enabled: !!root.account && !root.account.securityBusy && resetCode.text.trim().length === 46
                                && resetPassword.text.length >= 12
                            onClicked: {
                                root.account.resetPassword(resetCode.text, resetPassword.text)
                                resetCode.clear()
                                resetPassword.clear()
                            }
                        }
                        MD.Button {
                            text: qsTr("Back to sign in")
                            enabled: !!root.account && !root.account.securityBusy
                            onClicked: {
                                resetCode.clear()
                                resetPassword.clear()
                                root.recovering = false
                            }
                        }
                    }
                }
            }

            SettingsRow {
                visible: !!root.account && !root.account.signedIn && !root.recovering && subtitle.length > 0
                title: qsTr("Account status")
                subtitle: root.account ? root.account.securityError || root.account.securityNotice : ""
            }

            SettingsRow {
                visible: root.account && !root.account.signedIn && !root.recovering
                title: root.registering ? qsTr("Create account") : qsTr("Sign in to CorpaGames")
                subtitle: root.account ? root.account.error : ""

                below: [
                    AppTextField {
                        id: accountName
                        visible: root.registering
                        Layout.fillWidth: true
                        placeholderText: qsTr("Display name")
                        maximumLength: 64
                    },
                    AppTextField {
                        id: accountEmail
                        Layout.fillWidth: true
                        placeholderText: qsTr("Email")
                        inputMethodHints: Qt.ImhEmailCharactersOnly
                        maximumLength: 254
                    },
                    AppTextField {
                        id: accountPassword
                        Layout.fillWidth: true
                        placeholderText: qsTr("Password")
                        echoMode: TextInput.Password
                        inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                        maximumLength: 128
                    },
                    RowLayout {
                        MD.Button {
                            text: root.registering ? qsTr("Register") : qsTr("Sign in")
                            enabled: !!root.account && !root.account.busy && !root.account.securityBusy && accountEmail.text.trim().length > 0
                                     && accountPassword.text.length >= 12
                            onClicked: {
                                const password = accountPassword.text
                                accountPassword.clear()
                                if (root.registering)
                                    root.account.registerAccount(accountEmail.text, password, accountName.text)
                                else
                                    root.account.signIn(accountEmail.text, password)
                            }
                        }
                        MD.Button {
                            text: root.registering ? qsTr("Back to sign in") : qsTr("Create account")
                            enabled: !!root.account && !root.account.busy
                            mdState.type: MD.Enum.BtText
                            onClicked: {
                                accountPassword.clear()
                                root.registering = !root.registering
                            }
                        }
                    },
                    MD.Button {
                        visible: !root.registering
                        text: qsTr("Forgot password?")
                        enabled: !!root.account && !root.account.busy && !root.account.securityBusy
                        mdState.type: MD.Enum.BtText
                        onClicked: {
                            accountPassword.clear()
                            resetEmail.text = accountEmail.text
                            root.recovering = true
                        }
                    }
                ]
            }
        }

        SettingsGroup {
            title: qsTr("Identity")
            description: qsTr("This name is shown in invites and presence.")

            SettingsRow {
                iconName: MD.Token.icon.person

                below: AppTextField {
                    Layout.fillWidth: true
                    text: root.draftDisplayName
                    placeholderText: qsTr("Display name")
                    onTextEdited: root.draftDisplayName = text
                    onEditingFinished: root.saveIdentity()
                }
            }

            SettingsRow {
                title: qsTr("Device ID: %1").arg(Core.social.deviceId)
                iconName: MD.Token.icon.devices
            }
        }

        SettingsGroup {
            title: qsTr("Relay")
            description: qsTr("Used for invites and presence.")

            SettingsRow {
                title: Core.social.relayStatus
                titleColor: Core.social.relayConnected ? MD.Token.color.on_surface : MD.Token.color.error
                iconName: Core.social.relayConnected ? MD.Token.icon.cloud_done : MD.Token.icon.cloud_off

                below: [
                    AppTextField {
                        Layout.fillWidth: true
                        text: root.draftRelayUrl
                        placeholderText: qsTr("Relay URL")
                        onTextEdited: root.draftRelayUrl = text
                        onEditingFinished: root.saveRelay()
                    },
                    RowLayout {
                        spacing: MD.Token.spacing.small

                        MD.Button {
                            text: qsTr("Save")
                            icon.name: MD.Token.icon.save
                            mdState.type: MD.Enum.BtFilledTonal
                            onClicked: root.saveRelay()
                        }

                        MD.Button {
                            text: qsTr("Refresh")
                            icon.name: MD.Token.icon.refresh
                            mdState.type: MD.Enum.BtText
                            onClicked: Core.refreshFriends()
                        }
                    }
                ]
            }
        }
    }
}
