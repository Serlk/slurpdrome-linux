import QtQuick

// A mix: a 2 × 2 collage of its covers under one of the brand gradients, with the name set
// right on the picture — so that a mix never looks like just another album.
Item {
    id: root
    property string title
    property string subtitle
    property var covers: []             // up to four cover ids
    property int tint: 0                // which gradient
    property bool current: false
    property int coverSize: 164
    signal activated()
    signal menuRequested()
    width: coverSize + 16
    height: coverSize + 52
    Accessible.role: Accessible.ListItem
    Accessible.name: title + ", " + subtitle

    readonly property var colours: Theme.mixGradients[tint % Theme.mixGradients.length]

    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusL
        color: root.current ? Theme.surfaceHigh : (hover.hovered ? Theme.surfaceLow : "transparent")
        border.width: root.current ? 2 : 0
        border.color: Theme.accent
    }
    Item {
        id: tile
        width: root.coverSize
        height: root.coverSize
        anchors { top: parent.top; topMargin: 8; horizontalCenter: parent.horizontalCenter }
        scale: tap.pressed ? 0.95 : 1
        Behavior on scale { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }

        Rectangle {   // what shows before the covers arrive — already in the mix's colours
            anchors.fill: parent
            radius: root.coverSize * 0.09
            gradient: Gradient {
                orientation: Gradient.Vertical
                GradientStop { position: 0; color: root.colours[0] }
                GradientStop { position: 1; color: root.colours[1] }
            }
        }
        Cover {
            art: root.covers.join("|")
            collage: true
            corner: 9
            size: root.coverSize
            placeholder: "spark"
        }
        Rectangle {   // the gradient lies over the collage
            anchors.fill: parent
            radius: root.coverSize * 0.09
            opacity: 0.74
            gradient: Gradient {
                orientation: Gradient.Vertical
                GradientStop { position: 0; color: Qt.rgba(0, 0, 0, 0) }
                GradientStop { position: 0.35; color: root.colours[0] }
                GradientStop { position: 1; color: root.colours[1] }
            }
        }
        Icon {
            name: "spark"
            size: 20
            color: "#ffffff"
            opacity: 0.9
            anchors { top: parent.top; right: parent.right; margins: 10 }
        }
        Text {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 12 }
            text: root.title
            color: "#ffffff"
            font.pixelSize: Theme.title
            font.weight: Font.Bold
            font.letterSpacing: -0.3
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
            lineHeight: 0.95
        }
    }
    Text {
        anchors { top: tile.bottom; topMargin: 6; left: tile.left; right: tile.right }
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
