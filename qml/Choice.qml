import QtQuick

// A setting with a few named values: the row shows the current one; Enter or a tap opens the
// list of them, Left / Right step through them without opening it.
Item {
    id: root
    property string label
    property string hint
    property var names: []
    property int index: 0
    signal picked(int index)
    height: hint !== "" ? 64 : Theme.row
    activeFocusOnTab: true
    function step(d) { picked((index + d + names.length) % names.length) }
    // the list drops down from the row, or opens upwards when there is no room below
    function showMenu() {
        var below = root.mapToItem(null, 0, 0).y + root.height
        var need = names.length * 44 + 20
        menu.y = below + need > win.height ? -need + 14 : root.height - 6
        menu.open()
    }
    // D-pad: with no explicit neighbour, Up / Down walk the focus chain
    Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
    Keys.onReturnPressed: showMenu()
    Keys.onEnterPressed: showMenu()
    Keys.onSpacePressed: showMenu()
    Keys.onRightPressed: step(1)
    Keys.onLeftPressed: step(-1)
    Accessible.role: Accessible.ComboBox
    Accessible.name: label + ": " + (names[index] || "")

    Rectangle {
        anchors { fill: parent; leftMargin: 6; rightMargin: 6; topMargin: 1; bottomMargin: 1 }
        radius: Theme.radius
        color: root.activeFocus ? Theme.surfaceHigh : (hover.hovered ? Theme.surface : "transparent")
        border.width: root.activeFocus ? 2 : 0
        border.color: Theme.accent
    }
    Column {
        anchors { left: parent.left; leftMargin: Theme.pad; right: value.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
        spacing: 2
        Text { width: parent.width; text: root.label; color: Theme.text; font.pixelSize: Theme.body; elide: Text.ElideRight }
        Text {
            width: parent.width
            visible: root.hint !== ""
            text: root.hint
            color: Theme.textDim
            font.pixelSize: Theme.small + 1
            elide: Text.ElideRight
        }
    }
    Icon {
        id: arrow
        name: "down"
        size: 16
        color: Theme.accent
        anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
    }
    Text {
        id: value
        anchors { right: arrow.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
        text: root.names[root.index] || ""
        color: Theme.accent
        font.pixelSize: Theme.body
        font.weight: Font.Medium
    }
    HoverHandler { id: hover }
    TapHandler { onTapped: { root.forceActiveFocus(); root.showMenu() } }
    Dropdown {
        id: menu
        x: root.width - width - Theme.pad + 6
        names: root.names
        index: root.index
        onPicked: (i) => root.picked(i)
        onClosed: root.forceActiveFocus()
    }
}
