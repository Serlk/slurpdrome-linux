import QtQuick
import Slurpdrome

// One server playlist.
FocusScope {
    id: page
    property string playlistId
    property var playlist: library.playlist(playlistId)
    Connections {
        target: library
        function onChanged() {
            page.playlist = library.playlist(page.playlistId)
            if (!page.playlist.id)
                win.back()   // it was deleted
        }
    }

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: page.playlist.title || ""
        subtitle: qsTr("%n track(s)", "", tracks.count)
        IconButton {
            icon: "play"
            label: qsTr("Play")
            onClicked: tracks.playFrom(0)
        }
        IconButton {
            icon: "more"
            label: qsTr("Actions")
            onClicked: win.showActions({ id: page.playlistId, type: "playlist", title: page.playlist.title || "", coverArt: page.playlist.coverArt || "" })
        }
        IconButton {
            icon: "shuffle"
            label: qsTr("Shuffle")
            onClicked: tracks.shuffle()
        }
    }
    SongList {
        id: tracks
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        context: "playlist"
        model: LibraryModel { kind: "playlistSongs"; arg: page.playlistId }
        // a track's menu here starts with "remove from this playlist"
        function openActions(row) {
            if (row < 0 || row >= count)
                return
            var item = model.get(row)
            win.showActions(item, [{ icon: "trash", text: qsTr("Remove from this playlist"), run: () => library.removeFromPlaylist(page.playlistId, row) }])
        }
    }
}
