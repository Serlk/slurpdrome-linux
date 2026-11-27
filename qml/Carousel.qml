import QtQuick
import Slurpdrome

// A titled horizontal strip of album covers (one section of the home page).
FocusScope {
    id: root
    property string title
    property string sort
    property bool current: false
    property bool mixMode: false        // the strip shows the mixes instead of albums
    readonly property int count: strip.count
    width: parent ? parent.width : 0
    height: count > 0 ? (mixMode ? 274 : 268) : 0
    visible: count > 0

    Text {
        id: heading
        x: Theme.pad
        y: 8
        text: root.title
        color: Theme.text
        font.pixelSize: Theme.title
        font.weight: Font.Bold
        font.letterSpacing: -0.2
    }
    ListView {
        id: strip
        anchors { top: heading.bottom; topMargin: 4; left: parent.left; right: parent.right; bottom: parent.bottom }
        orientation: ListView.Horizontal
        focus: true
        clip: true
        leftMargin: 8
        rightMargin: 8
        keyNavigationEnabled: true
        highlightMoveDuration: 120
        LibraryModel { id: albums; kind: root.mixMode ? "" : "albums"; sort: root.sort; limit: 24 }
        model: root.mixMode ? mixes.list : albums
        function entry(i) { albums.count; return root.mixMode ? mixes.list[i] : albums.get(i) }
        function open(i) {
            var e = entry(i)
            if (!e) return
            if (root.mixMode) win.openMix(e.key, i); else win.openAlbum(e.id)
        }
        delegate: Loader {
            id: slot
            required property int index
            // one of two looks: a mix is a gradient tile with its name on it, an album is a cover
            readonly property var entry: strip.entry(index) || ({})
            readonly property bool isCurrent: ListView.isCurrentItem && strip.activeFocus
            sourceComponent: root.mixMode ? mixTile : albumTile
            Component {
                id: mixTile
                MixCard {
                    title: slot.entry.title || ""
                    subtitle: slot.entry.subtitle || ""
                    covers: slot.entry.coverArts || []
                    tint: slot.index
                    current: slot.isCurrent
                    onActivated: { strip.currentIndex = slot.index; win.openMix(slot.entry.key, slot.index) }
                    onMenuRequested: { strip.currentIndex = slot.index; win.showActions(slot.entry) }
                }
            }
            Component {
                id: albumTile
                Card {
                    title: slot.entry.title || ""
                    subtitle: slot.entry.subtitle || ""
                    art: slot.entry.coverArt || ""
                    current: slot.isCurrent
                    onActivated: { strip.currentIndex = slot.index; strip.open(slot.index) }
                    onMenuRequested: { strip.currentIndex = slot.index; win.showActions(slot.entry) }
                }
            }
        }
        Keys.onReturnPressed: if (currentIndex >= 0) open(currentIndex)
        Keys.onEnterPressed: if (currentIndex >= 0) open(currentIndex)
        Keys.onPressed: (event) => {
            if ((event.key === Qt.Key_M || event.key === Qt.Key_Menu) && currentIndex >= 0) {
                win.showActions(entry(currentIndex))
                event.accepted = true
            }
        }
    }
}
