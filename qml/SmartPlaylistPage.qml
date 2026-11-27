import QtQuick
import Slurpdrome

// A smart playlist: whatever its rules select right now.
FocusScope {
    id: page
    property string playlistId
    property var playlist: library.smartPlaylist(playlistId)
    Connections {
        target: library
        function onChanged() {
            page.playlist = library.smartPlaylist(page.playlistId)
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
        subtitle: qsTr("Smart playlist") + " · " + qsTr("%n track(s)", "", tracks.count)
        IconButton { icon: "play"; label: qsTr("Play"); onClicked: tracks.playFrom(0) }
        IconButton { icon: "shuffle"; label: qsTr("Shuffle"); onClicked: tracks.shuffle() }
        IconButton { icon: "edit"; label: qsTr("Edit the rules"); onClicked: win.openSmartEditor(page.playlistId) }
    }
    SongList {
        id: tracks
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        context: "playlist"
        model: LibraryModel { kind: "smartSongs"; arg: page.playlistId }
    }
    Text {
        anchors.centerIn: tracks
        visible: tracks.count === 0
        text: qsTr("No track matches these rules")
        color: Theme.textDim
        font.pixelSize: Theme.body
    }
}
