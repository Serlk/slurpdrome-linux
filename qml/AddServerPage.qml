import QtQuick

// Log in to a Navidrome (or any Subsonic-compatible) server.
FocusScope {
    id: page
    property string error

    Connections {
        target: app
        function onServerRejected(message) { page.error = message }
        function onServerAdded(id) { win.back(); win.toast(qsTr("Server added — fetching the library")) }
    }

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: qsTr("Add a server")
    }
    Column {
        anchors { top: header.bottom; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        width: Math.min(parent.width - 2 * Theme.pad, 460)
        spacing: 10
        Field {
            id: url
            focus: true
            width: parent.width
            placeholder: qsTr("Address, e.g. music.example.org")
            hints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhPreferLowercase | Qt.ImhNoPredictiveText
            KeyNavigation.down: user
            onAccepted: user.forceActiveFocus()
        }
        Field {
            id: user
            width: parent.width
            placeholder: qsTr("User name")
            hints: Qt.ImhNoAutoUppercase | Qt.ImhPreferLowercase | Qt.ImhNoPredictiveText
            KeyNavigation.up: url
            KeyNavigation.down: password
            onAccepted: password.forceActiveFocus()
        }
        Field {
            id: password
            width: parent.width
            placeholder: qsTr("Password")
            secret: true
            KeyNavigation.up: user
            KeyNavigation.down: name
            onAccepted: connectButton.clicked()
        }
        Field {
            id: name
            width: parent.width
            placeholder: qsTr("Name (optional)")
            KeyNavigation.up: password
            KeyNavigation.down: connectButton
            onAccepted: connectButton.clicked()
        }
        Text {
            width: parent.width
            wrapMode: Text.WordWrap
            color: Theme.textDim
            font.pixelSize: Theme.small + 1
            text: qsTr("Without http:// the address is taken as https. The password itself is not stored — only a login token for this server.")
        }
        Text {
            width: parent.width
            visible: page.error !== ""
            wrapMode: Text.WordWrap
            color: Theme.danger
            font.pixelSize: Theme.body
            text: page.error
        }
        TextButton {
            id: connectButton
            primary: true
            enabled: !app.busy
            text: app.busy ? qsTr("Connecting…") : qsTr("Connect")
            KeyNavigation.up: name
            onClicked: {
                page.error = ""
                app.addServer(url.text, user.text, password.text, name.text)
            }
        }
    }
}
