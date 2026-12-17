import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root

    required property var friends
    required property bool signedIn
    property string peerKey: ""
    property string peerName: ""
    readonly property string ownKey: Core.social.legacyPublicKey

    title: qsTr("Transfer %1").arg(peerName)
    modal: true

    function start(key, name) {
        friends.clearTransfer()
        peerKey = key
        peerName = name
        open()
    }

    onSignedInChanged: {
        if (!signedIn)
            close()
    }
    onClosed: {
        input.clear()
        if (!friends.busy)
            friends.clearTransfer()
    }

    ColumnLayout {
        width: root.availableWidth
        spacing: MD.Token.spacing.small

        MD.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Share the transfer code privately with this contact. They select you in Contacts by code and enter it while signed in. The code expires in 15 minutes.")
        }

        MD.Button {
            enabled: root.signedIn && !root.friends.busy
            text: qsTr("Create transfer code")
            onClicked: root.friends.issueTransfer(root.ownKey, root.peerKey)
        }

        AppTextField {
            Layout.fillWidth: true
            readOnly: true
            visible: text.length > 0
            text: root.friends.transferCode
            Accessible.name: qsTr("Your transfer code")
            selectByMouse: true
        }

        AppTextField {
            id: input
            Layout.fillWidth: true
            placeholderText: qsTr("Code from this contact")
            maximumLength: 24
            Accessible.name: placeholderText
        }

        MD.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.Wrap
            text: root.friends.error || root.friends.notice
            color: root.friends.error ? MD.Token.color.error : MD.Token.color.on_surface_variant
        }
    }

    footer: MD.DialogButtonBox {
        MD.Button {
            text: qsTr("Close")
            onClicked: root.close()
        }
        MD.Button {
            text: qsTr("Confirm transfer")
            enabled: root.signedIn && !root.friends.busy && /^[A-Za-z0-9_-]{24}$/.test(input.text)
            onClicked: root.friends.redeemTransfer(root.ownKey, root.peerKey, input.text)
        }
    }
}
