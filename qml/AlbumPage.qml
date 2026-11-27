import QtQuick
import Slurpdrome

// One album: cover, facts, play buttons, the track list.
FocusScope {
    id: page
    property string albumId
    property var album: library.album(albumId)
    // an audiobook that was started: where to go on
    property var resume: audiobooks.isBookAlbum(albumId) ? audiobooks.resume(albumId) : ({})
    Connections {
        target: audiobooks
        function onChanged() { page.resume = audiobooks.isBookAlbum(page.albumId) ? audiobooks.resume(page.albumId) : ({}) }
    }
    Connections {
        target: library
        function onChanged() { page.album = library.album(page.albumId) }
        function onStarChanged(id, type, starred) { if (id === page.albumId) page.album = library.album(page.albumId) }
    }

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: qsTr("Album")
        IconButton {
            icon: page.album.starred ? "heartFilled" : "heart"
            checked: page.album.starred === true
            label: page.album.starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
            onClicked: library.setStarred(page.albumId, "album", !page.album.starred)
        }
    }
    SongList {
        id: tracks
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        numbered: true
        showAlbum: false
        model: LibraryModel { kind: "albumSongs"; arg: page.albumId }
        // Up from the first track goes to the buttons in the header
        Keys.onUpPressed: (event) => {
            if (currentIndex <= 0 && headerItem) headerItem.focusButtons()
            else event.accepted = false
        }
        header: Item {
            width: tracks.width
            height: 196 + (continueButton.visible ? 54 : 0)
            function focusButtons() { playButton.forceActiveFocus() }
            Cover {
                id: cover
                art: page.album.coverArt || ""
                size: 168
                x: Theme.pad
                y: 8
            }
            Column {
                anchors { left: cover.right; leftMargin: Theme.pad; right: parent.right; rightMargin: Theme.pad; top: cover.top }
                spacing: 6
                Text {
                    width: parent.width
                    text: page.album.title || ""
                    color: Theme.text
                    font.pixelSize: Theme.big - 4
                    font.weight: Font.DemiBold
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: page.album.artist || ""
                    color: Theme.accent
                    font.pixelSize: Theme.body + 1
                    elide: Text.ElideRight
                    TapHandler { onTapped: if (page.album.artistId) win.openArtist(page.album.artistId) }
                }
                Text {
                    width: parent.width
                    color: Theme.textDim
                    font.pixelSize: Theme.small + 1
                    elide: Text.ElideRight
                    text: (page.album.year > 0 ? page.album.year + " · " : "") + qsTr("%n track(s)", "", tracks.count)
                          + (page.album.duration > 0 ? " · " + Theme.time(page.album.duration * 1000) : "")
                }
                Row {
                    spacing: 8
                    topPadding: 8
                    TextButton {
                        id: playButton
                        primary: true
                        icon: "play"
                        text: qsTr("Play")
                        onClicked: tracks.playFrom(0)
                        KeyNavigation.right: shuffleButton
                        KeyNavigation.down: tracks
                    }
                    TextButton {
                        id: shuffleButton
                        icon: "shuffle"
                        text: qsTr("Shuffle")
                        onClicked: player.playSongs(tracks.model.ids(), 0, true)
                        KeyNavigation.down: tracks
                    }
                }
            }
            TextButton {
                id: continueButton
                objectName: "continueBook"
                visible: page.resume.songId !== undefined
                x: Theme.pad
                y: 190
                width: parent.width - 2 * Theme.pad
                icon: "play"
                text: page.resume.finished ? qsTr("Finished — listen again")
                                           : qsTr("Continue: %1").arg(win.bookProgress(page.resume))
                onClicked: win.continueBook(page.albumId)
                KeyNavigation.down: tracks
            }
        }
    }
}
