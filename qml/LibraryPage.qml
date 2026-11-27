import QtQuick
import Slurpdrome

// The whole library: albums, artists, tracks, playlists — each with a filter.
FocusScope {
    id: page
    property int tab: 0

    readonly property var sorts: ["name", "recent", "year", "artist"]
    readonly property var sortNames: [qsTr("By name"), qsTr("Newest first"), qsTr("By year"), qsTr("By artist")]

    PageHeader {
        id: header
        width: parent.width
        title: qsTr("Library")
        subtitle: [qsTr("%n album(s)", "", albums.count), qsTr("%n artist(s)", "", artists.count),
                   qsTr("%n track(s)", "", songs.count), qsTr("%n track(s)", "", favourites.count),
                   qsTr("%n genre(s)", "", genres.count), qsTr("%n playlist(s)", "", playlists.count),
                   downloads.pending > 0 ? (downloads.waitingForNetwork ? qsTr("%n waiting for Wi-Fi", "", downloads.pending)
                                                                         : qsTr("%n downloading", "", downloads.pending))
                                         : qsTr("%n track(s)", "", downloaded.count)][page.tab]
        TextButton {
            visible: page.tab === 0
            icon: "down"
            text: page.sortNames[Math.max(0, page.sorts.indexOf(settings.albumSort))]
            onClicked: sortMenu.open()
            Dropdown {
                id: sortMenu
                x: parent.width - width
                y: parent.height + 4
                names: page.sortNames
                index: Math.max(0, page.sorts.indexOf(settings.albumSort))
                onPicked: (i) => settings.albumSort = page.sorts[i]
            }
        }
        TextButton {
            visible: page.tab === 6 && downloads.failed > 0
            icon: "sync"
            text: qsTr("Retry %1 failed").arg(downloads.failed)
            onClicked: downloads.retryFailed()
        }
        IconButton {
            visible: page.tab === 6 && downloaded.count > 0
            icon: "shuffle"
            label: qsTr("Shuffle these tracks")
            onClicked: player.playSongs(downloaded.ids(), 0, true)
        }
        TextButton {
            visible: page.tab === 5
            icon: "plus"
            text: qsTr("Smart playlist")
            onClicked: win.openSmartEditor("")
        }
        IconButton {
            visible: page.tab === 3 && favourites.count > 0
            icon: "shuffle"
            label: qsTr("Shuffle these tracks")
            onClicked: player.playSongs(favourites.ids(), 0, true)
        }
        IconButton {
            visible: page.tab === 2 && songs.count > 0
            icon: "shuffle"
            label: qsTr("Shuffle these tracks")
            onClicked: player.playSongs(songs.ids(), 0, true)
        }
    }
    Tabs {
        id: tabs
        anchors { top: header.bottom; left: parent.left; right: parent.right }
        labels: [qsTr("Albums"), qsTr("Artists"), qsTr("Tracks"), qsTr("Favourites"), qsTr("Genres"), qsTr("Playlists"), qsTr("Downloads")]
        index: page.tab
        onIndexChanged: page.tab = index
        KeyNavigation.down: filter
    }
    Field {
        id: filter
        anchors { top: tabs.bottom; topMargin: 6; left: parent.left; right: parent.right; leftMargin: Theme.pad; rightMargin: Theme.pad }
        icon: "search"
        placeholder: qsTr("Filter")
        Keys.onDownPressed: content.item.forceActiveFocus()
        onAccepted: content.item.forceActiveFocus()
    }

    LibraryModel { id: albums; kind: "albums"; sort: settings.albumSort; filter: page.tab === 0 ? filter.text : "" }
    LibraryModel { id: artists; kind: "artists"; filter: page.tab === 1 ? filter.text : "" }
    LibraryModel { id: songs; kind: "songs"; filter: page.tab === 2 ? filter.text : "" }
    LibraryModel { id: favourites; kind: "songs"; sort: "starred"; filter: page.tab === 3 ? filter.text : "" }
    LibraryModel { id: genres; kind: "genres"; filter: page.tab === 4 ? filter.text : "" }
    LibraryModel { id: playlists; kind: "playlists"; filter: page.tab === 5 ? filter.text : "" }
    LibraryModel { id: downloaded; kind: "songs"; sort: "downloaded"; filter: page.tab === 6 ? filter.text : "" }

    Loader {
        id: content
        focus: true
        anchors { top: filter.bottom; topMargin: 6; left: parent.left; right: parent.right; bottom: parent.bottom }
        sourceComponent: [albumGrid, artistGrid, songList, favouriteList, genreList, playlistList, downloadList][page.tab]
        onLoaded: item.forceActiveFocus()
    }
    Text {
        anchors.centerIn: content
        visible: content.item && content.item.count === 0
        text: filter.text !== "" ? qsTr("Nothing matches “%1”").arg(filter.text)
            : page.tab === 3 ? qsTr("No favourites yet — the heart in the player or F adds the current track")
            : page.tab === 6 ? qsTr("Nothing downloaded yet — use “Download” or “Keep offline” in an item's actions")
            : qsTr("Nothing here yet")
        width: parent.width - 2 * Theme.pad
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        color: Theme.textDim
        font.pixelSize: Theme.body
    }

    Component {
        id: albumGrid
        CardGrid { model: albums; onOpened: (item) => win.openAlbum(item.id); KeyNavigation.up: filter }
    }
    Component {
        id: artistGrid
        CardGrid { model: artists; onOpened: (item) => win.openArtist(item.id); KeyNavigation.up: filter }
    }
    Component {
        id: songList
        SongList { model: songs; KeyNavigation.up: filter }
    }
    Component {
        id: favouriteList
        SongList { model: favourites; KeyNavigation.up: filter }
    }
    Component {
        id: genreList
        ListView {
            id: genreView
            clip: true
            focus: true
            activeFocusOnTab: true
            keyNavigationEnabled: true
            highlightMoveDuration: 0
            bottomMargin: win.bottomInset
            model: genres
            KeyNavigation.up: filter
            delegate: ListRow {
                width: genreView.width
                title: model.title
                subtitle: qsTr("%n track(s)", "", model.count)
                art: model.coverArt
                placeholder: "tag"
                current: ListView.isCurrentItem && genreView.activeFocus
                onActivated: { genreView.currentIndex = index; win.openGenre(model.id) }
                onMenuRequested: { genreView.currentIndex = index; win.showActions(genreView.model.get(index)) }
            }
            Keys.onReturnPressed: if (currentIndex >= 0) win.openGenre(model.get(currentIndex).id)
            Keys.onEnterPressed: if (currentIndex >= 0) win.openGenre(model.get(currentIndex).id)
        }
    }
    Component {
        id: downloadList
        SongList { model: downloaded; KeyNavigation.up: filter }
    }
    Component {
        id: playlistList
        ListView {
            id: lists
            clip: true
            focus: true
            activeFocusOnTab: true
            keyNavigationEnabled: true
            highlightMoveDuration: 0
            model: playlists
            bottomMargin: win.bottomInset
            KeyNavigation.up: filter
            function open(row) {
                var it = lists.model.get(row)
                if (it.type === "smart") win.openSmartPlaylist(it.id.replace("smart~", ""))
                else if (it.type === "local") win.openLocalPlaylist(it.id.replace("device~", ""))
                else win.openPlaylist(it.id)
            }
            delegate: ListRow {
                width: lists.width
                title: model.title
                subtitle: model.type === "smart" ? qsTr("Smart playlist")
                        : (model.type === "local" ? qsTr("On this device") + " · " : "") + qsTr("%n track(s)", "", model.count) + (model.duration > 0 ? " · " + Theme.time(model.duration * 1000) : "")
                art: model.coverArt
                placeholder: model.type === "smart" ? "spark" : model.type === "local" ? "note" : "list"
                current: ListView.isCurrentItem && lists.activeFocus
                onActivated: { lists.currentIndex = index; lists.open(index) }
                onMenuRequested: { lists.currentIndex = index; win.showActions(lists.model.get(index)) }
            }
            Keys.onReturnPressed: if (currentIndex >= 0) open(currentIndex)
            Keys.onEnterPressed: if (currentIndex >= 0) open(currentIndex)
            Keys.onPressed: (event) => {
                if ((event.key === Qt.Key_M || event.key === Qt.Key_Menu) && currentIndex >= 0) {
                    win.showActions(model.get(currentIndex))
                    event.accepted = true
                }
            }
        }
    }
}
