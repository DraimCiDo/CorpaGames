import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Flickable {
    id: root

    signal openSettings()
    signal openLegacy()
    signal openGame(string gameId)

    readonly property var friends: Core.platformFriends
    readonly property bool signedIn: !!Core.account && Core.account.signedIn
    property int libraryRevision: 0
    readonly property int pageMargin: Appearance.pageMargin

    contentWidth: width
    contentHeight: body.implicitHeight + pageMargin * 2
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    onSignedInChanged: {
        if (!signedIn) {
            profileSearch.clear()
            blockDialog.close()
            reportDialog.close()
            chatDialog.close()
            profileDialog.close()
            profileEditor.close()
        }
    }

    Connections {
        target: Core.library
        function onLibraryChanged() { root.libraryRevision++ }
    }

    function openReport(profileId) {
        reportDialog.profileId = profileId
        reportDialog.open()
    }

    function openProfile(profileId) {
        friends.openProfile(profileId)
        profileDialog.open()
    }

    function contactStatus(contact) {
        if (contact.relation === "incoming") return qsTr("Incoming request")
        if (contact.relation === "outgoing") return qsTr("Request sent")
        if (contact.relation === "blocked") return qsTr("Blocked")
        const activity = friends.loaded ? contact.activity : null
        if (!activity) return qsTr("Friend")
        if (!activity.online) return qsTr("Offline")
        return activity.game ? qsTr("Playing %1").arg(activity.game.title) : qsTr("Online")
    }

    ColumnLayout {
        id: body
        width: Math.max(0, root.width - root.pageMargin * 2)
        x: root.pageMargin
        y: root.pageMargin
        spacing: MD.Token.spacing.medium

        DisplayTitle { text: qsTr("Friends") }

        RowLayout {
            MD.Button {
                text: qsTr("Contacts by code")
                mdState.type: MD.Enum.BtText
                onClicked: root.openLegacy()
            }
            MD.Button {
                visible: root.signedIn
                text: qsTr("My profile")
                onClicked: root.openProfile(Core.account.profileId)
            }
            MD.Button {
                visible: root.signedIn
                text: Core.platformLobbies.invitations.length
                    ? qsTr("Game lobbies (%1)").arg(Core.platformLobbies.invitations.length)
                    : qsTr("Game lobbies")
                onClicked: Core.platformLobbies.openPersonal()
            }
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !root.signedIn
            text: qsTr("Sign in to find friends by nickname, profile ID or link.")
            wrapMode: Text.WordWrap
        }

        MD.Button {
            visible: !root.signedIn
            text: qsTr("Open account settings")
            onClicked: root.openSettings()
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.medium
            visible: root.signedIn

            AppTextField {
                Layout.fillWidth: true
                Accessible.name: qsTr("Your profile ID")
                text: root.signedIn ? Core.account.profileId : ""
                readOnly: true
            }

            AppTextField {
                id: profileSearch
                Layout.fillWidth: true
                Accessible.name: placeholderText
                placeholderText: qsTr("Friend's nickname, profile ID or link")
                maximumLength: 255
                onAccepted: {
                    if (text.trim().length && !root.friends.busy)
                        root.friends.lookup(text)
                }
            }

            MD.Button {
                text: qsTr("Find profile")
                enabled: !root.friends.busy && profileSearch.text.trim().length > 0
                onClicked: root.friends.lookup(profileSearch.text)
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.friends.error.length > 0 || root.friends.notice.length > 0
                text: root.friends.error || root.friends.notice
                wrapMode: Text.WordWrap
                color: root.friends.error ? MD.Token.color.error : MD.Token.color.on_surface_variant
            }

            Repeater {
                model: root.signedIn ? root.friends.searchResults : []

                delegate: ColumnLayout {
                    id: result
                    required property var modelData
                    Layout.fillWidth: true

                    MD.Divider { Layout.fillWidth: true }
                    MD.Label {
                        Layout.fillWidth: true
                        text: result.modelData.displayName || result.modelData.profileId
                        elide: Text.ElideRight
                    }
                    MD.Label {
                        Layout.fillWidth: true
                        text: result.modelData.profileId
                        typescale: MD.Token.typescale.body_small
                        color: MD.Token.color.on_surface_variant
                        elide: Text.ElideRight
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.extra_small
                        MD.Button {
                            text: qsTr("Send request")
                            enabled: !root.friends.busy
                            onClicked: root.friends.change(result.modelData.profileId, "request", "")
                        }
                        MD.Button {
                            text: qsTr("Open profile")
                            mdState.type: MD.Enum.BtText
                            onClicked: root.openProfile(result.modelData.profileId)
                        }
                        MD.Button {
                            text: qsTr("Report profile")
                            mdState.type: MD.Enum.BtText
                            enabled: !root.friends.busy
                            onClicked: root.openReport(result.modelData.profileId)
                        }
                    }
                }
            }

            MD.Label {
                Layout.fillWidth: true
                visible: !root.friends.loaded || root.friends.contacts.length === 0
                text: root.friends.loaded ? qsTr("No contacts or requests yet.")
                                          : root.friends.busy ? qsTr("Loading contacts…")
                                                              : qsTr("Contacts are temporarily unavailable.")
                wrapMode: Text.WordWrap
                color: MD.Token.color.on_surface_variant
            }

            Repeater {
                model: root.signedIn ? root.friends.contacts : []

                delegate: ColumnLayout {
                    id: entry
                    required property var modelData
                    readonly property string relation: modelData.relation
                    readonly property string activityEntry: {
                        void root.libraryRevision
                        return root.friends.loaded
                            ? Core.library.entryForPlatformGame(modelData.activity?.game?.id ?? "") : ""
                    }

                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.extra_small

                    MD.Divider { Layout.fillWidth: true }

                    MD.Label {
                        Layout.fillWidth: true
                        text: entry.modelData.displayName || entry.modelData.profileId
                        typescale: MD.Token.typescale.title_medium
                        elide: Text.ElideRight
                    }

                    MD.Label {
                        Layout.fillWidth: true
                        text: root.contactStatus(entry.modelData)
                        typescale: MD.Token.typescale.body_medium
                        color: MD.Token.color.on_surface_variant
                        wrapMode: Text.WordWrap
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.extra_small

                        MD.Button {
                            visible: entry.relation === "incoming"
                            enabled: !root.friends.busy
                            text: qsTr("Accept")
                            onClicked: root.friends.change(entry.modelData.profileId, "accept", entry.modelData.relationshipId)
                        }

                        MD.Button {
                            visible: entry.relation === "friend"
                            text: entry.modelData.unreadMessages > 0
                                ? qsTr("Message (%1)").arg(entry.modelData.unreadMessages)
                                : qsTr("Message")
                            onClicked: {
                                root.friends.openChat(entry.modelData.profileId)
                                if (root.friends.chat.peer === entry.modelData.profileId) {
                                    chatDialog.peerName = entry.modelData.displayName || entry.modelData.profileId
                                    chatDialog.open()
                                }
                            }
                        }

                        MD.Button {
                            visible: entry.relation !== "blocked"
                            enabled: !root.friends.busy
                            text: entry.relation === "incoming" ? qsTr("Decline")
                                : entry.relation === "outgoing" ? qsTr("Cancel request") : qsTr("Remove friend")
                            mdState.type: MD.Enum.BtText
                            onClicked: root.friends.change(entry.modelData.profileId, "remove", entry.modelData.relationshipId)
                        }

                        MD.Button {
                            visible: (entry.modelData.canViewProfile ?? entry.modelData.publicProfile) && entry.relation !== "blocked"
                            text: qsTr("Open profile")
                            mdState.type: MD.Enum.BtText
                            onClicked: root.openProfile(entry.modelData.profileId)
                        }

                        MD.Button {
                            visible: !!entry.activityEntry
                            text: qsTr("Open game")
                            mdState.type: MD.Enum.BtText
                            onClicked: root.openGame(entry.activityEntry)
                        }

                        MD.Button {
                            text: qsTr("Report profile")
                            enabled: !root.friends.busy
                            mdState.type: MD.Enum.BtText
                            onClicked: root.openReport(entry.modelData.profileId)
                        }

                        MD.Button {
                            enabled: !root.friends.busy
                            text: entry.relation === "blocked" ? qsTr("Unblock") : qsTr("Block")
                            mdState.type: MD.Enum.BtText
                            onClicked: {
                                if (entry.relation === "blocked") {
                                    root.friends.change(entry.modelData.profileId, "unblock", "")
                                } else {
                                    blockDialog.profileId = entry.modelData.profileId
                                    blockDialog.open()
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    ProfileDialog {
        id: profileDialog
        width: Math.min(900, root.width - 32)
        scrollHeight: root.height - 32
        onOpenGameRequested: gameId => root.openGame(gameId)
        onEditRequested: { profileDialog.close(); profileEditor.open() }
        onViewProfileRequested: profileId => root.friends.openProfile(profileId)
        onChatRequested: profileId => {
            root.friends.openChat(profileId)
            if (root.friends.chat.peer === profileId) {
                chatDialog.peerName = root.friends.profile.displayName || profileId
                profileDialog.close()
                chatDialog.open()
            } else {
                root.friends.refresh()
            }
        }
    }

    ProfileEditorDialog {
        id: profileEditor
        width: Math.min(700, root.width - 32)
        scrollHeight: root.height - 32
        onSaved: root.openProfile(Core.account.profileId)
    }

    DirectChatDialog {
        id: chatDialog
        chat: root.friends.chat
        ownerId: root.signedIn ? Core.account.profileId : ""
        width: Math.min(600, root.width - 32)
    }

    Component.onDestruction: {
        if (root.friends)
            root.friends.chat.close()
        if (root.friends)
            root.friends.closeProfile()
    }

    MD.Dialog {
        id: reportDialog
        property string profileId: ""
        title: qsTr("Report profile")
        modal: true
        width: Math.min(440, root.width - 32)

        ColumnLayout {
            width: reportDialog.availableWidth
            Repeater {
                model: [
                    { value: "harassment", label: qsTr("Harassment") },
                    { value: "spam", label: qsTr("Spam") },
                    { value: "other", label: qsTr("Other reason") }
                ]

                MD.Button {
                    required property var modelData
                    Layout.fillWidth: true
                    text: modelData.label
                    enabled: root.signedIn && !root.friends.busy
                    onClicked: {
                        root.friends.reportProfile(reportDialog.profileId, modelData.value)
                        reportDialog.close()
                    }
                }
            }
        }

        footer: MD.DialogButtonBox {
            MD.Button {
                text: qsTr("Cancel")
                onClicked: reportDialog.close()
            }
        }
    }

    MD.Dialog {
        id: blockDialog
        property string profileId: ""
        title: qsTr("Block this profile?")
        modal: true
        width: Math.min(440, root.width - 32)

        MD.Label {
            width: blockDialog.availableWidth
            text: qsTr("Blocking removes the contact and prevents new requests and messages.")
            wrapMode: Text.WordWrap
        }
        footer: MD.DialogButtonBox {
            MD.Button {
                text: qsTr("Cancel")
                onClicked: blockDialog.close()
            }
            MD.Button {
                text: qsTr("Block")
                enabled: root.signedIn && !root.friends.busy
                onClicked: {
                    root.friends.change(blockDialog.profileId, "block", "")
                    blockDialog.close()
                }
            }
        }
    }
}
