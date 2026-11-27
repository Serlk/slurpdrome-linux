import QtQuick

// Three little bars that dance while the track in this row is playing, and rest when paused.
Row {
    id: root
    property bool running: false
    property color color: Theme.accent
    spacing: 3
    height: 16
    Repeater {
        model: [0.55, 1.0, 0.7]
        Rectangle {
            required property real modelData
            required property int index
            width: 3
            radius: 1.5
            color: root.color
            anchors.bottom: parent.bottom
            height: 4
            SequentialAnimation on height {
                running: root.running && root.visible && !Theme.reduceMotion
                loops: Animation.Infinite
                NumberAnimation { to: 16 * modelData; duration: 280 + index * 70; easing.type: Easing.InOutSine }
                NumberAnimation { to: 4; duration: 320 + index * 50; easing.type: Easing.InOutSine }
            }
            Behavior on height { enabled: !root.running; NumberAnimation { duration: Theme.quick } }
            onVisibleChanged: if (!root.running) height = 6 + index * 3
            Component.onCompleted: if (!root.running) height = 6 + index * 3
        }
    }
    onRunningChanged: if (!running) for (var i = 0; i < children.length; ++i) if (children[i].radius) children[i].height = 6 + i * 3
}
