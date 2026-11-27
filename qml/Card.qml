import QtQuick

// A cover with two lines of text under it: albums and artists in grids and carousels.
Item {
    id: root
    property string title
    property string subtitle
    property string art
    property string placeholder: "note"
    property bool current: false
    property bool round: false          // artists
    property int coverSize: 148
    signal activated()
    signal menuRequested()
    width: coverSize + 16
    height: coverSize + 64
    Accessible.role: Accessible.ListItem
    Accessible.name: title + (subtitle !== "" ? ", " + subtitle : "")

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusM
        color: root.current ? Theme.surfaceHigh : (hover.hovered ? Theme.surfaceLow : "transparent")
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        border.width: root.current ? 2 : 0
        border.color: Theme.accent
    }
    Cover {
        id: cover
        art: root.art
        size: root.coverSize
        corner: root.round ? 50 : 8
        placeholder: root.placeholder
        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        scale: tap.pressed ? 0.95 : 1
        Behavior on scale { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }
    }
    Text {
        id: line1
        anchors { top: cover.bottom; topMargin: 8; left: cover.left; right: cover.right }
        horizontalAlignment: root.round ? Text.AlignHCenter : Text.AlignLeft
        text: root.title
        color: Theme.text
        font.pixelSize: Theme.small + 2
        font.weight: Font.DemiBold
        elide: Text.ElideRight
    }
    Text {
        anchors { top: line1.bottom; topMargin: 2; left: cover.left; right: cover.right }
        horizontalAlignment: root.round ? Text.AlignHCenter : Text.AlignLeft
        text: root.subtitle
        color: Theme.textDim
        font.pixelSize: Theme.small + 1
        elide: Text.ElideRight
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
