import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as QQC

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Dialog {
    id: root

    signal openGameRequested(string gameId)

    required property real scrollHeight
    readonly property var lobbies: Core.platformLobbies
    readonly property bool signedIn: Core.account.signedIn
    readonly property var room: lobbies.room
    readonly property bool inRoom: !!room.id
    readonly property bool ownsRoom: inRoom && room.ownerId === Core.account.profileId
    readonly property var localPlayer: (room.members ?? []).find(
        member => member.profileId === Core.account.profileId)
    readonly property var publicRooms: lobbies.publicRooms.filter(
        lobby => !lobbies.myRooms.some(joined => joined.id === lobby.id))
    readonly property var compatibleSetups: lobbies.compatibility.filter(
        entry => !inRoom || entry.mode === room.mode)
    readonly property var declaredModes: lobbies.declarations.filter(
        entry => !inRoom || entry.mode === room.mode)
    readonly property var invitableFriends: Core.platformFriends.contacts
        .filter(contact => contact.relation === "friend"
            && !(room.members ?? []).some(member => member.profileId === contact.profileId))
        .map(contact => ({
            id: contact.profileId,
            name: contact.displayName || qsTr("Player %1").arg(contact.profileId.slice(0, 8))
        }))

    modal: true
    title: inRoom ? (room.gameTitle || qsTr("Game lobby"))
                  : (lobbies.gameTitle || qsTr("Game lobbies"))

    function modeLabel(mode) {
        switch (mode) {
        case "online_multiplayer": return qsTr("Online multiplayer")
        case "online_coop": return qsTr("Online co-op")
        case "local_coop": return qsTr("Local co-op")
        case "lan": return qsTr("LAN")
        default: return qsTr("Game lobby")
        }
    }

    function compatibilityStatus(status) {
        switch (status) {
        case "manual": return qsTr("Manual connection verified")
        case "incompatible": return qsTr("This setup is incompatible")
        default: return qsTr("Verification pending")
        }
    }

    function installationStatus(status) {
        switch (status) {
        case "matched": return qsTr("Installed build verified")
        case "version": return qsTr("Installed version differs")
        case "runtime": return qsTr("Selected runtime differs")
        case "platform": return qsTr("Different operating system")
        case "missing": return qsTr("Required game file is missing")
        case "fingerprint": return qsTr("Game files differ from the tested build")
        default: return qsTr("This installation has not been verified")
        }
    }

    readonly property string chatRoomId: room.id || ""
    onChatRoomIdChanged: { chatInput.clear(); steamInvitation.clear() }

    onInRoomChanged: if (scroll.contentItem) scroll.contentItem.contentY = 0
    onOpened: {
        if (scroll.contentItem)
            scroll.contentItem.contentY = 0
        lobbies.setActive(true)
    }
    onClosed: {
        lobbies.setActive(false)
        invitation.clear()
        steamInvitation.clear()
    }

    Connections {
        target: root.lobbies
        function onShowRequested() { root.open() }
        function onMessageSent(body) {
            if (chatInput.text.trim() === body) chatInput.clear()
        }
    }

    QQC.ScrollView {
        id: scroll
        width: root.availableWidth
        implicitHeight: Math.min(root.scrollHeight, content.implicitHeight)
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
                visible: !root.signedIn
                wrapMode: Text.WordWrap
                text: qsTr("Sign in to your CorpaGames account to use lobbies.")
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.signedIn && text.length > 0
                wrapMode: Text.WordWrap
                text: root.lobbies.error
                color: MD.Token.color.error
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.signedIn && text.length > 0
                text: root.lobbies.notice
                wrapMode: Text.WordWrap
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.signedIn && !root.inRoom && root.lobbies.offerConnections.length > 0
                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Connection support for this catalog release")
                    typescale: MD.Token.typescale.title_medium
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.lobbies.offerConnections
                    MD.Label {
                        required property var modelData
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        wrapMode: Text.WordWrap
                        text: [root.modeLabel(modelData.mode), modelData.sourceId,
                               modelData.version || qsTr("Version not specified")].join(" · ") + "\n"
                            + (modelData.status === "manual"
                            ? qsTr("Connection instructions are published for this release. Check the installed build below.")
                            : modelData.status === "incompatible"
                            ? qsTr("The published setups for this release are marked incompatible. Review other editions below.")
                            : qsTr("This release has not been verified for this mode on your platform."))
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.signedIn && root.declaredModes.length > 0
                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Multiplayer announced by the publisher")
                    wrapMode: Text.WordWrap
                    typescale: MD.Token.typescale.title_medium
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Create a room to gather players. A verified connection setup is required to launch together.")
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.declaredModes
                    ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            text: [root.modeLabel(modelData.mode), modelData.edition, modelData.store, modelData.platform].join(" · ")
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            text: qsTr("Publisher: %1").arg(modelData.publisher)
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            text: modelData.crossplay ? qsTr("Publisher's crossplay statement: %1").arg(modelData.crossplay)
                                : qsTr("Crossplay is not specified in this source.")
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WrapAnywhere
                            text: modelData.evidenceUrl ?? ""
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: qsTr("Source recorded %1").arg(Qt.formatDateTime(new Date(modelData.recordedAt), Qt.locale(), Locale.ShortFormat))
                        }
                    }
                }
            }

            MD.Label {
                Layout.fillWidth: true
                visible: root.signedIn && (root.inRoom ? root.room.mode === "local_coop" : root.lobbies.modes.indexOf("local_coop") >= 0)
                wrapMode: Text.WordWrap
                text: qsTr("Local co-op requires playing on one device or using a Remote Play service supported by the game.")
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.signedIn && root.lobbies.compatibilityLoaded
                MD.Label {
                    text: qsTr("Connection compatibility")
                    typescale: MD.Token.typescale.title_medium
                }
                MD.Label {
                    visible: root.compatibleSetups.length === 0
                    Layout.fillWidth: true
                    text: qsTr("No tested connection setups have been published for this game.")
                    wrapMode: Text.WordWrap
                }
                MD.Label {
                    Layout.fillWidth: true
                    visible: root.inRoom && !root.room.setup
                    text: qsTr("The host needs to select a tested setup before launching together.")
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.compatibleSetups
                    ColumnLayout {
                        id: setup
                        required property var modelData
                        readonly property bool fitsRoom: {
                            root.room
                            return root.inRoom && root.lobbies.setupCompatible(setup.modelData.setupIndex)
                        }
                        Layout.fillWidth: true
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            text: [root.modeLabel(setup.modelData.mode), setup.modelData.edition,
                                   setup.modelData.store, setup.modelData.platform,
                                   setup.modelData.build, setup.modelData.runtime].join(" · ")
                        }
                        MD.Label {
                            text: root.compatibilityStatus(setup.modelData.status)
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            textFormat: Text.PlainText
                            text: setup.modelData.instructions ?? ""
                            wrapMode: Text.WrapAnywhere
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            visible: !!setup.modelData.testedAt
                            text: qsTr("Tested %1").arg(setup.modelData.testedAt
                                ? Qt.formatDateTime(new Date(setup.modelData.testedAt), Qt.locale(), Locale.ShortFormat) : "")
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: setup.modelData.evidenceUrl ?? ""
                            wrapMode: Text.WrapAnywhere
                        }
                        MD.Label {
                            visible: root.inRoom && setup.fitsRoom
                            text: qsTr("Compatible with the selected lobby setup")
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            visible: setup.modelData.status === "manual"
                                && (setup.modelData.localInstallations ?? []).length === 0
                                && !root.lobbies.checkingInstallations
                            text: qsTr("No matching installation was found in your library.")
                            wrapMode: Text.WordWrap
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            visible: root.inRoom && setup.fitsRoom && setup.modelData.adapter === "steam_lobby"
                                && !root.room.steamInvitation
                            text: qsTr("Waiting for the host's Steam lobby invitation.")
                            wrapMode: Text.WordWrap
                        }
                        MD.Button {
                            visible: root.ownsRoom && setup.modelData.status === "manual"
                            enabled: !root.lobbies.busy
                            text: qsTr("Use this setup for the lobby")
                            onClicked: root.lobbies.selectSetup(setup.modelData.setupIndex)
                        }
                        Repeater {
                            model: setup.modelData.localInstallations ?? []
                            ColumnLayout {
                                id: installation
                                required property var modelData
                                Layout.fillWidth: true
                                MD.Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: installation.modelData.title + " · "
                                        + root.installationStatus(installation.modelData.status)
                                    wrapMode: Text.WordWrap
                                }
                                MD.Button {
                                    visible: root.inRoom && setup.modelData.status === "manual"
                                    enabled: !root.lobbies.busy && !root.lobbies.checkingInstallations
                                        && installation.modelData.status === "matched" && setup.fitsRoom
                                        && (setup.modelData.adapter !== "steam_lobby" || !!root.room.steamInvitation)
                                    text: setup.modelData.adapter === "steam_lobby"
                                        ? qsTr("Join through Steam") : qsTr("Launch and connect manually")
                                    onClicked: root.lobbies.launchInstallation(setup.modelData.setupIndex,
                                        installation.modelData.id)
                                }
                            }
                        }
                    }
                }
                MD.Button {
                    enabled: !root.lobbies.checkingInstallations
                    text: root.lobbies.checkingInstallations ? qsTr("Checking installed files…")
                          : qsTr("Check installed builds")
                    onClicked: root.lobbies.refreshInstallations()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.signedIn && !root.inRoom
                spacing: MD.Token.spacing.medium

                MD.Label {
                    visible: root.lobbies.invitations.length > 0
                    text: qsTr("Lobby invitations")
                    typescale: MD.Token.typescale.title_medium
                }

                Repeater {
                    model: root.lobbies.invitations
                    RowLayout {
                        id: incoming
                        required property var modelData
                        Layout.fillWidth: true
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            text: qsTr("%1 invited you to %2")
                                .arg(incoming.modelData.senderName || qsTr("A friend")).arg(incoming.modelData.gameTitle)
                        }
                        MD.Button {
                            enabled: !root.lobbies.busy
                            text: qsTr("Accept")
                            onClicked: root.lobbies.respondToInvitation(incoming.modelData.id, true)
                        }
                        MD.Button {
                            enabled: !root.lobbies.busy
                            text: qsTr("Decline")
                            mdState.type: MD.Enum.BtText
                            onClicked: root.lobbies.respondToInvitation(incoming.modelData.id, false)
                        }
                    }
                }

                MD.Label {
                    Layout.fillWidth: true
                    visible: root.lobbies.gameTitle.length > 0
                    text: root.lobbies.modes.length > 0
                          ? qsTr("Create a lobby")
                          : root.lobbies.busy ? qsTr("Checking available game modes…")
                                              : qsTr("No lobby mode is configured for this game.")
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.lobbies.modes.length > 0

                    QQC.ComboBox {
                        id: gameMode
                        Layout.fillWidth: true
                        model: root.lobbies.modes.map(mode => ({ value: mode, label: root.modeLabel(mode) }))
                        textRole: "label"
                        valueRole: "value"
                        Accessible.name: qsTr("Game mode")
                    }
                    QQC.SpinBox {
                        id: seats
                        from: 2
                        to: 16
                        value: 4
                        Accessible.name: qsTr("Player limit")
                    }
                    QQC.CheckBox {
                        id: privateRoom
                        text: qsTr("Private")
                    }
                    MD.Button {
                        text: qsTr("Create")
                        enabled: !root.lobbies.busy && gameMode.currentIndex >= 0
                        onClicked: root.lobbies.createRoom(gameMode.currentValue, privateRoom.checked, seats.value)
                    }
                }

                MD.Label {
                    visible: root.publicRooms.length > 0
                    text: qsTr("Open lobbies")
                    typescale: MD.Token.typescale.title_medium
                }

                MD.Label {
                    visible: root.lobbies.modes.length > 0 && !root.lobbies.busy && root.publicRooms.length === 0
                    text: qsTr("No open lobbies for this game.")
                }

                Repeater {
                    model: root.publicRooms
                    RoomRow { joined: false }
                }

                MD.Label {
                    visible: root.lobbies.myRooms.length > 0
                    text: qsTr("My lobbies")
                    typescale: MD.Token.typescale.title_medium
                }

                Repeater {
                    model: root.lobbies.myRooms
                    RoomRow { joined: true }
                }

                RowLayout {
                    Layout.fillWidth: true
                    AppTextField {
                        id: invitation
                        Layout.fillWidth: true
                        placeholderText: qsTr("Paste an invitation")
                        Accessible.name: placeholderText
                        selectByMouse: true
                        maximumLength: 100
                        onAccepted: if (!root.lobbies.busy && text.trim().length) root.lobbies.joinInvitation(text)
                    }
                    MD.Button {
                        text: qsTr("Join")
                        enabled: !root.lobbies.busy && invitation.text.trim().length > 0
                        onClicked: root.lobbies.joinInvitation(invitation.text)
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: root.signedIn && root.inRoom
                spacing: MD.Token.spacing.medium

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("%1 · %2/%3 players").arg(root.modeLabel(root.room.mode))
                        .arg(root.room.memberCount ?? (root.room.members ?? []).length).arg(root.room.capacity ?? 0)
                    wrapMode: Text.WordWrap
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.ownsRoom && (!!root.room.steamInvitation
                        || root.compatibleSetups.some(entry => entry.adapter === "steam_lobby" && entry.status === "manual"))
                    MD.Label {
                        Layout.fillWidth: true
                        text: qsTr("For supported Steam games, paste the invitation from the game's Steam lobby.")
                        wrapMode: Text.WordWrap
                    }
                    AppTextField {
                        id: steamInvitation
                        Layout.fillWidth: true
                        placeholderText: "steam://joinlobby/…"
                        Accessible.name: qsTr("Steam lobby invitation")
                        maximumLength: 120
                        selectByMouse: true
                    }
                    MD.Button {
                        enabled: !root.lobbies.busy && steamInvitation.text.trim().length > 0
                        text: qsTr("Share Steam invitation")
                        onClicked: root.lobbies.setSteamInvitation(steamInvitation.text)
                    }
                    MD.Button {
                        visible: !!root.room.steamInvitation
                        enabled: !root.lobbies.busy
                        text: qsTr("Remove Steam invitation")
                        onClicked: root.lobbies.setSteamInvitation("")
                    }
                }

                MD.Label {
                    Layout.fillWidth: true
                    visible: !!root.room.steamInvitation
                    textFormat: Text.PlainText
                    text: root.room.steamInvitation ?? ""
                    wrapMode: Text.WrapAnywhere
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: MD.Token.spacing.small
                    MD.Button {
                        text: qsTr("Open game card")
                        onClicked: {
                            root.openGameRequested(root.room.gameId)
                            root.close()
                        }
                    }
                    MD.Button {
                        enabled: !root.lobbies.busy && !!root.localPlayer
                        text: root.localPlayer?.ready ? qsTr("Mark not ready") : qsTr("Mark ready")
                        onClicked: root.lobbies.setReady(!root.localPlayer.ready)
                    }
                    MD.Button {
                        visible: root.ownsRoom && root.room.visibility === "private"
                        enabled: !root.lobbies.busy
                        text: qsTr("Generate invitation")
                        onClicked: root.lobbies.issueInvitation()
                    }
                    MD.Button {
                        enabled: !root.lobbies.busy
                        text: root.ownsRoom ? qsTr("Close lobby") : qsTr("Leave lobby")
                        mdState.type: MD.Enum.BtText
                        onClicked: root.lobbies.leaveRoom()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.ownsRoom && root.invitableFriends.length > 0
                    QQC.ComboBox {
                        id: friendPicker
                        Layout.fillWidth: true
                        model: root.invitableFriends
                        textRole: "name"
                        valueRole: "id"
                        Accessible.name: qsTr("Friend to invite")
                    }
                    MD.Button {
                        text: qsTr("Invite friend")
                        enabled: !root.lobbies.busy && friendPicker.currentIndex >= 0
                        onClicked: root.lobbies.inviteFriend(friendPicker.currentValue)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.lobbies.invite.length > 0
                    AppTextField {
                        id: inviteCode
                        Layout.fillWidth: true
                        text: root.lobbies.invite
                        readOnly: true
                        selectByMouse: true
                        Accessible.name: qsTr("Lobby invitation")
                    }
                    MD.Button {
                        text: qsTr("Copy")
                        onClicked: {
                            inviteCode.selectAll()
                            inviteCode.copy()
                            inviteCode.deselect()
                        }
                    }
                }

                Repeater {
                    model: root.room.members ?? []
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            text: modelData.profileId === Core.account.profileId ? qsTr("You")
                                  : (modelData.displayName || qsTr("Player %1").arg(modelData.profileId.slice(0, 8)))
                        }
                        MD.Label {
                            visible: modelData.profileId === root.room.ownerId
                            text: qsTr("Host")
                        }
                        MD.Label {
                            text: modelData.ready ? qsTr("Ready") : qsTr("Not ready")
                        }
                    }
                }

                MD.Label { text: qsTr("Lobby chat") }
                MD.Label {
                    Layout.fillWidth: true
                    visible: !(root.room.messages ?? []).length
                    text: qsTr("Messages are available to room members until the lobby closes.")
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: root.room.messages ?? []
                    ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: MD.Token.spacing.small
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: modelData.senderId === Core.account.profileId ? qsTr("You")
                                : ((root.room.members ?? []).find(member => member.profileId === modelData.senderId)?.displayName
                                   || qsTr("Player %1").arg(modelData.senderId.slice(0, 8)))
                        }
                        MD.Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: modelData.body
                            wrapMode: Text.WrapAnywhere
                        }
                    }
                }
                QQC.TextArea {
                    id: chatInput
                    Layout.fillWidth: true
                    Layout.preferredHeight: 90
                    placeholderText: qsTr("Message to the lobby (up to 2000 characters)")
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    Accessible.name: qsTr("Lobby message")
                }
                MD.Button {
                    text: qsTr("Send message")
                    enabled: !root.lobbies.busy && chatInput.text.trim().length > 0 && chatInput.text.length <= 2000
                    onClicked: root.lobbies.sendMessage(chatInput.text)
                }
            }
        }
    }

    footer: MD.DialogButtonBox {
        MD.Button {
            visible: root.inRoom
            enabled: !root.lobbies.busy
            text: qsTr("Back to lobbies")
            onClicked: root.lobbies.backToRooms()
        }
        MD.Button {
            text: qsTr("Close")
            onClicked: root.close()
        }
    }

    component RoomRow: RowLayout {
        id: row
        required property var modelData
        required property bool joined
        Layout.fillWidth: true
        MD.Label {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: qsTr("%1 · %2 · %3/%4").arg(row.modelData.gameTitle || qsTr("Game lobby"))
                .arg(root.modeLabel(row.modelData.mode)).arg(row.modelData.memberCount).arg(row.modelData.capacity)
        }
        MD.Button {
            enabled: !root.lobbies.busy && (row.joined || row.modelData.memberCount < row.modelData.capacity)
            text: row.joined ? qsTr("Open") : qsTr("Join")
            onClicked: row.joined ? root.lobbies.showRoom(row.modelData.id) : root.lobbies.joinRoom(row.modelData.id)
        }
    }
}
