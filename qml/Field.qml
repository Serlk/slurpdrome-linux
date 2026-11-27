import QtQuick

// A one-line text field with a placeholder and an optional leading icon.
FocusScope {
    id: root
    property alias text: input.text
    property string placeholder
    property string icon
    property int hints: Qt.ImhNone      // extra input-method hints
    property bool secret: false         // a password: dots, with a button to show it
    property bool revealed: false
    signal accepted()
    implicitHeight: 44
    implicitWidth: 240
    activeFocusOnTab: true

    Rectangle {
        anchors.fill: parent
        radius: Theme.radius
        color: Theme.surfaceHigh
        border.width: input.activeFocus ? 2 : 0
        border.color: Theme.accent
    }
    Icon {
        id: lead
        visible: root.icon !== ""
        name: root.icon
        size: 20
        color: Theme.textDim
        anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
    }
    TextInput {
        id: input
        focus: true
        anchors {
            left: lead.visible ? lead.right : parent.left; leftMargin: lead.visible ? 8 : 14
            right: clear.visible ? clear.left : (reveal.visible ? reveal.left : parent.right); rightMargin: 12
            verticalCenter: parent.verticalCenter
        }
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentInk
        font.pixelSize: Theme.body
        clip: true
        selectByMouse: true
        echoMode: root.secret && !root.revealed ? TextInput.Password : TextInput.Normal
        // A password never gets capitals, suggestions or a place in the keyboard's dictionary —
        // also while it is shown.
        inputMethodHints: root.hints | (root.secret ? Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                                                      | (root.revealed ? 0 : Qt.ImhHiddenText) : 0)
        onAccepted: root.accepted()
        Text {
            anchors.fill: parent
            visible: input.text === "" && input.preeditText === ""
            text: root.placeholder
            color: Theme.textDim
            font: input.font
            elide: Text.ElideRight
        }
    }
    IconButton {
        id: clear
        visible: input.text !== "" && !root.secret
        icon: "close"
        size: 32
        iconSize: 16
        color: Theme.textDim
        label: qsTr("Clear")
        activeFocusOnTab: false
        anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
        onClicked: { input.text = ""; input.forceActiveFocus() }
    }
    IconButton {
        id: reveal
        visible: root.secret
        icon: root.revealed ? "eyeOff" : "eye"
        size: 36
        iconSize: 20
        color: root.revealed ? Theme.accent : Theme.textDim
        label: root.revealed ? qsTr("Hide the password") : qsTr("Show the password")
        anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
        onClicked: { root.revealed = !root.revealed; input.forceActiveFocus() }
    }
}
