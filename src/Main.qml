import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 800
    height: 560
    minimumWidth: 560
    minimumHeight: 420
    visible: true
    title: qsTr("Beam")
    color: "#0b0b0e"

    Material.theme: Material.Dark
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool dragHover: false
    readonly property int cardRadius: Math.min(theme.radius, 8)
    readonly property int badgeRadius: Math.min(theme.radius, 4)

    // Crisp inline button with keycap hint and live Omarchy accent
    component BeamButton: Rectangle {
        id: btn
        property string label: ""
        property string keyHint: ""
        property bool primary: false
        property bool danger: false
        property bool enabledBtn: true
        signal clicked()

        height: 34
        implicitWidth: btnRow.implicitWidth + 24
        opacity: enabledBtn ? 1.0 : 0.4
        radius: win.badgeRadius
        color: {
            if (!enabledBtn) return "#18181f"
            if (primary) return btnMouse.containsMouse ? Qt.lighter(theme.accent, 1.08) : theme.accent
            if (danger) return btnMouse.containsMouse ? "#311b22" : "#1c1518"
            return btnMouse.containsMouse ? "#23232c" : "#18181f"
        }
        border.width: 1
        border.color: {
            if (primary) return theme.accent
            if (danger) return btnMouse.containsMouse ? "#f38ba8" : "#4a2530"
            return btnMouse.containsMouse ? "#3e3e4e" : "#2a2a35"
        }
        Behavior on color { ColorAnimation { duration: 100 } }
        Behavior on border.color { ColorAnimation { duration: 100 } }

        Row {
            id: btnRow
            anchors.centerIn: parent
            spacing: 8
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: btn.label
                color: btn.primary ? theme.accentForeground : (btn.danger ? "#f38ba8" : "#e2e6f3")
                font.pixelSize: 12
                font.bold: btn.primary
            }
            Rectangle {
                visible: btn.keyHint !== ""
                anchors.verticalCenter: parent.verticalCenter
                height: 18
                width: Math.max(18, keyTxt.implicitWidth + 8)
                radius: Math.min(win.badgeRadius, 3)
                color: btn.primary ? "#26000000" : "#121217"
                border.width: 1
                border.color: btn.primary ? "#33000000" : "#2f2f3b"
                Text {
                    id: keyTxt
                    anchors.centerIn: parent
                    text: btn.keyHint
                    color: btn.primary ? theme.accentForeground : "#9399b2"
                    font.pixelSize: 10
                    font.family: "monospace"
                    font.bold: true
                }
            }
        }

        MouseArea {
            id: btnMouse
            anchors.fill: parent
            hoverEnabled: true
            enabled: btn.enabledBtn
            cursorShape: Qt.PointingHandCursor
            onClicked: btn.clicked()
        }
    }

    // Crisp vector device icon rendered cleanly on Canvas
    component DeviceGlyph: Canvas {
        id: glyph
        property string kind: "desktop"
        property color strokeColor: "#cdd6f4"
        width: 18
        height: 18
        onStrokeColorChanged: requestPaint()
        onKindChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            ctx.strokeStyle = strokeColor
            ctx.fillStyle = strokeColor
            ctx.lineWidth = 1.6
            ctx.lineCap = "round"
            ctx.lineJoin = "round"
            if (kind === "mobile") {
                ctx.strokeRect(4.5, 1.5, 9, 15)
                ctx.beginPath()
                ctx.moveTo(7.5, 14)
                ctx.lineTo(10.5, 14)
                ctx.stroke()
            } else if (kind === "tablet") {
                ctx.strokeRect(2.5, 2, 13, 14)
                ctx.beginPath()
                ctx.moveTo(7.5, 13.5)
                ctx.lineTo(10.5, 13.5)
                ctx.stroke()
            } else {
                // Laptop / desktop monitor
                ctx.strokeRect(2, 2.5, 14, 10)
                ctx.beginPath()
                ctx.moveTo(5.5, 15.5)
                ctx.lineTo(12.5, 15.5)
                ctx.moveTo(9, 12.5)
                ctx.lineTo(9, 15.5)
                ctx.stroke()
            }
        }
    }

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
                Layout.preferredHeight: 50
                color: "#131318"
                border.color: "#25252f"
                border.width: 1
                radius: win.cardRadius

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 10
                    spacing: 12

                    // Brand mark + title
                    Row {
                        spacing: 8
                        Canvas {
                            width: 18; height: 18
                            anchors.verticalCenter: parent.verticalCenter
                            onPaint: {
                                var ctx = getContext("2d")
                                ctx.reset()
                                ctx.strokeStyle = theme.accent
                                ctx.fillStyle = theme.accent
                                ctx.lineWidth = 1.8
                                ctx.lineCap = "round"
                                ctx.beginPath(); ctx.arc(9, 11, 2.1, 0, Math.PI * 2); ctx.fill()
                                ctx.beginPath(); ctx.arc(9, 11, 5.2, Math.PI * 1.15, Math.PI * 1.85); ctx.stroke()
                                ctx.beginPath(); ctx.arc(9, 11, 8.2, Math.PI * 1.18, Math.PI * 1.82); ctx.stroke()
                                ctx.beginPath(); ctx.moveTo(9, 13); ctx.lineTo(9, 16.5); ctx.stroke()
                            }
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "BEAM"
                            color: "#f2f4fb"
                            font.pixelSize: 14
                            font.bold: true
                            font.letterSpacing: 1.8
                        }
                    }

                    // Local identity pill
                    Rectangle {
                        height: 24
                        implicitWidth: idRow.implicitWidth + 16
                        color: "#1b1b22"
                        border.color: "#2c2c38"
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
                            Text {
                                text: ":53317"
                                color: "#6c7086"
                                font.pixelSize: 11
                                font.family: "monospace"
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    // Receive toggle pill
                    BeamButton {
                        height: 30
                        primary: backend.receiving
                        label: backend.receiving ? qsTr("Receive") + " ON" : qsTr("Receive") + " OFF"
                        keyHint: "␣"
                        onClicked: backend.receiving = !backend.receiving
                    }

                    // Refresh button
                    BeamButton {
                        height: 30
                        label: "↻"
                        keyHint: "r"
                        onClicked: backend.rescan()
                    }

                    // Help button
                    BeamButton {
                        height: 30
                        primary: win.helpVisible
                        label: "?"
                        onClicked: win.helpVisible = !win.helpVisible
                    }
                }
            }

            // Section label + live hint
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 2
                Layout.rightMargin: 2
                Text {
                    text: qsTr("%n peers", "", backend.peers.count).toUpperCase() + "  ·  LAN & TAILSCALE"
                    color: "#7f849c"
                    font.pixelSize: 11
                    font.bold: true
                    font.letterSpacing: 1.1
                }
                Item { Layout.fillWidth: true }
                Text {
                    text: backend.statusBanner !== "" ? backend.statusBanner : "j/k move · ↵ send · v clipboard"
                    color: backend.statusBanner !== "" ? theme.accent : "#6c7086"
                    font.pixelSize: 11
                }
            }

            // Peer list container
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#111116"
                border.color: "#22222b"
                border.width: 1
                radius: win.cardRadius
                clip: true

                ListView {
                    id: peerList
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 5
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
                        height: 56
                        readonly property bool selected: index === backend.selectedIndex

                        Rectangle {
                            anchors.fill: parent
                            color: selected ? "#1c1c25" : (rowMouse.containsMouse ? "#16161d" : "transparent")
                            border.color: selected ? "#333344" : "transparent"
                            border.width: 1
                            radius: win.badgeRadius
                            Behavior on color { ColorAnimation { duration: 90 } }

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
                                anchors.rightMargin: 14
                                spacing: 12

                                // Vector device icon box
                                Rectangle {
                                    width: 34; height: 34
                                    color: selected ? theme.accent : "#1b1b24"
                                    border.width: 1
                                    border.color: selected ? theme.accent : "#2a2a36"
                                    radius: win.badgeRadius
                                    DeviceGlyph {
                                        anchors.centerIn: parent
                                        kind: deviceType
                                        strokeColor: selected ? theme.accentForeground : "#cdd6f4"
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        text: alias
                                        color: selected ? "#ffffff" : "#cdd6f4"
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

                                // Transport pill
                                Rectangle {
                                    height: 22
                                    implicitWidth: trLabel.implicitWidth + 14
                                    color: transport === "AirDrop" ? "#221933" : (transport === "LAN" ? "#16281f" : "#162235")
                                    border.width: 1
                                    border.color: transport === "AirDrop" ? "#46316b" : (transport === "LAN" ? "#264d39" : "#253b5e")
                                    radius: win.badgeRadius
                                    Text {
                                        id: trLabel
                                        anchors.centerIn: parent
                                        text: transport
                                        color: transport === "AirDrop" ? "#cba6f7" : (transport === "LAN" ? "#a6e3a1" : "#89b4fa")
                                        font.pixelSize: 10
                                        font.bold: true
                                    }
                                }

                                Text {
                                    text: ip
                                    color: "#7f849c"
                                    font.pixelSize: 11
                                    font.family: "monospace"
                                    Layout.preferredWidth: 104
                                    horizontalAlignment: Text.AlignRight
                                }
                            }
                        }

                        MouseArea {
                            id: rowMouse
                            anchors.fill: parent
                            hoverEnabled: true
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
                        text: qsTr("Drop files anywhere to send") + " · press r to scan"
                        color: "#6c7086"
                        font.pixelSize: 12
                    }
                }
            }

            // Docked TransferCard
            Rectangle {
                Layout.fillWidth: true
                visible: backend.transferState !== ""
                implicitHeight: transferCol.implicitHeight + 24
                color: "#16161e"
                border.color: backend.transferState === "incoming_pending" ? theme.accent : "#2c2c38"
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
                    spacing: 10

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Rectangle {
                            width: 28; height: 28
                            color: "#22222d"
                            border.color: "#323242"
                            border.width: 1
                            radius: win.badgeRadius
                            DeviceGlyph {
                                anchors.centerIn: parent
                                kind: backend.transferPeerType
                                strokeColor: theme.accent
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                text: (backend.transferDirection === "in" ? "Incoming from " : "Sending to ") + backend.transferPeerName + "  ·  " + backend.transferTransport
                                color: "#f2f4fb"
                                font.pixelSize: 13
                                font.bold: true
                            }
                            Text {
                                text: backend.transferState === "failed" ? backend.transferError : backend.transferSummary
                                color: backend.transferState === "failed" ? "#f38ba8" : "#a6adc8"
                                font.pixelSize: 12
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                        }

                        Text {
                            text: backend.transferSizeText
                            color: "#cdd6f4"
                            font.pixelSize: 12
                            font.family: "monospace"
                            font.bold: true
                        }
                    }

                    // Progress track
                    Rectangle {
                        Layout.fillWidth: true
                        height: 5
                        visible: backend.transferState === "transferring"
                        color: "#262632"
                        radius: 2
                        Rectangle {
                            height: parent.height
                            width: parent.width * backend.transferProgress
                            color: theme.accent
                            radius: 2
                            Behavior on width { NumberAnimation { duration: 120 } }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Item { Layout.fillWidth: true }

                        BeamButton {
                            visible: backend.transferState === "incoming_pending"
                            label: qsTr("Decline")
                            keyHint: "d"
                            danger: true
                            onClicked: backend.declineIncoming()
                        }
                        BeamButton {
                            visible: backend.transferState === "incoming_pending"
                            label: qsTr("Accept")
                            keyHint: "a"
                            primary: true
                            onClicked: backend.acceptIncoming()
                        }
                        BeamButton {
                            visible: backend.transferState === "completed" && backend.savedPath !== ""
                            label: qsTr("Open in Folio")
                            keyHint: "o"
                            primary: true
                            onClicked: backend.openInFolio()
                        }
                        BeamButton {
                            visible: backend.transferState === "completed" && backend.receivedUrl !== ""
                            label: qsTr("Open URL")
                            primary: true
                            onClicked: backend.openReceivedUrl()
                        }
                        BeamButton {
                            visible: backend.transferState === "completed"
                            label: qsTr("Copy")
                            keyHint: "c"
                            onClicked: backend.copyReceived()
                        }
                    }
                }
            }

            // Bottom ActionDock
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 52
                color: "#131318"
                border.color: "#25252f"
                border.width: 1
                radius: win.cardRadius

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 14
                    spacing: 10

                    BeamButton {
                        label: qsTr("Send File")
                        keyHint: "↵"
                        primary: true
                        enabledBtn: backend.hasSelectedPeer
                        onClicked: backend.pickAndSendFiles()
                    }
                    BeamButton {
                        label: qsTr("Send Clipboard")
                        keyHint: "v"
                        enabledBtn: backend.hasSelectedPeer
                        onClicked: backend.sendClipboardToSelected()
                    }
                    Item { Layout.fillWidth: true }
                    Text {
                        text: backend.hasSelectedPeer
                            ? qsTr("Drop files anywhere to send") + " → " + backend.selectedPeerName
                            : qsTr("Drop files anywhere to send")
                        color: "#7f849c"
                        font.pixelSize: 11
                    }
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
            color: "#e60b0b0e"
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
            color: "#d90b0b0e"

            MouseArea { anchors.fill: parent; onClicked: win.helpVisible = false }

            Rectangle {
                anchors.centerIn: parent
                width: 440
                implicitHeight: helpCol.implicitHeight + 32
                color: "#16161e"
                border.color: theme.accent
                border.width: 1
                radius: win.cardRadius

                ColumnLayout {
                    id: helpCol
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 10

                    Text { text: qsTr("Shortcuts"); color: theme.accent; font.pixelSize: 15; font.bold: true }
                    GridLayout {
                        columns: 2
                        columnSpacing: 24
                        rowSpacing: 8
                        Text { text: "j / k / ↑ / ↓"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Select peer"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "Enter"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Send file(s)"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "v"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Send clipboard / URL"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "a / d"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Accept / Decline incoming"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "Space"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Toggle Receive ON/OFF"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "r"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Refresh peers"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "o / c"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Open in Folio / Copy"; color: "#a6adc8"; font.pixelSize: 12 }
                        Text { text: "? / Esc / Q"; color: "#f2f4fb"; font.family: "monospace"; font.pixelSize: 12 }
                        Text { text: "Help / Dismiss / Quit"; color: "#a6adc8"; font.pixelSize: 12 }
                    }
                }
            }
        }
    }
}
