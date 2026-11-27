import QtQuick
import Slurpdrome

// Search across the whole library (all sources at once, offline).
FocusScope {
    id: page
    readonly property string query: field.text.trim()
    function focusField() { field.forceActiveFocus() }

    Field {
        id: field
        focus: true
        anchors { top: parent.top; topMargin: 8; left: parent.left; right: parent.right; leftMargin: Theme.pad; rightMargin: Theme.pad }
        icon: "search"
        placeholder: qsTr("Artists, albums, tracks")
        Keys.onDownPressed: (artists.count + albums.count > 0 ? cards : results).forceActiveFocus()
        onAccepted: if (results.count > 0) results.playFrom(0)
    }

    LibraryModel { id: artists; kind: page.query === "" ? "" : "artists"; filter: page.query; limit: 12 }
    LibraryModel { id: albums; kind: page.query === "" ? "" : "albums"; filter: page.query; limit: 24 }
    LibraryModel { id: songs; kind: page.query === "" ? "" : "songs"; filter: page.query; limit: 200 }

    Text {
        anchors.centerIn: parent
        visible: page.query === "" || (results.count === 0 && cards.count === 0)
        text: page.query === "" ? qsTr("Type to search") : qsTr("Nothing matches “%1”").arg(page.query)
        color: Theme.textDim
        font.pixelSize: Theme.body
    }

    // artists and albums share one strip: artists first
    ListView {
        id: cards
        visible: count > 0
        anchors { top: field.bottom; topMargin: 6; left: parent.left; right: parent.right }
        height: visible ? 196 : 0
        orientation: ListView.Horizontal
        clip: true
        leftMargin: 8
        rightMargin: 8
        activeFocusOnTab: true
        keyNavigationEnabled: true
        highlightMoveDuration: 120
        KeyNavigation.up: field
        KeyNavigation.down: results
        readonly property int artistCount: artists.count
        model: artists.count + albums.count
        function item(i) { return i < artistCount ? artists.get(i) : albums.get(i - artistCount) }
        function open(i) {
            var it = item(i)
            if (it.type === "artist") win.openArtist(it.id); else win.openAlbum(it.id)
        }
        delegate: Card {
            readonly property var entry: cards.item(index)
            coverSize: 116
            title: entry.title || ""
            subtitle: entry.type === "artist" ? qsTr("Artist") : (entry.subtitle || "")
            art: entry.coverArt || ""
            placeholder: entry.type === "artist" ? "person" : "note"
            current: ListView.isCurrentItem && cards.activeFocus
            onActivated: { cards.currentIndex = index; cards.open(index) }
            onMenuRequested: { cards.currentIndex = index; win.showActions(entry) }
        }
        Keys.onReturnPressed: if (currentIndex >= 0) open(currentIndex)
        Keys.onEnterPressed: if (currentIndex >= 0) open(currentIndex)
    }
    SongList {
        id: results
        focus: false
        anchors { top: cards.bottom; topMargin: 4; left: parent.left; right: parent.right; bottom: parent.bottom }
        model: songs
        KeyNavigation.up: cards.visible ? cards : field
    }
}
