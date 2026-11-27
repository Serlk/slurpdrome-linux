import QtQuick

// A thin position mark at the right edge of a scrolling view.
Rectangle {
    property Flickable view
    parent: view
    visible: view && view.contentHeight > view.height && (view.moving || fade.running)
    onVisibleChanged: if (!visible) opacity = 1
    x: view ? view.width - width - 2 : 0
    y: view ? view.visibleArea.yPosition * view.height : 0
    z: 5
    width: 3
    height: view ? Math.max(24, view.visibleArea.heightRatio * view.height) : 0
    radius: 2
    color: Theme.textDim
    Timer { id: fade; interval: 700; running: parent.view && parent.view.moving }
}
