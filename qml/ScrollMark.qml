import QtQuick

// The position mark at the right edge of a scrolling view. On a phone it is a thin line that
// shows while the view moves; on a desktop it stays and can be dragged with the mouse.
Rectangle {
    id: mark
    property Flickable view
    readonly property bool grabbable: device.desktop
    readonly property real travel: view ? view.contentHeight + view.topMargin + view.bottomMargin - view.height : 0
    parent: view
    visible: view && view.contentHeight > view.height && (grabbable || view.moving || fade.running)
    onVisibleChanged: if (!visible) opacity = 1
    x: view ? view.width - width - 2 : 0
    y: view ? view.visibleArea.yPosition * view.height : 0
    z: 5
    width: grabbable ? (grip.containsMouse || grip.pressed ? 8 : 5) : 3
    Behavior on width { NumberAnimation { duration: Theme.quick } }
    height: view ? Math.max(grabbable ? 36 : 24, view.visibleArea.heightRatio * view.height) : 0
    radius: width / 2
    color: Theme.textDim
    opacity: !grabbable ? 1 : (grip.containsMouse || grip.pressed ? 0.9 : (view && view.moving ? 0.6 : 0.3))
    Timer { id: fade; interval: 700; running: mark.view && mark.view.moving }
    MouseArea {
        id: grip
        enabled: mark.grabbable
        visible: enabled
        anchors { fill: parent; leftMargin: -10; rightMargin: -2 }
        hoverEnabled: true
        preventStealing: true
        property real startY: 0
        property real startContent: 0
        onPressed: (mouse) => { startY = mapToItem(mark.view, mouse.x, mouse.y).y; startContent = mark.view.contentY }
        onPositionChanged: (mouse) => {
            if (!pressed || mark.travel <= 0)
                return
            var room = Math.max(1, mark.view.height - mark.height)
            var lo = mark.view.originY - mark.view.topMargin
            var moved = (mapToItem(mark.view, mouse.x, mouse.y).y - startY) / room * mark.travel
            mark.view.contentY = Math.max(lo, Math.min(lo + mark.travel, startContent + moved))
        }
    }
}
