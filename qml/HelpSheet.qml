import QtQuick

// The keyboard shortcuts, on one page.
FocusScope {
    id: sheet
    property bool shown: false
    signal closed()
    function open() { shown = true; list.forceActiveFocus() }
    function close() { if (!shown) return; shown = false; closed() }
    visible: shown

    Rectangle { anchors.fill: parent; color: Theme.bg }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }
    // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
    TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }
    PageHeader {
        id: header
        width: parent.width
        title: qsTr("Keyboard shortcuts")
        IconButton { icon: "close"; label: qsTr("Close"); onClicked: sheet.close() }
    }
    ListView {
        id: list
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        clip: true
        focus: true
        model: [
            { keys: "Space / K", text: qsTr("Play or pause") },
            { keys: "J / L", text: qsTr("Seek back / forward") },
            { keys: "N / P    ] / [", text: qsTr("Next / previous track") },
            { keys: "F", text: qsTr("Favourite the current track") },
            { keys: "S / R", text: qsTr("Shuffle / repeat") },
            { keys: "/", text: qsTr("Search") },
            { keys: "V / Q", text: qsTr("Player / queue") },
            { keys: "H / B / Ctrl+P", text: qsTr("Home / library / playlists") },
            { keys: "Ctrl+,", text: qsTr("Settings") },
            { keys: "M / Menu", text: qsTr("Actions for the selected item") },
            { keys: "Shift+↑ / ↓", text: qsTr("Move a track in the queue") },
            { keys: "Delete", text: qsTr("Remove a track from the queue") },
            { keys: "Esc", text: qsTr("Back") },
            { keys: "? / F1", text: qsTr("This help") }
        ]
        delegate: Item {
            required property var modelData
            width: list.width
            height: 40
            Text {
                x: Theme.pad
                width: 170
                anchors.verticalCenter: parent.verticalCenter
                text: parent.modelData.keys
                color: Theme.accent
                font.pixelSize: Theme.body
                font.family: Theme.mono
            }
            Text {
                anchors { left: parent.left; leftMargin: Theme.pad + 180; right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                text: parent.modelData.text
                color: Theme.text
                font.pixelSize: Theme.body
                elide: Text.ElideRight
            }
        }
    }
}
