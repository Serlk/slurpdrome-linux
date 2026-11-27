import QtQuick

// The four top-level places. The active one sits on a soft pill that slides between them.
// Left / Right move, Enter goes.
Item {
    id: root
    property int current: 0
    property int cursor: current
    signal picked(int index)
    height: 58
    activeFocusOnTab: true
    onActiveFocusChanged: if (activeFocus) cursor = current
    Keys.onLeftPressed: cursor = Math.max(0, cursor - 1)
    Keys.onRightPressed: cursor = Math.min(3, cursor + 1)
    Keys.onReturnPressed: picked(cursor)
    Keys.onEnterPressed: picked(cursor)
    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()

    readonly property real slot: width / 4

    Rectangle {   // the pill under the active icon
        width: 64
        height: 32
        radius: 16
        y: 6
        color: Theme.accentSoft
        x: root.slot * root.current + (root.slot - width) / 2
        Behavior on x { SpringAnimation { spring: 4.2; damping: 0.5; epsilon: 0.3 } }
    }
    Row {
        anchors.fill: parent
        Repeater {
            model: [
                { icon: "home", text: qsTr("Home") },
                { icon: "library", text: qsTr("Library") },
                { icon: "search", text: qsTr("Search") },
                { icon: "settings", text: qsTr("Settings") }
            ]
            Item {
                id: tab
                required property int index
                required property var modelData
                readonly property bool selected: root.current === index
                width: root.slot
                height: root.height
                Accessible.role: Accessible.PageTab
                Accessible.name: modelData.text
                Rectangle {
                    anchors { fill: parent; margins: 3 }
                    radius: Theme.radiusM
                    color: "transparent"
                    border.width: root.activeFocus && root.cursor === tab.index ? 2 : 0
                    border.color: Theme.accent
                }
                Icon {
                    id: glyph
                    name: tab.modelData.icon
                    size: 22
                    y: 11
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: tab.selected ? Theme.accent : Theme.textDim
                    scale: press.pressed ? 0.85 : 1
                    Behavior on scale { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }
                }
                Text {
                    text: tab.modelData.text
                    y: 39
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: tab.selected ? Theme.text : Theme.textDim
                    font.pixelSize: Theme.small - 1
                    font.weight: tab.selected ? Font.DemiBold : Font.Medium
                }
                TapHandler { id: press; onTapped: root.picked(tab.index) }
            }
        }
    }
}
