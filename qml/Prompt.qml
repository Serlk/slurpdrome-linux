import QtQuick

// Asks for one line of text (a playlist's name). Enter accepts, Esc cancels.
FocusScope {
    id: sheet
    property string title
    property bool shown: false
    property var accept: null
    signal closed()
    property bool allowEmpty: false     // an optional note rather than a name
    function ask(heading, placeholder, initial, callback, mayBeEmpty) {
        allowEmpty = mayBeEmpty === true
        title = heading
        input.placeholder = placeholder
        input.text = initial || ""
        accept = callback
        shown = true
        input.forceActiveFocus()
    }
    function close() { if (!shown) return; shown = false; closed() }
    function done() {
        var text = input.text.trim()
        if (text === "" && !allowEmpty)
            return
        var callback = accept
        close()
        if (callback) callback(text)
    }
    visible: shown || box.opacity > 0

    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        opacity: sheet.shown ? 0.55 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.medium } }
        MouseArea { anchors.fill: parent; enabled: sheet.shown; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true; onClicked: sheet.close() }
        // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; enabled: sheet.shown; onTapped: sheet.close() }
    }
    Rectangle {
        id: box
        width: Math.min(parent.width - 32, 440)
        height: column.height + 40
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.max(24, parent.height * 0.22)
        radius: Theme.radiusL
        color: Theme.surfaceHigh
        opacity: sheet.shown ? 1 : 0
        scale: sheet.shown ? 1 : 0.94
        Behavior on opacity { NumberAnimation { duration: Theme.quick } }
        Behavior on scale { NumberAnimation { duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate } }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
        // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }
        Column {
            id: column
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 14
            Text { width: parent.width; text: sheet.title; color: Theme.text; font.pixelSize: Theme.title; font.weight: Font.Bold; elide: Text.ElideRight }
            Field {
                id: input
                focus: true
                width: parent.width
                onAccepted: sheet.done()
                KeyNavigation.down: ok
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                TextButton { text: qsTr("Cancel"); onClicked: sheet.close(); KeyNavigation.right: ok; KeyNavigation.up: input }
                TextButton { id: ok; primary: true; text: qsTr("OK"); enabled: sheet.allowEmpty || input.text.trim() !== ""; onClicked: sheet.done(); KeyNavigation.up: input }
            }
        }
    }
}
