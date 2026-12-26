import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 780
    height: 540
    minimumWidth: 520
    minimumHeight: 400
    visible: true
    title: qsTr("Beam")
    color: "#0e0e10"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool dragHover: false
    readonly property int cardRadius: Math.min(theme.radius, 8)
    readonly property int badgeRadius: Math.min(theme.radius, 4)

    // Keyboard-first shortcuts
    Shortcut { sequence: "?"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: Qt.quit() }
    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        onActivated: {
            if (win.helpVisible) win.helpVisible = false
            else if (backend.transferState === "completed" || backend.transferState === "failed") backend.dismissTransfer()
            else Qt.quit()
        }
    }
    Shortcut { sequence: "J"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: backend.selectedIndex = Math.min(backend.peers.count - 1, backend.selectedIndex + 1) }
    Shortcut { sequence: "Down"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: backend.selectedIndex = Math.min(backend.peers.count - 1, backend.selectedIndex + 1) }
    Shortcut { sequence: "K"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: backend.selectedIndex = Math.max(0, backend.selectedIndex - 1) }
    Shortcut { sequence: "Up"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: backend.selectedIndex = Math.max(0, backend.selectedIndex - 1) }
    Shortcut { sequence: "Return"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible && backend.hasSelectedPeer; onActivated: backend.pickAndSendFiles() }
    Shortcut { sequence: "V"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible && backend.hasSelectedPeer; onActivated: backend.sendClipboardToSelected() }
    Shortcut { sequence: "R"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: backend.rescan() }
    Shortcut { sequence: "Space"; context: Qt.ApplicationShortcut; enabled: !win.helpVisible; onActivated: backend.receiving = !backend.receiving }
    Shortcut { sequence: "A"; context: Qt.ApplicationShortcut; enabled: backend.transferState === "incoming_pending"; onActivated: backend.acceptIncoming() }
    Shortcut { sequence: "D"; context: Qt.ApplicationShortcut; enabled: backend.transferState === "incoming_pending"; onActivated: backend.declineIncoming() }
    Shortcut { sequence: "O"; context: Qt.ApplicationShortcut; enabled: backend.transferState === "completed" && backend.savedPath !== ""; onActivated: backend.openInFolio() }
    Shortcut { sequence: "C"; context: Qt.ApplicationShortcut; enabled: backend.transferState === "completed"; onActivated: backend.copyReceived() }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 16
            spacing: 12

            // HeaderBar
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 48
                color: "#16161a"
                border.color: "#27272e"
                border.width: 1
                radius: win.cardRadius

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 10
                    spacing: 10

                    Text {
                        text: "BEAM"
                        color: theme.accent
                        font.pixelSize: 15
                        font.bold: true
                        font.letterSpacing: 1.5
                    }

                    Rectangle {
                        height: 24
                        implicitWidth: idRow.implicitWidth + 16
                        color: "#1e1e24"
                        border.color: "#2e2e38"
                        border.width: 1
                        radius: win.badgeRadius

                        Row {
                            id: idRow
                            anchors.centerIn: parent
                            spacing: 6
                            Rectangle {
                                width: 7; height: 7; radius: 4
                                anchors.verticalCenter: parent.verticalCenter
                                color: backend.receiving ? "#a6e3a1" : "#6c7086"
                            }
                            Text {
                                text: backend.selfAlias
                                color: "#cdd6f4"
                                font.pixelSize: 12
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Receive toggle pill
                    Rectangle {
                        height: 28
                        implicitWidth: recvText.implicitWidth + 20
                        color: backend.receiving ? theme.accent : "#1e1e24"
                        border.color: backend.receiving ? theme.accent : "#2e2e38"
                        border.width: 1
                        radius: win.badgeRadius

                        Text {
                            id: recvText
                            anchors.centerIn: parent
                            text: backend.receiving ? qsTr("Receive") + ": ON" : qsTr("Receive") + ": OFF"
                            color: backend.receiving ? theme.accentForeground : "#9399b2"
                            font.pixelSize: 12
                            font.bold: true
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.receiving = !backend.receiving
                        }
                    }

                    // Refresh button
                    Rectangle {
                        width: 28; height: 28
                        color: "#1e1e24"
                        border.color: "#2e2e38"
                        border.width: 1
                        radius: win.badgeRadius
                        Text { anchors.centerIn: parent; text: "↻"; color: "#cdd6f4"; font.pixelSize: 14 }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: backend.rescan() }
                    }

                    // Help button
                    Rectangle {
                        width: 28; height: 28
                        color: win.helpVisible ? theme.accent : "#1e1e24"
                        border.color: "#2e2e38"
                        border.width: 1
                        radius: win.badgeRadius
                        Text { anchors.centerIn: parent; text: "?"; color: win.helpVisible ? theme.accentForeground : "#cdd6f4"; font.pixelSize: 13; font.bold: true }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.helpVisible = !win.helpVisible }
                    }
                }
            }

            // Section label
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: qsTr("%n peers", "", backend.peers.count).toUpperCase()
                    color: "#7f849c"
                    font.pixelSize: 11
                    font.bold: true
                    font.letterSpacing: 1
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: backend.statusBanner !== "" ? backend.statusBanner : "j/k move · ↵ send · v clipboard"
                    color: backend.statusBanner !== "" ? theme.accent : "#6c7086"
                    font.pixelSize: 11
                }
            }

            // Peer list
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#131317"
                border.color: "#24242c"
                border.width: 1
                radius: win.cardRadius
                clip: true

                ListView {
                    id: peerList
                    anchors.fill: parent
                    anchors.margins: 6
                    spacing: 4
                    model: backend.peers
                    currentIndex: backend.selectedIndex
                    visible: backend.peers.count > 0

                    delegate: Item {
                        required property int index
                        required property string alias
                        required property string deviceModel
                        required property string deviceType
                        required property string ip
                        required property string transport

                        width: peerList.width
                        height: 54
                        readonly property bool selected: index === backend.selectedIndex

                        Rectangle {
                            anchors.fill: parent
                            color: selected ? "#1f1f26" : "transparent"
                            border.color: selected ? "#313244" : "transparent"
                            border.width: 1
                            radius: win.badgeRadius

                            // 3px accent rail on selected peer
                            Rectangle {
                                width: 3
                                anchors.left: parent.left
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom
                                color: selected ? theme.accent : "transparent"
                                radius: win.badgeRadius
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 14
                                anchors.rightMargin: 12
                                spacing: 12

                                // Minimal device glyph badge
                                Rectangle {
                                    width: 32; height: 32
                                    color: selected ? theme.accent : "#1e1e26"
                                    radius: win.badgeRadius
                                    Text {
                                        anchors.centerIn: parent
                                        text: deviceType === "mobile" ? "M" : (deviceType === "tablet" ? "T" : "D")
                                        color: selected ? theme.accentForeground : "#cdd6f4"
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: alias
                                        color: "#cdd6f4"
                                        font.pixelSize: 13
                                        font.bold: selected
                                        elide: Text.ElideRight
                                        Layout.fillWidth: true
                                    }
                                    Text {
                                        text: (deviceModel !== "" ? deviceModel + " · " : "") + transport
                                        color: "#7f849c"
                                        font.pixelSize: 11
                                    }
                                }

                                Rectangle {
                                    height: 20
                                    implicitWidth: trLabel.implicitWidth + 12
                                    color: transport === "LAN" ? "#1c2b22" : "#1d2436"
                                    radius: win.badgeRadius
                                    Text {
                                        id: trLabel
                                        anchors.centerIn: parent
                                        text: transport
                                        color: transport === "LAN" ? "#a6e3a1" : "#89b4fa"
                                        font.pixelSize: 10
                                        font.bold: true
                                    }
                                }

                                Text {
                                    text: ip
                                    color: "#6c7086"
                                    font.pixelSize: 11
                                    font.family: "monospace"
                                }
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            preventStealing: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.selectedIndex = index
                            onDoubleClicked: {
                                backend.selectedIndex = index
                                backend.pickAndSendFiles()
                            }
                        }
                    }
                }

                // Empty state
                Column {
                    anchors.centerIn: parent
                    spacing: 8
                    visible: backend.peers.count === 0
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: qsTr("No peers found yet")
                        color: "#cdd6f4"
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: qsTr("Drop files anywhere to send") + " · r to scan"
                        color: "#6c7086"
                        font.pixelSize: 12
                    }
                }
            }

            // Docked TransferCard (shown when pending / active / completed / failed)
            Rectangle {
                Layout.fillWidth: true
                visible: backend.transferState !== ""
                implicitHeight: transferCol.implicitHeight + 24
                color: "#18181f"
                border.color: backend.transferState === "incoming_pending" ? theme.accent : "#2e2e38"
                border.width: 1
                radius: win.cardRadius

                Rectangle {
                    width: 3
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    color: backend.transferState === "failed" ? "#f38ba8"
                         : (backend.transferState === "completed" ? "#a6e3a1" : theme.accent)
                }

                ColumnLayout {
                    id: transferCol
                    anchors.fill: parent
                    anchors.margins: 12
                    anchors.leftMargin: 16
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: (backend.transferDirection === "in" ? "Incoming from " : "Sending to ") + backend.transferPeerName + " (" + backend.transferTransport + ")"
                            color: "#cdd6f4"
                            font.pixelSize: 13
                            font.bold: true
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: backend.transferSizeText
                            color: "#9399b2"
                            font.pixelSize: 12
                            font.family: "monospace"
                        }
                    }

                    Text {
                        text: backend.transferState === "failed" ? backend.transferError : backend.transferSummary
                        color: backend.transferState === "failed" ? "#f38ba8" : "#a6adc8"
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }

                    // Progress track
                    Rectangle {
                        Layout.fillWidth: true
                        height: 4
                        visible: backend.transferState === "transferring"
                        color: "#2a2a35"
                        radius: 2
                        Rectangle {
                            height: parent.height
                            width: parent.width * backend.transferProgress
                            color: theme.accent
                            radius: 2
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Item { Layout.fillWidth: true }

                        Button {
                            visible: backend.transferState === "incoming_pending"
                            text: qsTr("Decline") + " (d)"
                            flat: true
                            onClicked: backend.declineIncoming()
                        }
                        Button {
                            visible: backend.transferState === "incoming_pending"
                            text: qsTr("Accept") + " (a)"
                            highlighted: true
                            onClicked: backend.acceptIncoming()
                        }
                        Button {
                            visible: backend.transferState === "completed" && backend.savedPath !== ""
                            text: qsTr("Open in Folio") + " (o)"
                            highlighted: true
                            onClicked: backend.openInFolio()
                        }
                        Button {
                            visible: backend.transferState === "completed" && backend.receivedUrl !== ""
                            text: qsTr("Open URL")
                            highlighted: true
                            onClicked: backend.openReceivedUrl()
                        }
                        Button {
                            visible: backend.transferState === "completed"
                            text: qsTr("Copy") + " (c)"
                            flat: true
                            onClicked: backend.copyReceived()
                        }
                    }
                }
            }

            // ActionDock
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Button {
                    text: qsTr("Send File") + " (↵)"
                    highlighted: true
                    enabled: backend.hasSelectedPeer
                    onClicked: backend.pickAndSendFiles()
                }
                Button {
                    text: qsTr("Send Clipboard") + " (v)"
                    enabled: backend.hasSelectedPeer
                    onClicked: backend.sendClipboardToSelected()
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: backend.hasSelectedPeer
                        ? qsTr("Drop files anywhere to send") + " → " + backend.selectedPeerName
                        : qsTr("Drop files anywhere to send")
                    color: "#6c7086"
                    font.pixelSize: 11
                }
            }
        }

        // Whole-window Drag-and-Drop Overlay
        DropArea {
            anchors.fill: parent
            onEntered: function(drag) { if (drag.hasUrls) win.dragHover = true }
            onExited: win.dragHover = false
            onDropped: function(drop) {
                win.dragHover = false
                if (drop.hasUrls) {
                    var paths = []
                    for (var i = 0; i < drop.urls.length; i++) paths.push(drop.urls[i].toString())
                    backend.sendFilesToSelected(paths)
                }
            }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: 12
            visible: win.dragHover
            color: "#d90e0e10"
            border.color: theme.accent
            border.width: 2
            radius: win.cardRadius
            Text {
                anchors.centerIn: parent
                text: backend.hasSelectedPeer ? ("Drop to beam to " + backend.selectedPeerName) : "Select a peer first"
                color: theme.accent
                font.pixelSize: 18
                font.bold: true
            }
        }

        // ? Shortcut Overlay
        Rectangle {
            anchors.fill: parent
            visible: win.helpVisible
            color: "#cc0e0e10"

            MouseArea { anchors.fill: parent; onClicked: win.helpVisible = false }

            Rectangle {
                anchors.centerIn: parent
                width: 420
                implicitHeight: helpCol.implicitHeight + 32
                color: "#18181f"
                border.color: theme.accent
                border.width: 1
                radius: win.cardRadius

                ColumnLayout {
                    id: helpCol
                    anchors.fill: parent
                    anchors.margins: 16
                    spacing: 8

                    Text { text: qsTr("Shortcuts"); color: theme.accent; font.pixelSize: 15; font.bold: true }
                    GridLayout {
                        columns: 2
                        columnSpacing: 20
                        rowSpacing: 6
                        Text { text: "j / k / ↑ / ↓"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Select peer"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "Enter"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Send file(s)"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "v"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Send clipboard / URL"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "a / d"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Accept / Decline incoming"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "Space"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Toggle Receive ON/OFF"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "r"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Refresh peers"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "o / c"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Open in Folio / Copy"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "? / Esc / Q"; color: "#cdd6f4"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Help / Dismiss / Quit"; color: "#a6adc8"; font.pixelSize: 12 }
                    }
                }
            }
        }
    }
}
