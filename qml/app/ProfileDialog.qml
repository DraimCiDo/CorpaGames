import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root

    required property real scrollHeight
    signal openGameRequested(string gameId)
    signal editRequested()
    signal viewProfileRequested(string profileId)
    signal chatRequested(string profileId)
    readonly property var profiles: Core.platformFriends
    readonly property var profile: profiles.profile

    readonly property var style: profile.customization || ({})
    readonly property var theme: ProfileAppearance.theme(style.theme)
    readonly property var relationship: profile.relationship || ({relation: "none"})

    Connections {
        target: root.profiles
        function onChanged() { if (root.opened && !root.profiles.busy) root.profiles.refreshProfile() }
    }

    title: profile.displayName || qsTr("Profile")
    modal: true
    onClosed: profiles.closeProfile()

    function duration(milliseconds) {
        if (milliseconds < 60000) return qsTr("Less than a minute")
        if (milliseconds < 3600000) return qsTr("%1 min").arg(Math.floor(milliseconds / 60000))
        return qsTr("%1 h").arg((Math.max(0, milliseconds) / 3600000).toLocaleString(Qt.locale(), 'f', 1))
    }

    Flickable {
        width: root.availableWidth
        implicitHeight: Math.min(contentHeight, Math.max(100, root.scrollHeight - 160))
        height: implicitHeight
        contentWidth: width
        contentHeight: body.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        QQC.ScrollBar.vertical: QQC.ScrollBar {}

        ColumnLayout {
            id: body
            width: parent.width
            spacing: MD.Token.spacing.medium

            MD.Label {
                Layout.fillWidth: true
                visible: root.profiles.profileBusy || !!root.profiles.profileError
                text: root.profiles.profileError || qsTr("Loading profile…")
                wrapMode: Text.WordWrap
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: !!root.profile.profileId
                spacing: MD.Token.spacing.medium

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 220
                    radius: 12
                    color: root.theme.background
                    clip: true
                    Image {
                        anchors.fill: parent
                        source: root.style.cover || ""
                        fillMode: Image.PreserveAspectCrop
                        sourceSize.width: 1280; sourceSize.height: 320
                    }
                    Rectangle { anchors.fill: parent; color: "#770b111b" }
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 24
                        spacing: 20
                        Rectangle {
                            Layout.preferredWidth: 112; Layout.preferredHeight: 112
                            color: root.theme.background
                            radius: 12
                            border.color: root.theme.color
                            border.width: 3
                            Image {
                                anchors.fill: parent; anchors.margins: 4
                                source: root.style.avatar || ""
                                fillMode: Image.PreserveAspectCrop
                                sourceSize.width: 256; sourceSize.height: 256
                            }
                            MD.Label {
                                anchors.centerIn: parent
                                visible: !root.style.avatar
                                text: (root.profile.displayName || "?").slice(0, 1)
                                typescale: MD.Token.typescale.headline_large
                                color: root.theme.color
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            MD.Label { text: "CORPAGAMES COMMUNITY"; color: root.theme.color }
                            MD.Label {
                                Layout.fillWidth: true
                                text: root.profile.displayName || qsTr("Profile")
                                textFormat: Text.PlainText
                                typescale: MD.Token.typescale.headline_small
                                wrapMode: Text.WordWrap
                            }
                            MD.Label {
                                Layout.fillWidth: true
                                visible: !!root.profile.memberSince
                                text: qsTr("Member since %1").arg(Qt.formatDate(new Date(root.profile.memberSince || 0), Qt.locale(), Locale.ShortFormat))
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: !!root.profiles.error || !!root.profiles.notice
                    text: root.profiles.error || root.profiles.notice
                    wrapMode: Text.WordWrap
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small
                    MD.Button {
                        visible: root.relationship.relation === "none" && root.profile.profileId !== Core.account.profileId
                        text: qsTr("Add friend")
                        enabled: !root.profiles.busy
                        onClicked: root.profiles.change(root.profile.profileId, "request", "")
                    }
                    MD.Button {
                        visible: root.relationship.relation === "incoming"
                        text: qsTr("Accept request")
                        enabled: !root.profiles.busy
                        onClicked: root.profiles.change(root.profile.profileId, "accept", root.relationship.relationshipId)
                    }
                    MD.Button {
                        visible: ["outgoing", "friend"].includes(root.relationship.relation)
                        text: root.relationship.relation === "friend" ? qsTr("Remove friend") : qsTr("Cancel request")
                        enabled: !root.profiles.busy
                        onClicked: root.profiles.change(root.profile.profileId, "remove", root.relationship.relationshipId)
                    }
                    MD.Button {
                        visible: root.relationship.relation === "friend"
                        text: qsTr("Message")
                        onClicked: root.chatRequested(root.profile.profileId)
                    }
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: root.style.summary || qsTr("This player has not written a summary yet.")
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small
                    Repeater {
                        model: root.style.favoriteGenres || []
                        MD.Label {
                            required property string modelData
                            text: ProfileAppearance.genreName(modelData)
                            color: root.theme.color
                            padding: 6
                        }
                    }
                }
                AppTextField {
                    Layout.fillWidth: true
                    text: root.profile.profileId || ""
                    readOnly: true
                    Accessible.name: qsTr("Profile ID")
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: !!root.profile.activity
                    text: root.profile.activity?.game ? qsTr("Playing %1").arg(root.profile.activity.game.title)
                        : root.profile.activity?.online ? qsTr("Online") : qsTr("Offline")
                    wrapMode: Text.WordWrap
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: root.profile.playTimeMilliseconds !== undefined
                        ? qsTr("Total play time: %1").arg(root.duration(root.profile.playTimeMilliseconds))
                        : qsTr("Play time and game history are hidden.")
                    wrapMode: Text.WordWrap
                }
                AppTextField {
                    id: profileLink
                    Layout.fillWidth: true
                    text: root.profile.profileId ? root.profiles.profileUrl(root.profile.profileId).toString() : ""
                    readOnly: true
                    Accessible.name: qsTr("Profile link")
                }
                Flow {
                    Layout.fillWidth: true
                    MD.Button {
                        text: qsTr("Copy link")
                        onClicked: {
                            profileLink.selectAll()
                            profileLink.copy()
                            profileLink.deselect()
                        }
                    }
                    MD.Button {
                        text: qsTr("Open on website")
                        mdState.type: MD.Enum.BtText
                        onClicked: Qt.openUrlExternally(root.profiles.profileUrl(root.profile.profileId))
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: !!root.profile.social
                    MD.Label { text: qsTr("Friends · %1").arg(root.profile.social?.friendCount || 0); typescale: MD.Token.typescale.title_medium }
                    Flow {
                        Layout.fillWidth: true
                        Repeater {
                            model: root.profile.social?.friends || []
                            MD.Button {
                                required property var modelData
                                text: modelData.displayName || modelData.profileId
                                mdState.type: MD.Enum.BtText
                                onClicked: root.viewProfileRequested(modelData.profileId)
                            }
                        }
                    }
                }
                MD.Label {
                    visible: root.profile.games !== undefined
                    text: qsTr("Recent games")
                    typescale: MD.Token.typescale.title_medium
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: root.profile.games !== undefined && root.profile.games.length === 0
                    text: qsTr("No recorded games yet.")
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.profile.games || []
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        MD.Divider { Layout.fillWidth: true }
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: modelData.title
                            wrapMode: Text.WordWrap
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            text: root.duration(modelData.milliseconds) + " · "
                                + Qt.formatDateTime(new Date(modelData.lastPlayedAtMs), Qt.locale(), Locale.ShortFormat)
                            wrapMode: Text.WordWrap
                        }
                        MD.Button {
                            text: qsTr("Open game")
                            mdState.type: MD.Enum.BtText
                            onClicked: {
                                root.openGameRequested(modelData.gameId)
                                root.close()
                            }
                        }
                    }
                }
            }
        }
    }
    footer: MD.DialogButtonBox {
        MD.Button {
            visible: root.profile.profileId === Core.account.profileId
            text: qsTr("Edit profile")
            onClicked: root.editRequested()
        }
        MD.Button {
            text: qsTr("Refresh")
            enabled: !root.profiles.profileBusy
            onClicked: root.profiles.refreshProfile()
        }
        MD.Button {
            text: qsTr("Close")
            onClicked: root.close()
        }
    }
}
