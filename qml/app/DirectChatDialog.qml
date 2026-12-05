import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC

import Qcm.Material as MD

MD.Dialog {
    id: root

    required property var chat
    required property string ownerId
    property string peerName: ""
    property int previousIndex: 0

    modal: true
    title: peerName

    onClosed: {
        chat.close()
        composer.clear()
    }

    Connections {
        target: root.chat
        function onPageAdded(count, older) {
            messages.forceLayout()
            if (older)
                messages.positionViewAtIndex(root.previousIndex + count, ListView.Beginning)
            else
                messages.positionViewAtEnd()
        }
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: MD.Token.spacing.small

        MD.Button {
            visible: root.chat.hasOlder
            enabled: !root.chat.busy
            text: qsTr("Load earlier messages")
            mdState.type: MD.Enum.BtText
            onClicked: {
                root.previousIndex = Math.max(0, messages.indexAt(0, messages.contentY + 1))
                root.chat.loadOlder()
            }
        }

        ListView {
            id: messages
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(300, root.parent ? root.parent.height * 0.35 : 300)
            clip: true
            spacing: MD.Token.spacing.small
            model: root.chat.messages
            boundsBehavior: Flickable.StopAtBounds

            delegate: ColumnLayout {
                id: message
                required property var modelData
                width: messages.width
                spacing: MD.Token.spacing.extra_small

                RowLayout {
                    Layout.fillWidth: true
                    MD.Label {
                        Layout.fillWidth: true
                        text: message.modelData.senderId === root.ownerId ? qsTr("You") : root.peerName
                        textFormat: Text.PlainText
                        color: MD.Token.color.on_surface_variant
                        elide: Text.ElideRight
                    }
                    MD.Button {
                        id: reportButton
                        visible: message.modelData.senderId !== root.ownerId
                        enabled: !root.chat.busy
                        text: qsTr("Report")
                        mdState.type: MD.Enum.BtText
                        onClicked: reportMenu.popup(reportButton, 0, reportButton.height)

                        QQC.Menu {
                            id: reportMenu
                            QQC.MenuItem {
                                text: qsTr("Report harassment")
                                enabled: !root.chat.busy
                                onTriggered: root.chat.reportMessage(message.modelData.id, "harassment")
                            }
                            QQC.MenuItem {
                                text: qsTr("Report spam")
                                enabled: !root.chat.busy
                                onTriggered: root.chat.reportMessage(message.modelData.id, "spam")
                            }
                            QQC.MenuItem {
                                text: qsTr("Report for another reason")
                                enabled: !root.chat.busy
                                onTriggered: root.chat.reportMessage(message.modelData.id, "other")
                            }
                        }
                    }
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: message.modelData.body
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                }
            }

            MD.Label {
                anchors.centerIn: parent
                visible: messages.count === 0 && !root.chat.error
                text: root.chat.ready ? qsTr("No messages yet.") : qsTr("Loading messages…")
                color: MD.Token.color.on_surface_variant
            }
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !!root.chat.reportStatus
            text: root.chat.reportStatus
            wrapMode: Text.Wrap
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !!root.chat.error
            text: root.chat.error
            wrapMode: Text.Wrap
            color: MD.Token.color.error
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !!root.chat.pendingText && !root.chat.busy
            text: root.chat.pendingText
            textFormat: Text.PlainText
            maximumLineCount: 3
            elide: Text.ElideRight
            wrapMode: Text.Wrap
        }

        RowLayout {
            visible: !!root.chat.pendingText
            MD.Button {
                text: qsTr("Retry")
                enabled: !root.chat.busy
                onClicked: root.chat.retry()
            }
            MD.Button {
                text: qsTr("Discard")
                enabled: !root.chat.busy
                mdState.type: MD.Enum.BtText
                onClicked: root.chat.discard()
            }
        }

        AppTextField {
            id: composer
            Layout.fillWidth: true
            visible: !root.chat.pendingText
            enabled: root.chat.ready
            maximumLength: 2000
            Accessible.name: placeholderText
            placeholderText: qsTr("Write a message")
            onAccepted: root.sendMessage()
        }
    }

    function sendMessage() {
        if (chat.ready && !chat.busy && !chat.pendingText && composer.text.trim().length) {
            chat.send(composer.text)
            composer.clear()
        }
    }

    footer: MD.DialogButtonBox {
        MD.Button {
            text: qsTr("Close")
            onClicked: root.close()
        }
        MD.Button {
            text: qsTr("Send")
            visible: !root.chat.pendingText
            enabled: root.chat.ready && !root.chat.busy && composer.text.trim().length > 0
            onClicked: root.sendMessage()
        }
    }
}
