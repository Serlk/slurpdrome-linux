import QtQuick

// A pill button with an optional icon.
Item {
    id: root
    property string text
    property string icon
    property bool primary: false
    property bool danger: false
    signal clicked()
    implicitWidth: content.implicitWidth + 32
    implicitHeight: 42
    activeFocusOnTab: true
    opacity: enabled ? 1 : 0.4
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: clicked()

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: root.primary ? Theme.accent : (tap.pressed ? Theme.surfaceHighest : (hover.hovered ? Theme.surfaceHighest : Theme.surfaceHigh))
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        border.width: root.activeFocus ? 2 : 0
        border.color: root.primary ? Theme.text : Theme.accent
        scale: tap.pressed ? 0.95 : 1
        Behavior on scale { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }
    }
    Row {
        id: content
        anchors.centerIn: parent
        spacing: 8
        Icon {
            visible: root.icon !== ""
            name: root.icon
            size: 18
            anchors.verticalCenter: parent.verticalCenter
            color: label.color
        }
        Text {
            id: label
            text: root.text
            color: root.primary ? Theme.accentInk : (root.danger ? Theme.danger : Theme.text)
            font.pixelSize: Theme.body
            font.weight: Font.DemiBold
            anchors.verticalCenter: parent.verticalCenter
        }
    }
    HoverHandler { id: hover }
    TapHandler { id: tap; gesturePolicy: TapHandler.ReleaseWithinBounds; onTapped: if (root.enabled) root.clicked() }
    // D-pad: with no explicit neighbour, Up / Down walk the focus chain
    Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()
}
