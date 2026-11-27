import QtQuick

// A labelled value on a horizontal track: drag or tap to set it, Left / Right to step.
Item {
    id: root
    property string label
    property real value: 0
    property real from: -12
    property real to: 12
    property real step: 0.5
    property string valueText: (value > 0 ? "+" : "") + value.toFixed(1)
    property real labelWidth: 78
    signal moved(real value)
    height: 46
    activeFocusOnTab: true
    function set(v) {
        v = Math.max(from, Math.min(to, Math.round(v / step) * step))
        if (v !== value) moved(v)
    }
    Keys.onRightPressed: set(value + step)
    Keys.onLeftPressed: set(value - step)
    Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
    Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
    Accessible.role: Accessible.Slider
    Accessible.name: label + ": " + valueText

    Rectangle {
        anchors { fill: parent; leftMargin: 6; rightMargin: 6; topMargin: 1; bottomMargin: 1 }
        radius: Theme.radius
        color: "transparent"
        border.width: root.activeFocus ? 2 : 0
        border.color: Theme.accent
    }
    Text {
        id: name
        x: Theme.pad
        width: root.labelWidth
        anchors.verticalCenter: parent.verticalCenter
        text: root.label
        color: Theme.text
        font.pixelSize: Theme.small + 1
        font.family: Theme.mono
        elide: Text.ElideRight
    }
    Text {
        id: number
        anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
        width: 44
        horizontalAlignment: Text.AlignRight
        text: root.valueText
        color: Theme.textDim
        font.pixelSize: Theme.small + 1
        font.family: Theme.mono
    }
    Item {
        id: track
        anchors { left: name.right; leftMargin: 10; right: number.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
        height: parent.height
        readonly property real share: (root.value - root.from) / (root.to - root.from)
        readonly property real zero: root.from < 0 && root.to > 0 ? -root.from / (root.to - root.from) : 0
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: Theme.surfaceHighest }
        Rectangle {   // from the neutral point to the value
            anchors.verticalCenter: parent.verticalCenter
            x: Math.min(track.share, track.zero) * track.width
            width: Math.abs(track.share - track.zero) * track.width
            height: 4
            radius: 2
            color: Theme.accent
        }
        Rectangle {
            x: track.share * track.width - width / 2
            anchors.verticalCenter: parent.verticalCenter
            width: area.pressed ? 22 : 16
            height: width
            radius: width / 2
            color: Theme.accent
            Behavior on width { NumberAnimation { duration: Theme.quick } }
        }
        MouseArea {
            id: area
            anchors { fill: parent; leftMargin: -10; rightMargin: -10 }
            preventStealing: true   // the page behind scrolls vertically; this is ours
            function at(mx) { root.set(root.from + (mx - 10) / track.width * (root.to - root.from)) }
            onPressed: (mouse) => { root.forceActiveFocus(); at(mouse.x) }
            onPositionChanged: (mouse) => at(mouse.x)
        }
    }
}
