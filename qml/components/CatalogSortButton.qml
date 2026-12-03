import QtQuick
import QtQuick.Controls

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    property var sortOptions: []

    implicitWidth: btn.implicitWidth
    implicitHeight: btn.implicitHeight

    MD.Button {
        id: btn
        anchors.centerIn: parent
        mdState.type: MD.Enum.BtText
        icon.name: MD.Token.icon.sort
        text: {
            for (const option of root.sortOptions)
                if (option.mode === Core.catalog.sortMode)
                    return option.label
            return qsTr("Sort")
        }
        onClicked: sortMenu.open()

        MD.Menu {
            id: sortMenu
            y: parent.height
            autoClose: true

            Repeater {
                model: root.sortOptions

                MD.MenuItem {
                    required property var modelData
                    text: modelData.label
                    icon.name: modelData.mode === Core.catalog.sortMode ? MD.Token.icon.check : ""
                    onTriggered: {
                        Core.catalog.sortMode = modelData.mode
                        root.sortModeChosen(modelData.mode)
                    }
                }
            }
        }
    }

    signal sortModeChosen(int mode)
}
