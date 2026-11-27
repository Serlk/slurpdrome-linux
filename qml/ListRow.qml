import QtQuick

// One line of a list: cover or track number, title, subtitle, trailing text, a "more" button.
// The view decides which row is current; Enter / tap activates, M / long press opens actions.
Item {
    id: root
    property string title
    property string subtitle
    property string art
    property string placeholder: "note"
    property bool showCover: true
    property int number: 0              // > 0: show this instead of the cover (album track lists)
    property string trailing
    property bool starred: false
    property int download: -1           // Downloads.State: -1 none, 0 queued, 1 running, 2 on the device, 3 failed
    property bool highlighted: false    // the track that is playing
    property bool current: false        // keyboard cursor
    signal activated()
    signal menuRequested()
    height: Theme.row
    Accessible.role: Accessible.ListItem
    Accessible.name: title + (subtitle !== "" ? ", " + subtitle : "")

    Rectangle {
        anchors { fill: parent; leftMargin: 6; rightMargin: 6; topMargin: 2; bottomMargin: 2 }
        radius: Theme.radiusM
        color: tap.pressed ? Theme.surfaceHigh
             : root.current ? Theme.surfaceHigh
             : root.highlighted ? Theme.accentSoft
             : (hover.hovered ? Theme.surfaceLow : "transparent")
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        border.width: root.current ? 2 : 0
        border.color: Theme.accent
        scale: tap.pressed ? 0.985 : 1
        Behavior on scale { NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
    }
    Item {
        id: lead
        width: 46
        height: 46
        anchors { left: parent.left; leftMargin: Theme.pad; verticalCenter: parent.verticalCenter }
        Cover {
            visible: root.showCover && root.number === 0
            art: root.art
            size: 46
            placeholder: root.placeholder
            Rectangle {   // dim the cover under the bars
                anchors.fill: parent
                radius: parent.size * parent.corner / 100
                color: "#99000000"
                visible: root.highlighted
            }
        }
        Text {
            visible: root.number > 0 && !root.highlighted
            anchors.centerIn: parent
            text: root.number
            color: Theme.textDim
            font.pixelSize: Theme.body
            font.family: Theme.mono
        }
        PlayingBars {
            visible: root.highlighted
            anchors.centerIn: parent
            running: root.highlighted && player.playing
            color: root.showCover && root.number === 0 ? "#ffffff" : Theme.accent
        }
    }
    Column {
        anchors {
            left: (root.showCover || root.number > 0) ? lead.right : parent.left
            leftMargin: (root.showCover || root.number > 0) ? 14 : Theme.pad
            right: tail.left; rightMargin: 8
            verticalCenter: parent.verticalCenter
        }
        spacing: 3
        Text {
            width: parent.width
            text: root.title
            color: root.highlighted ? Theme.accent : Theme.text
            font.pixelSize: Theme.body
            font.weight: Font.Medium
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
        id: tail
        anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
        spacing: 6
        Icon {
            visible: root.download >= 0
            name: root.download === 3 ? "close" : "download"
            size: 14
            color: root.download === 2 ? Theme.accent : (root.download === 3 ? Theme.danger : Theme.textDim)
            opacity: root.download === 2 || root.download === 3 ? 1 : 0.6
            anchors.verticalCenter: parent.verticalCenter
        }
        Icon {
            visible: root.starred
            name: "heartFilled"
            size: 14
            color: Theme.favourite
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            visible: root.trailing !== ""
            text: root.trailing
            color: Theme.textDim
            font.pixelSize: Theme.small
            font.family: Theme.mono
            anchors.verticalCenter: parent.verticalCenter
            leftPadding: 2
        }
        IconButton {
            icon: "more"
            size: 40
            iconSize: 20
            color: Theme.textDim
            label: qsTr("Actions")
            activeFocusOnTab: false
            onClicked: root.menuRequested()
        }
    }
    HoverHandler { id: hover }
    TapHandler {
        id: tap
        onTapped: root.activated()
        onLongPressed: root.menuRequested()
    }
    TapHandler {   // the right mouse button; a finger has no buttons and must not end up here
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedButtons: Qt.RightButton
        onTapped: root.menuRequested()
    }
}
