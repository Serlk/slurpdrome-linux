import QtQuick
import QtQuick.Controls

// A drop-down list of named values. Up / Down move, Enter picks, Esc closes; the current value
// carries a tick. Declare it inside the item it should hang from and call open().
Popup {
    id: pop
    property var names: []
    property int index: 0
    signal picked(int index)
    function choose(i) {
        close()
        if (i >= 0 && i < names.length)
            picked(i)
    }

    width: 280
    height: Math.min(list.contentHeight + 2 * padding, 400)
    padding: 6
    margins: 8          // stay inside the window
    popupType: Popup.Item   // inside this window: never a window of its own
    modal: true
    dim: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow: win.openLists++
    onClosed: win.openLists--
    onOpened: {
        list.currentIndex = index
        list.positionViewAtIndex(index, ListView.Contain)
        list.forceActiveFocus()
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 90 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 70 } }

    background: Rectangle {
        color: Theme.surface
        radius: Theme.radius + 2
        border.width: 1
        border.color: Theme.divider
    }
    contentItem: ListView {
        id: list
        clip: true
        model: pop.names
        keyNavigationEnabled: true
        keyNavigationWraps: true
        highlightMoveDuration: 0
        delegate: Item {
            id: entry
            required property int index
            required property string modelData
            width: list.width
            height: 44
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData
            Rectangle {
                anchors.fill: parent
                radius: Theme.radius
                color: entry.ListView.isCurrentItem ? Theme.surfaceHigh : (hover.hovered ? Theme.bg : "transparent")
                border.width: entry.ListView.isCurrentItem ? 2 : 0
                border.color: Theme.accent
            }
            Text {
                anchors { left: parent.left; leftMargin: 14; right: tick.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                text: entry.modelData
                color: entry.index === pop.index ? Theme.accent : Theme.text
                font.pixelSize: Theme.body
                font.weight: entry.index === pop.index ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
            }
            Icon {
                id: tick
                visible: entry.index === pop.index
                name: "check"
                size: 20
                color: Theme.accent
                anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
            }
            HoverHandler { id: hover }
            TapHandler { onTapped: pop.choose(entry.index) }
        }
        // while the list is open the keyboard belongs to it: no player shortcuts, and Esc
        // closes the list instead of leaving the page
        Keys.onShortcutOverride: (event) => event.accepted = true
        Keys.onEscapePressed: pop.close()
        Keys.onReturnPressed: pop.choose(currentIndex)
        Keys.onEnterPressed: pop.choose(currentIndex)
        Keys.onSpacePressed: pop.choose(currentIndex)
    }
}
