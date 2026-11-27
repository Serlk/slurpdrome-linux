import QtQuick

// Cover art by library id: rounded corners, a quiet placeholder, and a soft fade-in when the
// picture arrives (so a scrolling list does not flicker).
Item {
    id: root
    property string art
    property int size: 48
    property string placeholder: "note"
    property int corner: 8              // % of the side; 50 = a circle
    property bool collage: false        // `art` is "a|b|c|d": four covers in one picture
    width: size
    height: size

    Rectangle {
        anchors.fill: parent
        radius: root.size * root.corner / 100
        color: Theme.surfaceHigh
        opacity: 1 - img.opacity
        visible: opacity > 0
        Icon {
            anchors.centerIn: parent
            name: root.placeholder
            size: Math.max(16, root.size * 0.38)
            color: Theme.textDim
            opacity: 0.55
        }
    }
    Image {
        id: img
        anchors.fill: parent
        source: root.art !== "" ? "image://cover/" + (root.collage ? "mix:" : "") + root.art + "?r=" + root.corner : ""
        sourceSize: Qt.size(root.size * Screen.devicePixelRatio, root.size * Screen.devicePixelRatio)
        asynchronous: true
        opacity: status === Image.Ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.medium; easing.type: Easing.OutCubic } }
    }
}
