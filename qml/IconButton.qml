import QtQuick

// A round icon button. It answers a press at once (it shrinks a little and springs back),
// shows a ring while it has the keyboard focus, and reacts to tap, Enter or Space.
Item {
    id: root
    property string icon
    property real size: 44
    property real iconSize: 24
    property color color: Theme.text
    property bool filled: false           // accent disc behind the icon (the main action)
    property bool tonal: false            // a quiet disc (secondary actions on pictures)
    property bool checked: false          // tinted with the accent (a mode that is on)
    property string label                 // for screen readers
    property real corner: 0.5             // share of the size: 0.5 = a circle
    signal clicked()
    implicitWidth: size
    implicitHeight: size
    activeFocusOnTab: true
    opacity: enabled ? 1 : 0.35
    Accessible.role: Accessible.Button
    Accessible.name: label
    Accessible.onPressAction: clicked()

    Rectangle {
        id: disc
        anchors.centerIn: parent
        width: root.size
        height: root.size
        radius: root.size * root.corner
        Behavior on radius { NumberAnimation { duration: Theme.medium; easing.type: Easing.OutBack } }
        color: root.filled ? Theme.accent
             : root.checked ? Theme.accentSoft
             : (tap.pressed ? Theme.surfaceHighest : (root.tonal || hover.hovered ? Theme.surfaceHigh : "transparent"))
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        border.width: root.activeFocus ? 2 : 0
        border.color: root.filled ? Theme.text : Theme.accent
        scale: tap.pressed ? 0.88 : 1
        Behavior on scale { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }
    }
    Icon {
        anchors.centerIn: parent
        name: root.icon
        size: root.iconSize
        color: root.filled ? Theme.accentInk : (root.checked ? Theme.accent : root.color)
        scale: disc.scale
    }
    HoverHandler { id: hover }
    TapHandler { id: tap; gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: root.clicked() }
    // D-pad: with no explicit neighbour, Up / Down walk the focus chain
    Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()
}
