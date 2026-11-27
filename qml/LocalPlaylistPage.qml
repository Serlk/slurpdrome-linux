import QtQuick
import Slurpdrome

// A playlist kept on this device: tracks of any source, in an order the listener sets.
FocusScope {
    id: page
    property string playlistId
    property var playlist: library.localPlaylist(playlistId)
    readonly property var asItem: ({ id: "device~" + playlistId, type: "local", title: playlist.name || "" })
    Connections {
        target: library
        function onChanged() {
            page.playlist = library.localPlaylist(page.playlistId)
            if (!page.playlist.id)
                win.back()   // it was deleted
        }
    }

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: page.playlist.name || ""
        subtitle: qsTr("On this device") + " · " + qsTr("%n track(s)", "", tracks.count)
                  + (page.playlist.duration > 0 ? " · " + Theme.time(page.playlist.duration * 1000) : "")
        IconButton {
            icon: "play"
            label: qsTr("Play")
            onClicked: tracks.playFrom(0)
        }
        IconButton {
            icon: "more"
            label: qsTr("Actions")
            onClicked: win.showActions(page.asItem)
        }
        IconButton {
            icon: "shuffle"
            label: qsTr("Shuffle")
            onClicked: tracks.shuffle()
        }
    }
    Text {
        anchors.centerIn: parent
        width: parent.width - 4 * Theme.pad
        visible: tracks.count === 0
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        text: qsTr("Empty so far — “Add to a playlist” in a track's actions puts it here")
        color: Theme.textDim
        font.pixelSize: Theme.body
    }
    SongList {
        id: tracks
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        context: "playlist"
        model: LibraryModel { kind: "localSongs"; arg: page.playlistId }
        // a track's menu here starts with its place in this playlist
        function openActions(row) {
            if (row < 0 || row >= count)
                return
            var extra = [{ icon: "trash", text: qsTr("Remove from this playlist"), run: () => library.removeFromLocalPlaylist(page.playlistId, row) }]
            if (row > 0)
                extra.push({ icon: "up", text: qsTr("Move up"), run: () => library.moveInLocalPlaylist(page.playlistId, row, row - 1) })
            if (row < count - 1)
                extra.push({ icon: "down", text: qsTr("Move down"), run: () => library.moveInLocalPlaylist(page.playlistId, row, row + 1) })
            win.showActions(model.get(row), extra)
        }
    }
}
