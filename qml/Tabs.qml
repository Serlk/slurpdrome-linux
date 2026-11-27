import QtQuick

// A row of text tabs; it scrolls sideways when they do not fit. Left / Right switch while it
// has focus.
Item {
    id: root
    property var labels: []
    property int index: 0
    height: 42
    activeFocusOnTab: true
    Keys.onLeftPressed: index = Math.max(0, index - 1)
    Keys.onRightPressed: index = Math.min(labels.length - 1, index + 1)
    onIndexChanged: strip.reveal()

    Flickable {
        id: strip
        anchors.fill: parent
        contentWidth: row.width + 2 * (Theme.pad - 6)
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        function reveal() {
            var item = pills.itemAt(root.index)
            if (!item) return
            var left = item.x + row.x - 24, right = item.x + row.x + item.width + 24
            if (left < contentX) contentX = Math.max(0, left)
            else if (right > contentX + width) contentX = Math.min(Math.max(0, contentWidth - width), right - width)
        }
        Behavior on contentX { NumberAnimation { duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate } }
        Row {
            id: row
            x: Theme.pad - 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6
            Repeater {
                id: pills
                model: root.labels
                Rectangle {
                    required property int index
                    required property string modelData
                    readonly property bool selected: root.index === index
                    width: label.implicitWidth + 28
                    height: 36
                    radius: 18
                    color: selected ? Theme.accent : (tap.pressed ? Theme.surfaceHighest : Theme.surfaceHigh)
                    Behavior on color { ColorAnimation { duration: Theme.quick } }
                    border.width: root.activeFocus && selected ? 2 : 0
                    border.color: Theme.text
                    scale: tap.pressed ? 0.95 : 1
                    Behavior on scale { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }
                    Text {
                        id: label
                        anchors.centerIn: parent
                        text: parent.modelData
                        color: parent.selected ? Theme.accentInk : Theme.text
                        font.pixelSize: Theme.body - 1
                        font.weight: Font.DemiBold
                    }
                    TapHandler { id: tap; onTapped: root.index = parent.index }
                }
            }
        }
    }
}
