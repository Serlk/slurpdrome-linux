import QtQuick
import Slurpdrome

// Everything in one genre, with a radio that starts from it.
FocusScope {
    id: page
    property string genre

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: page.genre
        subtitle: qsTr("%n track(s)", "", tracks.count)
        IconButton { icon: "radio"; label: qsTr("Genre radio"); onClicked: { win.toast(qsTr("Building a mix…")); mixes.playInstant("genre", page.genre) } }
        IconButton { icon: "play"; label: qsTr("Play"); onClicked: tracks.playFrom(0) }
        IconButton { icon: "shuffle"; label: qsTr("Shuffle"); onClicked: tracks.shuffle() }
    }
    SongList {
        id: tracks
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        model: LibraryModel { kind: "genreSongs"; arg: page.genre }
    }
}
