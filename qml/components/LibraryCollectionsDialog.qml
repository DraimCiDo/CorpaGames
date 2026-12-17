import QtQuick
import QtQuick.Layouts
import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root

    property string gameId: ""
    property string editingId: ""
    property string removingId: ""

    function openForGame(id) {
        gameId = id
        open()
    }

    title: gameId ? qsTr("Game collections") : qsTr("Collections")
    modal: true

    onClosed: {
        editingId = ""
        removingId = ""
        nameInput.clear()
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: MD.Token.spacing.small

        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(count * 50, 230)
            visible: count > 0
            clip: true
            model: Core.collections.items

            delegate: RowLayout {
                id: row
                required property var modelData
                width: ListView.view.width
                height: Math.max(50, implicitHeight)

                MD.CheckBox {
                    Layout.fillWidth: true
                    visible: !!root.gameId
                    text: row.modelData.name
                    checked: row.modelData.gameIds.indexOf(root.gameId) >= 0
                    onToggled: Core.collections.setMembership(row.modelData.id, root.gameId, checked)
                }

                MD.Label {
                    Layout.fillWidth: true
                    visible: !root.gameId
                    text: row.modelData.name
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                }

                MD.Button {
                    visible: !root.gameId
                    text: qsTr("Rename")
                    mdState.type: MD.Enum.BtText
                    onClicked: {
                        root.removingId = ""
                        root.editingId = row.modelData.id
                        nameInput.text = row.modelData.name
                        nameInput.forceActiveFocus()
                        nameInput.selectAll()
                    }
                }

                MD.Button {
                    visible: !root.gameId
                    text: qsTr("Remove")
                    mdState.type: MD.Enum.BtText
                    onClicked: root.removingId = row.modelData.id
                }
            }
        }

        RowLayout {
            visible: !!root.removingId
            Layout.fillWidth: true

            MD.Label {
                Layout.fillWidth: true
                text: qsTr("Remove this collection?")
                wrapMode: Text.Wrap
            }
            MD.Button {
                text: qsTr("Cancel")
                onClicked: root.removingId = ""
            }
            MD.Button {
                text: qsTr("Remove")
                onClicked: {
                    if (Core.collections.remove(root.removingId)) {
                        if (root.editingId === root.removingId) {
                            root.editingId = ""
                            nameInput.clear()
                        }
                        root.removingId = ""
                    }
                }
            }
        }

        AppTextField {
            id: nameInput
            Layout.fillWidth: true
            maximumLength: 64
            placeholderText: qsTr("Collection name")
            Accessible.name: placeholderText
            onAccepted: root.saveName()
        }

        MD.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: Core.collections.error
            color: MD.Token.color.error
            wrapMode: Text.Wrap
        }
    }

    function saveName() {
        if (!nameInput.text.trim())
            return
        if (editingId) {
            if (!Core.collections.rename(editingId, nameInput.text))
                return
            editingId = ""
        } else {
            const id = Core.collections.create(nameInput.text, gameId)
            if (!id)
                return
        }
        nameInput.clear()
    }

    footer: MD.DialogButtonBox {
        MD.Button {
            text: qsTr("Close")
            onClicked: root.close()
        }
        MD.Button {
            enabled: !!nameInput.text.trim()
            text: root.editingId ? qsTr("Save") : qsTr("Create collection")
            onClicked: root.saveName()
        }
    }
}
