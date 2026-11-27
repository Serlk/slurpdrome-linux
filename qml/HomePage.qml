import QtQuick

// Home: what was added, played and liked lately — or, on a fresh install, how to begin.
FocusScope {
    id: page
    readonly property bool empty: library.albumCount === 0
    Component.onCompleted: mixes.refresh()
    Connections {
        target: library
        function onChanged() { mixes.refresh() }
    }

    PageHeader {
        id: header
        width: parent.width
        title: "Slurpdrome"
        subtitle: sync.running ? (sync.stage + (sync.done > 0 ? " · " + sync.done + (sync.total > 0 ? " / " + sync.total : "") : ""))
                               : (page.empty ? "" : qsTr("%n track(s)", "", library.songCount))
        IconButton {
            visible: !page.empty
            icon: "shuffle"
            label: qsTr("Shuffle everything")
            onClicked: player.playSongs(library.randomSongIds(200), 0)
        }
        IconButton {
            visible: !page.empty
            icon: "spark"
            label: qsTr("New mixes")
            enabled: !mixes.loading
            onClicked: mixes.refresh(true)
        }
        IconButton {
            visible: sources.count > 0
            icon: "sync"
            label: qsTr("Synchronise")
            enabled: !sync.running
            onClicked: sync.sync()
        }
    }

    // ---- nothing to show yet ----
    Column {
        visible: page.empty
        anchors.centerIn: parent
        width: Math.min(parent.width - 2 * Theme.pad, 420)
        spacing: 14
        Image {
            source: "qrc:/assets/slurpdrome.svg"
            sourceSize: Qt.size(96, 96)
            anchors.horizontalCenter: parent.horizontalCenter
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: Theme.text
            font.pixelSize: Theme.title
            font.weight: Font.DemiBold
            text: sources.count === 0 ? qsTr("Connect your Navidrome server")
                                      : (sync.running ? qsTr("Fetching your library…") : qsTr("The library is empty"))
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            color: Theme.textDim
            font.pixelSize: Theme.body
            text: sources.count === 0 ? qsTr("Your music stays on your server; Slurpdrome keeps a copy of the catalogue to browse it offline.")
                                      : (sync.running ? sync.stage : (sync.error !== "" ? sync.error : qsTr("Synchronise to fetch the catalogue from your server.")))
        }
        TextButton {
            id: firstStep
            focus: page.empty
            anchors.horizontalCenter: parent.horizontalCenter
            visible: !sync.running
            primary: true
            icon: sources.count === 0 ? "plus" : "sync"
            text: sources.count === 0 ? qsTr("Add a server") : qsTr("Synchronise")
            onClicked: sources.count === 0 ? win.openAddServer() : sync.sync()
        }
    }

    // ---- the sections ----
    ListView {
        id: sections
        visible: !page.empty
        focus: !page.empty
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        clip: true
        activeFocusOnTab: true
        keyNavigationEnabled: true
        highlightMoveDuration: 150
        cacheBuffer: 1200
        bottomMargin: win.bottomInset
        model: [
            { title: qsTr("Mixes for you"), sort: "", mix: true },
            { title: qsTr("Recently added"), sort: "recent" },
            { title: qsTr("Recently played"), sort: "played" },
            { title: qsTr("Most played"), sort: "mostPlayed" },
            { title: qsTr("Favourites"), sort: "starred" },
            { title: qsTr("Something else"), sort: "random" }
        ]
        // books that were started: one tap goes on where the listener stopped
        header: Item {
            id: books
            property var list: audiobooks.inProgress(12)
            Connections {
                target: audiobooks
                function onChanged() { books.list = audiobooks.inProgress(12) }
            }
            width: sections.width
            height: list.length > 0 ? 132 : 0
            visible: list.length > 0
            // the strip appears above what is on screen: bring it into view
            onHeightChanged: Qt.callLater(sections.positionViewAtBeginning)
            Text {
                x: Theme.pad
                y: 8
                text: qsTr("Continue listening")
                color: Theme.text
                font.pixelSize: Theme.title
                font.weight: Font.Bold
                font.letterSpacing: -0.2
            }
            ListView {
                anchors { fill: parent; topMargin: 44 }
                orientation: ListView.Horizontal
                leftMargin: Theme.pad
                rightMargin: Theme.pad
                spacing: 10
                clip: true
                model: books.list
                delegate: Rectangle {
                    id: book
                    required property var modelData
                    objectName: "book-" + modelData.albumId
                    width: Math.min(300, sections.width - 2 * Theme.pad - 24)
                    height: 76
                    radius: Theme.radiusM
                    color: activeFocus ? Theme.surfaceHighest : Theme.surfaceHigh
                    border.width: activeFocus ? 2 : 0
                    border.color: Theme.accent
                    activeFocusOnTab: true
                    Cover { id: bookCover; art: book.modelData.coverArt || ""; size: 60; x: 8; anchors.verticalCenter: parent.verticalCenter }
                    Column {
                        anchors { left: bookCover.right; leftMargin: 10; right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        spacing: 2
                        Text { width: parent.width; text: book.modelData.name; color: Theme.text; font.pixelSize: Theme.body; font.weight: Font.Medium; elide: Text.ElideRight }
                        Text { width: parent.width; text: book.modelData.artist; color: Theme.textDim; font.pixelSize: Theme.small + 1; elide: Text.ElideRight }
                        Text { width: parent.width; text: win.bookProgress(book.modelData); color: Theme.accent; font.pixelSize: Theme.small + 1; elide: Text.ElideRight }
                    }
                    TapHandler { onTapped: win.continueBook(book.modelData.albumId) }
                    TapHandler { onLongPressed: win.openAlbum(book.modelData.albumId) }
                    Keys.onReturnPressed: win.continueBook(modelData.albumId)
                    Keys.onEnterPressed: win.continueBook(modelData.albumId)
                }
            }
        }
        delegate: Carousel {
            title: modelData.title
            sort: modelData.sort
            mixMode: modelData.mix === true
        }
        // empty sections have no height: step over them
        Keys.onDownPressed: step(1)
        Keys.onUpPressed: step(-1)
        function step(d) {
            for (var i = currentIndex + d; i >= 0 && i < count; i += d) {
                var it = itemAtIndex(i)
                if (!it || it.count > 0) { currentIndex = i; return }
            }
        }
        Component.onCompleted: if (currentItem && currentItem.count === 0) step(1)
        ScrollMark { view: sections }
    }
}
