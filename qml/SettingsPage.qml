import QtQuick

// Sources, synchronisation, playback and appearance.
FocusScope {
    id: page
    readonly property var rates: [0, 320, 192, 128, 96]
    readonly property var qualityNames: [qsTr("Original"), "Opus 320", "Opus 192", "Opus 128", "Opus 96"]
    property real cacheMb: app.cacheMegabytes()
    function refreshStorage() { cacheMb = app.cacheMegabytes() }
    function megabytes(mb) { return mb >= 1024 ? (mb / 1024).toFixed(1) + " GB" : Math.round(mb) + " MB" }
    Connections {
        target: player
        function onCurrentChanged() { page.refreshStorage() }
    }

    PageHeader {
        id: header
        width: parent.width
        title: qsTr("Settings")
        IconButton { icon: "list"; label: qsTr("Keyboard shortcuts"); onClicked: win.showHelp() }
    }
    Flickable {
        id: scroll
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        contentHeight: body.height + 24 + win.bottomInset
        clip: true
        // keep the control that has the keyboard focus in view
        function reveal(item) {
            var y = item.mapToItem(body, 0, 0).y
            if (y < contentY) contentY = Math.max(0, y - 8)
            else if (y + item.height > contentY + height) contentY = y + item.height - height + 8
        }
        Connections {
            target: win
            function onActiveFocusItemChanged() {
                var it = win.activeFocusItem
                for (var p = it; p; p = p.parent)
                    if (p === body) { scroll.reveal(it); return }
            }
        }

        Column {
            id: body
            width: scroll.width

            Text { x: Theme.pad; height: 34; verticalAlignment: Text.AlignBottom; text: qsTr("Servers"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Repeater {
                model: sources.list
                Item {
                    id: sourceRow
                    required property var modelData
                    width: body.width
                    height: 60
                    Column {
                        anchors { left: parent.left; leftMargin: Theme.pad; right: removeButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        spacing: 2
                        Text { width: parent.width; text: sourceRow.modelData.name; color: Theme.text; font.pixelSize: Theme.body; elide: Text.ElideRight }
                        Text {
                            width: parent.width
                            text: sourceRow.modelData.server ? sourceRow.modelData.username + " @ " + sourceRow.modelData.baseUrl
                                                             : app.localFolders().join(", ")
                            color: Theme.textDim
                            font.pixelSize: Theme.small + 1
                            elide: Text.ElideMiddle
                        }
                    }
                    TextButton {
                        id: removeButton
                        anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                        danger: true
                        icon: "trash"
                        text: armed ? qsTr("Really remove?") : qsTr("Remove")
                        // removing drops this server's part of the library: ask twice
                        property bool armed: false
                        onClicked: { if (armed) app.removeSource(sourceRow.modelData.id); else armed = true }
                        onActiveFocusChanged: if (!activeFocus) armed = false
                    }
                }
            }
            Item {
                width: body.width
                height: 56
                Row {
                    x: Theme.pad
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8
                    TextButton {
                        id: addButton
                        focus: true
                        primary: sources.count === 0
                        icon: "plus"
                        text: qsTr("Add a server")
                        onClicked: win.openAddServer()
                        KeyNavigation.right: syncButton
                    }
                    TextButton {
                        id: syncButton
                        visible: sources.count > 0
                        icon: "sync"
                        text: sync.running ? qsTr("Stop") : qsTr("Synchronise now")
                        onClicked: sync.running ? sync.cancel() : sync.sync()
                    }
                }
            }
            Text {
                x: Theme.pad
                width: body.width - 2 * Theme.pad
                visible: sources.count > 0
                bottomPadding: 8
                wrapMode: Text.WordWrap
                color: sync.error !== "" && !sync.running ? Theme.danger : Theme.textDim
                font.pixelSize: Theme.small + 1
                text: sync.running ? sync.stage + (sync.done > 0 ? " · " + sync.done + (sync.total > 0 ? " / " + sync.total : "") : "")
                    : sync.error !== "" ? sync.error
                    : sync.lastSync > 0 ? qsTr("Last synchronised %1").arg(Qt.formatDateTime(new Date(sync.lastSync), Qt.locale().dateTimeFormat(Locale.ShortFormat)))
                    : qsTr("Not synchronised yet")
            }
            Choice {
                id: localChoice
                width: body.width
                label: qsTr("Music on this device")
                hint: on ? app.localFolders().join(", ") : qsTr("Files in your Music folder join the library")
                property bool on: { sources.count; return app.localMusic() }
                names: [qsTr("Off"), qsTr("On")]
                index: on ? 1 : 0
                onPicked: (i) => app.setLocalMusic(i === 1, i === 1 ? app.localFolders() : [])
            }
            Item {
                visible: localChoice.on
                width: body.width
                height: visible ? 52 : 0
                TextButton {
                    x: Theme.pad
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "edit"
                    text: qsTr("Folders…")
                    onClicked: win.ask(qsTr("Folders with music"), qsTr("Paths, separated by ;"), app.localFolders().join("; "),
                                       (text) => app.setLocalMusic(true, text.split(";").map((p) => p.trim()).filter((p) => p !== "")))
                }
            }
            Choice {
                width: body.width
                label: qsTr("Synchronise automatically")
                property var hours: [0, 6, 12, 24, 72]
                names: [qsTr("Never"), qsTr("Every 6 hours"), qsTr("Every 12 hours"), qsTr("Daily"), qsTr("Every 3 days")]
                index: Math.max(0, hours.indexOf(settings.autoSyncHours))
                onPicked: (i) => settings.autoSyncHours = hours[i]
            }

            Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: qsTr("Streaming"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Choice {
                width: body.width
                label: qsTr("Quality on Wi-Fi")
                hint: qsTr("Applies from the next track")
                names: page.qualityNames
                index: Math.max(0, page.rates.indexOf(settings.maxBitRate))
                onPicked: (i) => settings.maxBitRate = page.rates[i]
            }
            Choice {
                width: body.width
                label: qsTr("Quality on mobile data")
                hint: qsTr("When the network is metered")
                names: page.qualityNames
                index: Math.max(0, page.rates.indexOf(settings.maxBitRateMobile))
                onPicked: (i) => settings.maxBitRateMobile = page.rates[i]
            }
            Choice {
                width: body.width
                label: qsTr("Stream cache")
                hint: qsTr("Played tracks stay on the device; the oldest go first")
                property var sizes: [0, 512, 1024, 2048, 5120, 10240, 20480, 51200, 102400]
                names: [qsTr("Off"), "512 MB", "1 GB", "2 GB", "5 GB", "10 GB", "20 GB", "50 GB", "100 GB"]
                index: Math.max(0, sizes.indexOf(settings.streamCacheMb))
                onPicked: (i) => { settings.streamCacheMb = sizes[i]; page.refreshStorage() }
            }
            Item {
                width: body.width
                height: 52
                Text {
                    anchors { left: parent.left; leftMargin: Theme.pad; right: clearCache.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    text: qsTr("In the cache: %1").arg(page.megabytes(page.cacheMb))
                    color: Theme.textDim
                    font.pixelSize: Theme.small + 1
                    elide: Text.ElideRight
                }
                TextButton {
                    id: clearCache
                    anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                    icon: "trash"
                    text: qsTr("Clear the cache")
                    enabled: page.cacheMb > 0.01
                    onClicked: { app.clearCache(); page.refreshStorage() }
                }
            }

            Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: qsTr("Offline"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Choice {
                width: body.width
                label: qsTr("Download quality")
                hint: qsTr("For tracks downloaded from now on")
                names: page.qualityNames
                index: Math.max(0, page.rates.indexOf(settings.downloadBitRate))
                onPicked: (i) => settings.downloadBitRate = page.rates[i]
            }
            Choice {
                width: body.width
                label: qsTr("Download over")
                hint: downloads.waitingForNetwork ? qsTr("%n track(s) waiting for Wi-Fi", "", downloads.pending) : ""
                names: [qsTr("Wi-Fi only"), qsTr("Any network")]
                index: settings.downloadNetwork
                onPicked: (i) => settings.downloadNetwork = i
            }
            Choice {
                width: body.width
                label: qsTr("Download favourites automatically")
                hint: qsTr("Every track you like is kept on the device")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.autoDownloadFavorites ? 1 : 0
                onPicked: (i) => settings.autoDownloadFavorites = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Offline mode")
                hint: qsTr("Play only what is on the device; no network use")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.offlineMode ? 1 : 0
                onPicked: (i) => settings.offlineMode = i === 1
            }
            Item {
                width: body.width
                height: 52
                Text {
                    anchors { left: parent.left; leftMargin: Theme.pad; right: deleteDownloads.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    text: qsTr("%n track(s) downloaded", "", downloads.finished) + " · " + page.megabytes(downloads.usedBytes / 1048576)
                          + (downloads.pending > 0 ? " · " + qsTr("%n in the queue", "", downloads.pending) : "")
                    color: Theme.textDim
                    font.pixelSize: Theme.small + 1
                    elide: Text.ElideRight
                }
                TextButton {
                    id: deleteDownloads
                    anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                    danger: true
                    icon: "trash"
                    property bool armed: false
                    text: armed ? qsTr("Really delete?") : qsTr("Delete all")
                    enabled: downloads.finished + downloads.pending + downloads.failed > 0
                    onClicked: { if (armed) { downloads.deleteAll(); armed = false } else armed = true }
                    onActiveFocusChanged: if (!activeFocus) armed = false
                }
            }

            Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: qsTr("Playback"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Choice {
                width: body.width
                label: qsTr("ReplayGain")
                hint: qsTr("Evens out loudness; only ever turns tracks down")
                names: [qsTr("Off"), qsTr("Track"), qsTr("Album")]
                index: settings.replayGain
                onPicked: (i) => settings.replayGain = i
            }
            Choice {
                width: body.width
                label: qsTr("Report plays to the server")
                hint: qsTr("Play counts and “now playing” (scrobbling)")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.scrobble ? 1 : 0
                onPicked: (i) => settings.scrobble = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Keep playing when the queue ends")
                hint: qsTr("Similar music follows albums and searches; your own playlists stop")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.autoplay ? 1 : 0
                onPicked: (i) => settings.autoplay = i === 1
            }
            Item {
                id: eqRow
                objectName: "equalizerRow"
                width: body.width
                height: 64
                activeFocusOnTab: true
                Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
                Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
                Keys.onReturnPressed: win.openEqualizer()
                Keys.onEnterPressed: win.openEqualizer()
                Rectangle {
                    anchors { fill: parent; leftMargin: 6; rightMargin: 6; topMargin: 1; bottomMargin: 1 }
                    radius: Theme.radius
                    color: eqRow.activeFocus ? Theme.surfaceHigh : "transparent"
                    border.width: eqRow.activeFocus ? 2 : 0
                    border.color: Theme.accent
                }
                Column {
                    anchors { left: parent.left; leftMargin: Theme.pad; right: eqValue.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Text { width: parent.width; text: qsTr("Equaliser"); color: Theme.text; font.pixelSize: Theme.body; elide: Text.ElideRight }
                    Text { width: parent.width; text: qsTr("Profiles, headphone corrections (AutoEq), per output device"); color: Theme.textDim; font.pixelSize: Theme.small + 1; elide: Text.ElideRight }
                }
                Text {
                    id: eqValue
                    anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                    text: equalizer.enabled ? equalizer.activeName : qsTr("Off")
                    color: Theme.accent
                    font.pixelSize: Theme.body
                    font.weight: Font.Medium
                }
                TapHandler { onTapped: win.openEqualizer() }
            }
            Choice {
                width: body.width
                label: qsTr("Crossfade")
                hint: qsTr("Tracks blend into each other; albums stay gapless")
                property var seconds: [0, 2, 4, 6, 8, 10, 12]
                names: seconds.map((s) => s === 0 ? qsTr("Off") : qsTr("%n second(s)", "", s))
                index: Math.max(0, seconds.indexOf(settings.crossfadeSec))
                onPicked: (i) => settings.crossfadeSec = seconds[i]
            }
            Choice {
                width: body.width
                label: qsTr("Playback speed")
                property var speeds: [0.5, 0.75, 1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3]
                names: speeds.map((s) => "×" + s)
                index: { var best = 2; for (var i = 0; i < speeds.length; ++i) if (Math.abs(speeds[i] - settings.playbackSpeed) < 0.01) best = i; return best }
                onPicked: (i) => settings.playbackSpeed = speeds[i]
            }
            Choice {
                width: body.width
                label: qsTr("Skip silence")
                hint: qsTr("Pauses inside a track are passed over")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.skipSilence ? 1 : 0
                onPicked: (i) => settings.skipSilence = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Pause when headphones disconnect")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.pauseOnDisconnect ? 1 : 0
                onPicked: (i) => settings.pauseOnDisconnect = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Keep the device awake while playing")
                hint: qsTr("Music does not stop when the device would go to sleep")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.keepAwake ? 1 : 0
                onPicked: (i) => settings.keepAwake = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Seek step")
                property var steps: [5, 10, 15, 30]
                names: steps.map((s) => qsTr("%n second(s)", "", s))
                index: Math.max(0, steps.indexOf(settings.seekStepSec))
                onPicked: (i) => settings.seekStepSec = steps[i]
            }

            Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: qsTr("Audiobooks"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Item {
                width: body.width
                height: 64
                Column {
                    anchors { left: parent.left; leftMargin: Theme.pad; right: genresButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Text { width: parent.width; text: qsTr("Genres that are books"); color: Theme.text; font.pixelSize: Theme.body; elide: Text.ElideRight }
                    Text { width: parent.width; text: settings.audiobookGenres; color: Theme.textDim; font.pixelSize: Theme.small + 1; elide: Text.ElideRight }
                }
                TextButton {
                    id: genresButton
                    anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                    icon: "edit"
                    text: qsTr("Change")
                    onClicked: win.ask(qsTr("Genres that are books"), qsTr("Separated by commas"), settings.audiobookGenres,
                                       (text) => settings.audiobookGenres = text)
                }
            }
            Choice {
                width: body.width
                label: qsTr("Albums of long tracks are books")
                hint: qsTr("Three or more tracks of twenty minutes on average")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.audiobookLongTracks ? 1 : 0
                onPicked: (i) => settings.audiobookLongTracks = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Speed of audiobooks")
                property var speeds: [0.75, 1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3]
                names: speeds.map((s) => "×" + s)
                index: { var best = 1; for (var i = 0; i < speeds.length; ++i) if (Math.abs(speeds[i] - settings.audiobookSpeed) < 0.01) best = i; return best }
                onPicked: (i) => settings.audiobookSpeed = speeds[i]
            }
            Choice {
                width: body.width
                label: qsTr("Rewind after a long pause")
                hint: qsTr("Going on in a book after five minutes or more")
                property var seconds: [0, 5, 10, 15, 30, 60]
                names: seconds.map((s) => s === 0 ? qsTr("Off") : qsTr("%n second(s)", "", s))
                index: Math.max(0, seconds.indexOf(settings.audiobookRewindSec))
                onPicked: (i) => settings.audiobookRewindSec = seconds[i]
            }

            Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: qsTr("Mixes"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Choice {
                width: body.width
                label: qsTr("New music in “My Mix”")
                hint: qsTr("The share of tracks you have not played yet")
                property var shares: [0, 15, 30, 50, 70]
                names: shares.map((s) => s + " %")
                index: Math.max(0, shares.indexOf(settings.mixDiscovery))
                onPicked: (i) => settings.mixDiscovery = shares[i]
            }
            Choice {
                width: body.width
                label: qsTr("Leave out what was played")
                property var hours: [0, 24, 48, 168]
                names: [qsTr("Nothing"), qsTr("In the last day"), qsTr("In the last 2 days"), qsTr("In the last week")]
                index: Math.max(0, hours.indexOf(settings.mixExcludeRecentHours))
                onPicked: (i) => settings.mixExcludeRecentHours = hours[i]
            }
            Choice {
                width: body.width
                label: qsTr("Mix length")
                property var sizes: [25, 50, 100]
                names: sizes.map((n) => qsTr("%n track(s)", "", n))
                index: Math.max(0, sizes.indexOf(settings.mixSize))
                onPicked: (i) => settings.mixSize = sizes[i]
            }

            Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: qsTr("Appearance"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Choice {
                objectName: "layoutChoice"
                width: body.width
                label: qsTr("Interface")
                hint: settings.layout === 0 ? (device.desktop ? qsTr("This looks like a computer") : qsTr("This looks like a phone")) : ""
                names: [qsTr("Automatic"), qsTr("Phone"), qsTr("Desktop")]
                index: settings.layout
                onPicked: (i) => settings.layout = i
            }
            Choice {
                objectName: "themeChoice"
                width: body.width
                label: qsTr("Theme")
                names: [qsTr("Follow the system"), qsTr("Light"), qsTr("Dark")]
                index: settings.theme
                onPicked: (i) => settings.theme = i
            }
            Choice {
                width: body.width
                label: qsTr("Accent colour")
                property var colours: ["#ff6b35", "#e5484d", "#ff6f9a", "#b46cff", "#6e6bff", "#3d8bff", "#22b8cf", "#2fbf71", "#c6e03b", "#ffc233", "#9c8e87"]
                names: [qsTr("Orange"), qsTr("Red"), qsTr("Pink"), qsTr("Violet"), qsTr("Indigo"), qsTr("Blue"), qsTr("Teal"), qsTr("Green"), qsTr("Lime"), qsTr("Amber"), qsTr("Graphite")]
                index: Math.max(0, colours.indexOf(settings.accent))
                onPicked: (i) => settings.accent = colours[i]
            }
            Choice {
                width: body.width
                label: qsTr("Pure black background")
                hint: qsTr("For OLED screens, in the dark theme")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.pureBlack ? 1 : 0
                onPicked: (i) => settings.pureBlack = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Frosted glass bars")
                hint: qsTr("Blur what scrolls under the bottom bars; costs some GPU")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.blur ? 1 : 0
                onPicked: (i) => settings.blur = i === 1
            }
            Choice {
                width: body.width
                label: qsTr("Reduce motion")
                hint: qsTr("Animations snap instead of moving")
                names: [qsTr("Off"), qsTr("On")]
                index: settings.reduceMotion ? 1 : 0
                onPicked: (i) => settings.reduceMotion = i === 1
            }
            Text {
                x: Theme.pad
                topPadding: 18
                text: "Slurpdrome " + app.version + " · GPL-3.0-or-later"
                color: Theme.textDim
                font.pixelSize: Theme.small + 1
            }
        }
    }
}
