import QtQuick

// The four top-level places as a column at the left edge: the desktop's navigation.
// Up / Down move, Enter goes.
Item {
    id: root
    property int current: 0
    property int cursor: current
    signal picked(int index)
    activeFocusOnTab: true
    onActiveFocusChanged: if (activeFocus) cursor = current
    Keys.onUpPressed: cursor = Math.max(0, cursor - 1)
    Keys.onDownPressed: cursor = Math.min(3, cursor + 1)
    Keys.onReturnPressed: picked(cursor)
    Keys.onEnterPressed: picked(cursor)
    Keys.onRightPressed: nextItemInFocusChain(true).forceActiveFocus()

    Rectangle { anchors.fill: parent; color: Theme.surfaceLow }
    Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.text; opacity: 0.06 }
    // nothing under the bar reacts to what is pressed on it
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }
    // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
    TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }

    Row {
        id: brand
        x: Theme.pad + 4
        y: 18
        spacing: 10
        Image { source: "qrc:/assets/slurpdrome.svg"; width: 28; height: 28; sourceSize: Qt.size(56, 56) }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: "Slurpdrome"
            color: Theme.text
            font.pixelSize: Theme.body + 2
            font.weight: Font.Bold
            font.letterSpacing: -0.3
        }
    }
    Rectangle {   // the pill under the active place
        x: 10
        width: parent.width - 20
        height: 40
        radius: Theme.radiusM
        color: Theme.accentSoft
        y: places.y + root.current * 44 + 2
        Behavior on y { SpringAnimation { spring: 4.2; damping: 0.5; epsilon: 0.3 } }
    }
    Column {
        id: places
        y: 68
        width: parent.width
        Repeater {
            model: [
                { icon: "home", text: qsTr("Home") },
                { icon: "library", text: qsTr("Library") },
                { icon: "search", text: qsTr("Search") },
                { icon: "settings", text: qsTr("Settings") }
            ]
            Item {
                id: place
                required property int index
                required property var modelData
                readonly property bool selected: root.current === index
                width: places.width
                height: 44
                Accessible.role: Accessible.PageTab
                Accessible.name: modelData.text
                Rectangle {
                    anchors { fill: parent; leftMargin: 10; rightMargin: 10; topMargin: 2; bottomMargin: 2 }
                    radius: Theme.radiusM
                    color: !place.selected && hover.hovered ? Theme.surfaceHigh : "transparent"
                    border.width: root.activeFocus && root.cursor === place.index ? 2 : 0
                    border.color: Theme.accent
                }
                Icon {
                    id: glyph
                    name: place.modelData.icon
                    size: 20
                    x: 24
                    anchors.verticalCenter: parent.verticalCenter
                    color: place.selected ? Theme.accent : Theme.textDim
                }
                Text {
                    anchors { left: glyph.right; leftMargin: 14; right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                    text: place.modelData.text
                    color: place.selected ? Theme.text : Theme.textDim
                    font.pixelSize: Theme.body - 1
                    font.weight: place.selected ? Font.DemiBold : Font.Medium
                    elide: Text.ElideRight
                }
                HoverHandler { id: hover }
                TapHandler { onTapped: root.picked(place.index) }
            }
        }
    }
}
