import QtQuick

// The position in the track.
//
// A plain bar at first: the track, how much of the file is on the device, how much is played.
// Once the whole file is local its loudness profile is known, and the bar grows into a
// waveform — one rounded bar per slice of the track, the played part in the accent colour.
// Between the player's position ticks the playhead glides; a seek or a new track snaps.
// Drag or tap to seek; Left / Right step while focused.
Item {
    id: root
    property real position: 0     // ms
    property real duration: 0     // ms
    property real loaded: 0       // 0 … 1 of the file is on the device
    property var wave: []         // levels 0 … 1, empty until known
    property int stepMs: 10000
    signal seekRequested(real ms)
    readonly property real shown: drag.active ? dragValue : glide
    property real dragValue: 0
    property real glide: 0
    implicitHeight: 56
    activeFocusOnTab: true
    enabled: duration > 0
    Keys.onLeftPressed: seekRequested(Math.max(0, position - stepMs))
    Keys.onRightPressed: seekRequested(Math.min(duration, position + stepMs))
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Position")

    onPositionChanged: {
        var delta = position - glide
        slide.enabled = delta > 0 && delta < 1500 && !Theme.reduceMotion
        glide = position
    }
    Behavior on glide {
        id: slide
        NumberAnimation { duration: 260; easing.type: Easing.Linear }
    }
    readonly property real inset: 10
    readonly property real span: Math.max(1, width - 2 * inset)
    function valueAt(x) { return Math.max(0, Math.min(1, (x - inset) / span)) * duration }
    readonly property real fraction: duration > 0 ? Math.min(1, shown / duration) : 0
    readonly property bool hasWave: wave.length > 0
    // the waveform "grows" out of the plain bar
    property real grow: hasWave ? 1 : 0
    Behavior on grow { NumberAnimation { duration: Theme.reduceMotion ? 0 : 700; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate } }
    property real loadedShown: loaded
    Behavior on loadedShown { NumberAnimation { duration: Theme.medium } }

    Rectangle {   // focus ring
        anchors.fill: parent
        radius: 12
        color: "transparent"
        border.width: root.activeFocus ? 2 : 0
        border.color: Theme.accent
    }

    // ---- the plain bar ----
    Item {
        x: root.inset
        width: root.span
        height: parent.height
        opacity: 1 - root.grow
        visible: opacity > 0.01
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 5; radius: 2.5; color: Theme.text; opacity: 0.14 }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * root.loadedShown; height: 5; radius: 2.5; color: Theme.text; opacity: 0.30 }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * root.fraction; height: 5; radius: 2.5; color: Theme.accent }
        Rectangle {
            x: parent.width * root.fraction - width / 2
            anchors.verticalCenter: parent.verticalCenter
            width: drag.active ? 20 : 14
            Behavior on width { SpringAnimation { spring: Theme.popSpring; damping: Theme.popDamping } }
            height: width
            radius: width / 2
            color: Theme.accent
        }
    }

    // ---- the waveform ----
    Item {
        id: bars
        x: root.inset
        width: root.span
        height: parent.height
        opacity: root.grow
        visible: root.grow > 0.01
        readonly property int count: root.wave.length
        readonly property real slot: count > 0 ? width / count : 0
        readonly property int played: Math.floor(root.fraction * count + 0.5)   // changes about once a second
        Repeater {
            model: bars.count
            Rectangle {
                required property int index
                width: Math.max(1.5, bars.slot * 0.62)
                x: index * bars.slot + (bars.slot - width) / 2
                height: (3 + (bars.height - 3) * root.wave[index] * 0.92) * root.grow
                y: (bars.height - height) / 2
                radius: width / 2
                color: index < bars.played ? Theme.accent : Theme.textDim
                opacity: index < bars.played ? 1 : 0.45
            }
        }
        Rectangle { x: parent.width * root.fraction - 1; width: 2; height: parent.height; radius: 1; color: Theme.accent }
    }

    // the time under the finger while dragging
    Rectangle {
        visible: drag.active
        x: Math.max(0, Math.min(root.width - width, root.inset + root.span * root.fraction - width / 2))
        y: -28
        width: bubble.implicitWidth + 16
        height: 24
        radius: 12
        color: Theme.surfaceHighest
        Text { id: bubble; anchors.centerIn: parent; text: Theme.time(root.shown); color: Theme.text; font.pixelSize: Theme.small; font.family: Theme.mono }
    }
    DragHandler {
        id: drag
        target: null
        yAxis.enabled: false
        dragThreshold: 4
        onCentroidChanged: if (active) root.dragValue = root.valueAt(centroid.position.x)
        onActiveChanged: if (!active) root.seekRequested(root.dragValue); else root.dragValue = root.valueAt(centroid.position.x)
    }
    TapHandler { onTapped: (point) => root.seekRequested(root.valueAt(point.position.x)) }
}
