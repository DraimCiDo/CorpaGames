import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root

    required property real scrollHeight
    signal openGameRequested(string gameId)
    readonly property var profiles: Core.platformFriends
    readonly property var profile: profiles.profile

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
