import QtQuick

// The bar at the top of a page: back (when there is somewhere to go back to), title, actions.
Item {
    id: root
    property string title
    property string subtitle
    property bool canGoBack: false
    default property alias actions: actionRow.data
    signal back()
    height: 60

    IconButton {
        id: backButton
        visible: root.canGoBack
        icon: "back"
        label: qsTr("Back")
        anchors { left: parent.left; leftMargin: 6; verticalCenter: parent.verticalCenter }
        onClicked: root.back()
    }
    Column {
        anchors {
            left: backButton.visible ? backButton.right : parent.left
            leftMargin: backButton.visible ? 4 : Theme.pad
            right: actionRow.left; rightMargin: 8
            verticalCenter: parent.verticalCenter
        }
        spacing: 1
        Text {
            width: parent.width
            text: root.title
            color: Theme.text
            font.pixelSize: root.canGoBack ? Theme.title : Theme.headline
            font.weight: Font.Bold
            font.letterSpacing: -0.4
            elide: Text.ElideRight
        }
        Text {
            width: parent.width
            visible: root.subtitle !== ""
            text: root.subtitle
            color: Theme.textDim
            font.pixelSize: Theme.small + 1
            elide: Text.ElideRight
        }
    }
    Row {
        id: actionRow
        anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
        spacing: 4
    }
}
