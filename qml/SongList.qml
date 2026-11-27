import QtQuick

// A list of tracks out of a LibraryModel. Enter or a tap plays the list from that track;
// M, Menu, a long press or the right button opens the actions for it.
ListView {
    id: view
    property bool numbered: false       // track numbers instead of covers (an album)
    property bool showAlbum: true
    property string context: ""         // what the queue is: "playlist" stops at its end, "" goes on as radio
    clip: true
    focus: true
    activeFocusOnTab: true
    keyNavigationEnabled: true
    highlightMoveDuration: 0
    cacheBuffer: 400
    bottomMargin: win.bottomInset

    function playFrom(row) { player.playSongs(view.model.ids(), row, false, view.context) }
    function shuffle() { player.playSongs(view.model.ids(), 0, true, view.context) }
    function openActions(row) {
        if (row >= 0 && row < count)
            win.showActions(view.model.get(row))
    }

    delegate: ListRow {
        width: view.width
        title: model.title
        subtitle: view.showAlbum && model.album !== "" ? model.artist + " · " + model.album : model.artist
        art: model.coverArt
        number: view.numbered ? Math.max(1, model.track) : 0
        trailing: Theme.time(model.duration * 1000)
        starred: model.starred
        download: model.downloaded
        highlighted: player.hasCurrent && player.current.id === model.id
        current: ListView.isCurrentItem && view.activeFocus
        onActivated: { view.currentIndex = index; view.playFrom(index) }
        onMenuRequested: { view.currentIndex = index; view.openActions(index) }
    }
    Keys.onReturnPressed: if (currentIndex >= 0) playFrom(currentIndex)
    Keys.onEnterPressed: if (currentIndex >= 0) playFrom(currentIndex)
    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_M || event.key === Qt.Key_Menu) {
            openActions(currentIndex)
            event.accepted = true
        }
    }
    ScrollMark { view: view }
}
