import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Flickable {
    id: root

    property int contentMargin: MD.Token.spacing.large
    property string draftDisplayName: Core.social.displayName
    property string draftRelayUrl: Core.social.relayBaseUrl
    readonly property var account: Core.account
    property bool registering: false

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
                visible: root.account && !root.account.signedIn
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
                            enabled: !!root.account && !root.account.busy && accountEmail.text.trim().length > 0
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
