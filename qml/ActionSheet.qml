import QtQuick

// A panel of actions: what can be done with one item. On a phone it slides up from the bottom;
// on a desktop it is a menu that opens where the pointer is.
// `actions` is a list of { icon, text, run }. It follows the finger when pulled down and
// closes past a third of its height or on a fling.
FocusScope {
    id: sheet
    property string title
    property string subtitle
    property string art
    property var actions: []
    property int rating: -1             // 0 … 5 shows a row of stars; -1 hides it
    signal rated(int stars)
    property bool shown: false
    property real pull: 0               // pixels dragged down
    property bool popup: false          // a menu at the pointer rather than a sheet
    property point at
    readonly property int rowHeight: popup ? 38 : 50
    signal closed()
    function open(heading, sub, list, cover, stars) {
        rating = stars === undefined ? -1 : stars
        title = heading
        subtitle = sub
        actions = list
        art = cover || ""
        pull = 0
        popup = device.desktop
        if (popup) at = device.pointer(win)
        shown = true
        menu.currentIndex = 0
        menu.forceActiveFocus()
    }
    function close() { if (!shown) return; shown = false; closed() }
    function run(i) {
        var a = actions[i]
        close()
        if (a) a.run()
    }
    visible: shown || (popup ? panel.opacity > 0.01 : panel.y < height)

    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        opacity: sheet.popup ? 0 : sheet.shown ? 0.55 * (1 - Math.min(1, sheet.pull / Math.max(1, panel.height))) : 0
        Behavior on opacity { NumberAnimation { duration: Theme.medium } }
        // nothing behind an open sheet reacts; a tap outside closes it
        MouseArea { anchors.fill: parent; enabled: sheet.shown; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true; onClicked: sheet.close() }
        // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; enabled: sheet.shown; onTapped: sheet.close() }
    }
    Rectangle {
        id: panel
        objectName: "actionPanel"
        width: sheet.popup ? Math.min(parent.width - 16, 300) : Math.min(parent.width, 560)
        x: sheet.popup ? Math.max(8, Math.min(sheet.at.x, parent.width - width - 8)) : (parent.width - width) / 2
        height: Math.min(parent.height - (sheet.popup ? 16 : 48), heading.y + heading.height + stars.height + menu.contentHeight + (sheet.popup ? 14 : 24))
        y: sheet.popup ? Math.max(8, Math.min(sheet.at.y, parent.height - height - 8))
                       : (sheet.shown ? parent.height - height + sheet.pull : parent.height)
        opacity: !sheet.popup || sheet.shown ? 1 : 0
        Behavior on opacity { enabled: sheet.popup; NumberAnimation { duration: Theme.quick } }
        scale: sheet.popup && !sheet.shown ? 0.96 : 1
        transformOrigin: Item.TopLeft
        Behavior on scale { enabled: sheet.popup; NumberAnimation { duration: Theme.quick; easing.type: Easing.OutCubic } }
        border.width: sheet.popup ? 1 : 0
        border.color: Theme.outline
        bottomLeftRadius: sheet.popup ? 14 : 0
        bottomRightRadius: sheet.popup ? 14 : 0
        Behavior on y { enabled: !drag.active && !sheet.popup; NumberAnimation { duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate } }
        color: Theme.surfaceHigh
        topLeftRadius: sheet.popup ? 14 : 24
        topRightRadius: sheet.popup ? 14 : 24
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (wheel) => wheel.accepted = true }
        // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }
        DragHandler {
            id: drag
            enabled: !sheet.popup
            target: null
            xAxis.enabled: false
            dragThreshold: 8
            onActiveTranslationChanged: if (active) sheet.pull = Math.max(0, activeTranslation.y)
            onActiveChanged: {
                if (active) return
                if (sheet.pull > panel.height / 3 || centroid.velocity.y > 800) sheet.close()
                sheet.pull = 0
            }
        }
        Rectangle { visible: !sheet.popup; width: 40; height: 4; radius: 2; y: 8; anchors.horizontalCenter: parent.horizontalCenter; color: Theme.text; opacity: 0.25 }

        Item {
            id: heading
            y: sheet.popup ? 6 : 20
            width: parent.width
            height: sheet.popup ? 50 : 56
            Cover {
                id: headCover
                visible: sheet.art !== ""
                art: sheet.art
                size: sheet.popup ? 36 : 44
                x: Theme.pad
                anchors.verticalCenter: parent.verticalCenter
            }
            Column {
                anchors { left: headCover.visible ? headCover.right : parent.left; leftMargin: headCover.visible ? 12 : Theme.pad + 4; right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text { width: parent.width; text: sheet.title; color: Theme.text; font.pixelSize: Theme.body + 1; font.weight: Font.Bold; elide: Text.ElideRight }
                Text { width: parent.width; visible: text !== ""; text: sheet.subtitle; color: Theme.textDim; font.pixelSize: Theme.small + 1; elide: Text.ElideRight }
            }
        }
        Row {
            id: stars
            visible: sheet.rating >= 0
            height: visible ? 44 : 0
            anchors { top: heading.bottom; horizontalCenter: parent.horizontalCenter }
            spacing: 2
            Repeater {
                model: 5
                IconButton {
                    required property int index
                    icon: index < sheet.rating ? "starFilled" : "star"
                    color: index < sheet.rating ? Theme.accent : Theme.textDim
                    iconSize: 26
                    activeFocusOnTab: false
                    label: qsTr("%n star(s)", "", index + 1)
                    // the same star again takes the rating away
                    onClicked: { var n = sheet.rating === index + 1 ? 0 : index + 1; sheet.rating = n; sheet.rated(n) }
                }
            }
        }
        Rectangle { anchors { top: stars.bottom; left: parent.left; right: parent.right; leftMargin: Theme.pad; rightMargin: Theme.pad } height: 1; color: Theme.text; opacity: 0.08 }
        ListView {
            id: menu
            anchors { top: stars.bottom; topMargin: sheet.popup ? 6 : 8; left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: sheet.popup ? 6 : 8 }
            focus: true
            clip: true
            keyNavigationEnabled: true
            keyNavigationWraps: true
            highlightMoveDuration: 0
            model: sheet.actions
            delegate: Item {
                id: entry
                required property int index
                required property var modelData
                width: menu.width
                height: sheet.rowHeight
                Rectangle {
                    anchors { fill: parent; leftMargin: 8; rightMargin: 8; topMargin: 1; bottomMargin: 1 }
                    radius: Theme.radiusM
                    color: press.pressed || over.hovered ? Theme.surfaceHighest : (entry.ListView.isCurrentItem && menu.activeFocus && !sheet.popup ? Theme.surfaceHighest : "transparent")
                    border.width: entry.ListView.isCurrentItem && menu.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
                HoverHandler { id: over }
                Icon { id: glyph; name: entry.modelData.icon; size: sheet.popup ? 18 : 22; x: Theme.pad + 8; anchors.verticalCenter: parent.verticalCenter; color: Theme.textDim }
                Text {
                    anchors { left: glyph.right; leftMargin: sheet.popup ? 12 : 16; right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                    text: entry.modelData.text
                    color: Theme.text
                    font.pixelSize: sheet.popup ? Theme.body - 1 : Theme.body
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                TapHandler { id: press; onTapped: sheet.run(entry.index) }
            }
            Keys.onReturnPressed: sheet.run(currentIndex)
            Keys.onEnterPressed: sheet.run(currentIndex)
        }
    }
}
