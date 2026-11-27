import QtQuick
import Slurpdrome

// One artist: the tracks played most, their albums, and who is similar (from the server).
FocusScope {
    id: page
    property string artistId
    property var artist: library.artist(artistId)
    property var similar: []
    Component.onCompleted: library.fetchSimilarArtists(artistId)
    Connections {
        target: library
        function onChanged() { page.artist = library.artist(page.artistId) }
        function onStarChanged(id, type, starred) { if (id === page.artistId) page.artist = library.artist(page.artistId) }
        function onSimilarArtists(id, list) { if (id === page.artistId) page.similar = list }
    }
    LibraryModel { id: top; kind: "artistSongs"; arg: page.artistId; limit: 5 }

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: page.artist.title || ""
        subtitle: qsTr("%n album(s)", "", grid.count)
        IconButton { icon: "radio"; label: qsTr("Artist radio"); onClicked: { win.toast(qsTr("Building a mix…")); mixes.playInstant("artist", page.artistId) } }
        IconButton { icon: "play"; label: qsTr("Play everything by this artist"); onClicked: player.playSongs(library.artistSongIds(page.artistId), 0) }
        IconButton { icon: "shuffle"; label: qsTr("Shuffle this artist"); onClicked: player.playSongs(library.artistSongIds(page.artistId), 0, true) }
        IconButton {
            icon: page.artist.starred ? "heartFilled" : "heart"
            color: page.artist.starred ? Theme.favourite : Theme.text
            label: page.artist.starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
            onClicked: library.setStarred(page.artistId, "artist", !page.artist.starred)
        }
    }
    CardGrid {
        id: grid
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        model: LibraryModel { kind: "artistAlbums"; arg: page.artistId }
        onOpened: (item) => win.openAlbum(item.id)
        Keys.onUpPressed: (event) => {
            if (currentIndex < columns && headerItem && headerItem.focusTop()) return
            event.accepted = false
        }
        header: Column {
            width: grid.width
            function focusTop() { if (top.count === 0) return false; topTracks.itemAt(0).forceActiveFocus(); return true }
            Text {
                visible: top.count > 0
                x: Theme.pad; height: 40; verticalAlignment: Text.AlignVCenter
                text: qsTr("Popular")
                color: Theme.text; font.pixelSize: Theme.title; font.weight: Font.Bold
            }
            Repeater {
                id: topTracks
                model: top
                ListRow {
                    width: grid.width
                    title: model.title
                    subtitle: model.album
                    art: model.coverArt
                    trailing: Theme.time(model.duration * 1000)
                    starred: model.starred
                    download: model.downloaded
                    highlighted: player.hasCurrent && player.current.id === model.id
                    current: activeFocus
                    activeFocusOnTab: true
                    Keys.onReturnPressed: activated()
                    Keys.onEnterPressed: activated()
                    Keys.onDownPressed: index + 1 < top.count ? topTracks.itemAt(index + 1).forceActiveFocus() : grid.forceActiveFocus()
                    Keys.onUpPressed: if (index > 0) topTracks.itemAt(index - 1).forceActiveFocus()
                    onActivated: player.playSongs(top.ids(), index)
                    onMenuRequested: win.showActions(top.get(index))
                }
            }
            Text {
                visible: page.similar.length > 0
                x: Theme.pad; height: 44; verticalAlignment: Text.AlignVCenter
                text: qsTr("Similar artists")
                color: Theme.text; font.pixelSize: Theme.title; font.weight: Font.Bold
            }
            ListView {
                visible: page.similar.length > 0
                width: grid.width
                height: visible ? 168 : 0
                orientation: ListView.Horizontal
                leftMargin: 8
                rightMargin: 8
                clip: true
                model: page.similar
                delegate: Card {
                    required property var modelData
                    coverSize: 104
                    round: true
                    placeholder: "person"
                    title: modelData.title
                    subtitle: ""
                    art: modelData.coverArt || ""
                    onActivated: win.openArtist(modelData.id)
                }
            }
            Text {
                x: Theme.pad; height: 44; verticalAlignment: Text.AlignVCenter
                text: qsTr("Albums")
                color: Theme.text; font.pixelSize: Theme.title; font.weight: Font.Bold
            }
        }
    }
}
