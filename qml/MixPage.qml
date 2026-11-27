import QtQuick
import Slurpdrome

// One mix: its colours across the top, what it is, and the tracks it picked this time.
FocusScope {
    id: page
    property string mixKey
    property int tint: 0
    property var mix: mixes.mix(mixKey)
    readonly property var colours: Theme.mixGradients[tint % Theme.mixGradients.length]
    Connections {
        target: mixes
        function onChanged() { page.mix = mixes.mix(page.mixKey); tracks.model.songIds = mixes.songIds(page.mixKey) }
    }

    Rectangle {   // the mix's gradient washes down from the top
        width: parent.width
        height: 300
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.rgba(Qt.color(page.colours[0]).r, Qt.color(page.colours[0]).g, Qt.color(page.colours[0]).b, 0.55) }
            GradientStop { position: 0.6; color: Qt.rgba(Qt.color(page.colours[1]).r, Qt.color(page.colours[1]).g, Qt.color(page.colours[1]).b, 0.22) }
            GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0) }
        }
    }
    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: ""
        IconButton { icon: "spark"; label: qsTr("New mixes"); enabled: !mixes.loading; onClicked: mixes.refresh(true) }
    }
    SongList {
        id: tracks
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        model: LibraryModel { kind: "list"; songIds: mixes.songIds(page.mixKey) }
        function playFrom(row) { mixes.play(page.mixKey, false, row) }
        function shuffle() { mixes.play(page.mixKey, true) }
        Keys.onUpPressed: (event) => {
            if (currentIndex <= 0 && headerItem) headerItem.focusButtons()
            else event.accepted = false
        }
        header: Item {
            width: tracks.width
            height: 196
            function focusButtons() { playButton.forceActiveFocus() }
            MixCard {
                id: tile
                x: Theme.pad - 8
                title: page.mix.title || ""
                subtitle: ""
                covers: page.mix.coverArts || []
                tint: page.tint
                coverSize: 168
                height: coverSize + 16
            }
            Column {
                anchors { left: tile.right; leftMargin: Theme.pad; right: parent.right; rightMargin: Theme.pad; top: parent.top; topMargin: 12 }
                spacing: 6
                Text {
                    width: parent.width
                    text: qsTr("Mix")
                    color: Theme.textDim
                    font.pixelSize: Theme.small
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.8
                    font.capitalization: Font.AllUppercase
                }
                Text {
                    width: parent.width
                    text: page.mix.title || ""
                    color: Theme.text
                    font.pixelSize: Theme.headline
                    font.weight: Font.Bold
                    font.letterSpacing: -0.4
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: (page.mix.subtitle || "") + " · " + qsTr("%n track(s)", "", tracks.count)
                    color: Theme.textDim
                    font.pixelSize: Theme.small + 1
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
                Row {
                    spacing: 8
                    topPadding: 6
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
                        onClicked: tracks.shuffle()
                        KeyNavigation.down: tracks
                    }
                }
            }
        }
    }
}
