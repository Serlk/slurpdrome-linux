import QtQuick

// Albums or artists as a grid of covers. Arrows move, Enter opens, M opens the actions.
GridView {
    id: view
    readonly property int columns: Math.max(2, Math.floor(width / 172))
    signal opened(var item)
    clip: true
    focus: true
    activeFocusOnTab: true
    keyNavigationEnabled: true
    highlightMoveDuration: 0
    cellWidth: Math.floor(width / columns)
    cellHeight: cellWidth - 16 + 62
    cacheBuffer: 400
    bottomMargin: win.bottomInset

    delegate: Item {
        width: view.cellWidth
        height: view.cellHeight
        Card {
            anchors.centerIn: parent
            coverSize: view.cellWidth - 16
            title: model.title
            subtitle: model.type === "artist" ? qsTr("%n album(s)", "", model.count) : model.subtitle
            art: model.coverArt
            placeholder: model.type === "artist" ? "person" : "note"
            round: model.type === "artist"
            current: parent.GridView.isCurrentItem && view.activeFocus
            onActivated: { view.currentIndex = index; view.opened(view.model.get(index)) }
            onMenuRequested: { view.currentIndex = index; win.showActions(view.model.get(index)) }
        }
    }
    Keys.onReturnPressed: if (currentIndex >= 0) opened(model.get(currentIndex))
    Keys.onEnterPressed: if (currentIndex >= 0) opened(model.get(currentIndex))
    Keys.onPressed: (event) => {
        if ((event.key === Qt.Key_M || event.key === Qt.Key_Menu) && currentIndex >= 0) {
            win.showActions(model.get(currentIndex))
            event.accepted = true
        }
    }
    ScrollMark { view: view }
}
