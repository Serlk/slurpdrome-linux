import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import Slurpdrome

ApplicationWindow {
    id: win
    visible: true
    width: device.desktop ? 1180 : 720
    height: device.desktop ? 760 : 720
    minimumWidth: 320
    minimumHeight: 420
    title: player.hasCurrent ? player.current.title + " — " + player.current.artist : "Slurpdrome"
    color: Theme.bg

    Binding { target: Theme; property: "mode"; value: settings.theme }
    Binding { target: Theme; property: "accentSeed"; value: settings.accent }
    Binding { target: Theme; property: "reduceMotion"; value: settings.reduceMotion }
    Binding { target: Theme; property: "pureBlack"; value: settings.pureBlack }
    Binding { target: Theme; property: "desktop"; value: device.desktop }

    // What the bars at the bottom cover: scrolling pages leave this much room under their content.
    // The desktop face: a side bar instead of the bottom one, once there is room for it.
    readonly property bool wide: device.desktop && width >= 760
    readonly property real sideWidth: wide ? 212 : 0
    readonly property real navHeight: wide ? 0 : 58
    readonly property real bottomInset: navHeight + (player.hasCurrent ? playerSheet.miniH : 0)
    // frosted glass needs a GPU; the software renderer gets plain, opaque bars
    readonly property bool effects: settings.blur && glass.GraphicsInfo.api !== GraphicsInfo.Software

    property int tab: 0
    property int openLists: 0     // drop-down lists on screen: Esc belongs to them first
    readonly property bool overlayOpen: playerSheet.shown || actionSheet.shown || helpSheet.shown || prompt.shown

    // ---------------- navigation ----------------
    function go(index, libraryTab) {
        playerSheet.close()
        helpSheet.close()
        if (tab === index && stack.depth === 1) {
            if (index === 2)
                stack.currentItem.focusField()
            else if (index === 1 && libraryTab !== undefined)
                stack.currentItem.tab = libraryTab
            return
        }
        tab = index
        stack.replace(null, [homePage, libraryPage, searchPage, settingsPage][index],
                      index === 1 && libraryTab !== undefined ? { tab: libraryTab } : {}, StackView.Immediate)
    }
    function openAlbum(id) { playerSheet.close(); stack.push(albumPage, { albumId: id }) }
    function openArtist(id) { playerSheet.close(); stack.push(artistPage, { artistId: id }) }
    function openPlaylist(id) { playerSheet.close(); stack.push(playlistPage, { playlistId: id }) }
    function openAddServer() { stack.push(addServerPage) }
    function openGenre(name) { playerSheet.close(); stack.push(genrePage, { genre: name }) }
    function ask(title, placeholder, initial, callback, mayBeEmpty) { prompt.ask(title, placeholder, initial, callback, mayBeEmpty) }

    // ---- playlists ----
    // Where to put these tracks: one of the servers' playlists, or a new one.
    function choosePlaylist(ids) {
        var list = [{ icon: "plus", text: qsTr("New playlist on this device…"),
                      run: () => ask(qsTr("New playlist"), qsTr("Name"), "", (name) => { library.createLocalPlaylist(name, ids); toast(qsTr("Playlist saved")) }) }]
        if (sources.list.some((s) => s.server))
            list.push({ icon: "plus", text: qsTr("New playlist on the server…"),
                        run: () => ask(qsTr("New playlist"), qsTr("Name"), "", (name) => library.createPlaylist(name, ids)) })
        var mine = library.localPlaylists()
        for (var li = 0; li < mine.length; ++li)
            list.push({ icon: "note", text: mine[li].name,
                        run: ((p) => () => { library.addToLocalPlaylist(p.id, ids); toast(qsTr("Added to “%1”").arg(p.name)) })(mine[li]) })
        for (var i = 0; i < playlistChoices.count; ++i) {
            var p = playlistChoices.get(i)
            if (p.type !== "playlist")
                continue
            list.push({ icon: "list", text: p.title, run: ((id) => () => library.addToPlaylist(id, ids))(p.id) })
        }
        actionSheet.open(qsTr("Add to a playlist"), qsTr("%n track(s)", "", ids.length), list)
    }
    function showSleepOptions() {
        var list = []
        if (player.sleepRemaining > 0 || player.sleepAtEndOfTrack)
            list.push({ icon: "close", text: qsTr("Turn the timer off"), run: () => player.cancelSleep() })
        var minutes = [15, 30, 45, 60, 90]
        for (var i = 0; i < minutes.length; ++i)
            list.push({ icon: "moon", text: qsTr("In %n minute(s)", "", minutes[i]), run: ((m) => () => player.sleepIn(m))(minutes[i]) })
        list.push({ icon: "next", text: qsTr("When this track ends"), run: () => player.sleepAfterThisTrack() })
        actionSheet.open(qsTr("Sleep timer"), player.sleepRemaining > 0 ? qsTr("Stops in %1").arg(Theme.time(player.sleepRemaining * 1000))
                                              : (player.sleepAtEndOfTrack ? qsTr("Stops when this track ends") : ""), list)
    }
    // What can be done with the track that is playing, and with the queue.
    function showPlayerMenu() {
        if (!player.hasCurrent)
            return
        var c = player.current
        var list = [
            { icon: "moon", text: qsTr("Sleep timer"), run: () => showSleepOptions() },
            { icon: "next", text: qsTr("Playback speed: ×%1").arg(player.speed), run: () => showSpeedOptions() },
            { icon: "radio", text: dlna.activeUdn === "" ? qsTr("Play on another device") : qsTr("Playing on %1").arg(dlna.activeName),
              run: () => showOutputs() },
            { icon: "settings", text: equalizer.enabled ? qsTr("Equaliser: %1").arg(equalizer.activeName) : qsTr("Equaliser"),
              run: () => openEqualizer() },
        ]
        if (player.audiobook)
            list.push({ icon: "tag", text: qsTr("Bookmarks"), run: () => showBookmarks() })
        list = list.concat([
            { icon: "playlistAdd", text: qsTr("Add to a playlist"), run: () => choosePlaylist([c.id]) },
            { icon: "list", text: qsTr("Save the queue as a playlist"),
              run: () => ask(qsTr("Save the queue"), qsTr("Name"), "", (name) => { library.createLocalPlaylist(name, player.queueIds()); toast(qsTr("Playlist saved")) }) },
            { icon: "radio", text: qsTr("Song mix"), run: () => { toast(qsTr("Building a mix…")); mixes.playInstant("song", c.id) } }
        ])
        if (c.albumId)
            list.push({ icon: "note", text: qsTr("Go to the album"), run: () => openAlbum(c.albumId) })
        if (c.artistId)
            list.push({ icon: "person", text: qsTr("Go to the artist"), run: () => openArtist(c.artistId) })
        actionSheet.rateTarget = c.id
        actionSheet.open(c.title, c.artist, list, c.coverArt || "", c.rating || 0)
    }
    LibraryModel { id: playlistChoices; kind: "playlists" }
    Connections {
        target: library
        function onPlaylistExported(ok, message, added, missing) {
            toast(!ok ? qsTr("Playlist not saved: %1").arg(message)
                      : missing > 0 ? qsTr("Sent: %1 tracks; %2 are not on that server").arg(added).arg(missing)
                                    : qsTr("Sent: %n track(s)", "", added))
        }
        function onPlaylistDone(ok, message, playlistId) { toast(ok ? qsTr("Playlist saved") : qsTr("Playlist not saved: %1").arg(message)) }
    }
    function openMix(key, tint) { playerSheet.close(); stack.push(mixPage, { mixKey: key, tint: tint || 0 }) }
    function openLocalPlaylist(id) { playerSheet.close(); stack.push(localPlaylistPage, { playlistId: id }) }
    function openSmartPlaylist(id) { playerSheet.close(); stack.push(smartPage, { playlistId: id }) }
    function openSmartEditor(id) { playerSheet.close(); stack.push(smartEditor, { playlistId: id || "" }) }
    function showHelp() { helpSheet.open() }
    // Goes on in a book where the listener stopped (from its beginning when it was finished).
    function continueBook(albumId) {
        var r = audiobooks.resume(albumId)
        var ids = library.albumSongIds(albumId)
        var i = r.songId ? ids.indexOf(r.songId) : -1
        if (ids.length === 0) return
        if (i < 0 || r.finished) player.playSongs(ids, 0)
        else player.playSongs(ids, i, false, "", r.positionMs)
    }
    function bookProgress(r) {
        return qsTr("Chapter %1 of %2").arg(r.chapter).arg(r.chapters) + " · " + Theme.time(r.positionMs)
    }
    function showBookmarks() {
        if (!player.hasCurrent) return
        var id = player.current.id
        var marks = audiobooks.bookmarks(id)
        var at = player.position
        var list = [{ icon: "plus", text: qsTr("Bookmark here (%1)").arg(Theme.time(at)),
                      run: () => ask(qsTr("New bookmark"), qsTr("A note (optional)"), "", (note) => audiobooks.addBookmark(id, at, note), true) }]
        for (var i = 0; i < marks.length; ++i)
            list.push({ icon: "tag", text: Theme.time(marks[i].positionMs) + (marks[i].note ? " — " + marks[i].note : ""),
                        run: ((ms) => () => player.seek(ms))(marks[i].positionMs) })
        if (marks.length > 0)
            list.push({ icon: "trash", text: qsTr("Remove a bookmark…"), run: () => {
                var del = marks.map((b) => ({ icon: "trash", text: Theme.time(b.positionMs) + (b.note ? " — " + b.note : ""),
                                              run: () => audiobooks.deleteBookmark(b.id) }))
                actionSheet.open(qsTr("Remove a bookmark"), "", del)
            } })
        actionSheet.open(qsTr("Bookmarks"), player.current.title, list)
    }
    // Where the music plays: here, or on a DLNA renderer on the network.
    property bool choosingOutput: false
    function showOutputs(rescan) {
        if (rescan !== false && !dlna.scanning)
            dlna.scan()
        var list = [{ icon: dlna.activeUdn === "" ? "check" : "note", text: qsTr("This device"), run: () => dlna.select("") }]
        var found = dlna.devices
        for (var i = 0; i < found.length; ++i)
            list.push({ icon: dlna.activeUdn === found[i].udn ? "check" : "radio",
                        text: found[i].name + (found[i].model && found[i].model !== found[i].name ? " · " + found[i].model : ""),
                        run: ((udn) => () => dlna.select(udn))(found[i].udn) })
        if (dlna.activeUdn !== "" && dlna.volume >= 0) {
            list.push({ icon: "up", text: qsTr("Louder (%1)").arg(dlna.volume), run: () => { dlna.volume = dlna.volume + 5; showOutputs(false) } })
            list.push({ icon: "down", text: qsTr("Quieter"), run: () => { dlna.volume = dlna.volume - 5; showOutputs(false) } })
        }
        if (!dlna.scanning)
            list.push({ icon: "sync", text: qsTr("Search again"), run: () => showOutputs(true) })
        choosingOutput = true
        actionSheet.open(qsTr("Play on"), dlna.scanning ? qsTr("Looking for devices on the network…")
                                                        : qsTr("%n device(s) found", "", found.length), list)
    }
    Connections {
        target: dlna
        // the search ended while the list was open: show what it found
        function onDevicesChanged() { if (win.choosingOutput && actionSheet.shown) win.showOutputs(false) }
        function onActiveChanged() { toast(dlna.activeUdn === "" ? qsTr("Playing on this device") : qsTr("Playing on %1").arg(dlna.activeName)) }
    }
    Connections {
        target: actionSheet
        function onShownChanged() { if (!actionSheet.shown) win.choosingOutput = false }
    }
    function openEqualizer() { playerSheet.close(); stack.push(equalizerPage) }
    function showSpeedOptions() {
        var speeds = [0.5, 0.75, 1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3]
        var list = []
        for (var i = 0; i < speeds.length; ++i)
            list.push({ icon: Math.abs(player.speed - speeds[i]) < 0.01 ? "check" : "play", text: "×" + speeds[i],
                        run: ((v) => () => player.speed = v)(speeds[i]) })
        actionSheet.open(qsTr("Playback speed"), qsTr("The pitch stays the same"), list)
    }
    function back() {
        if (prompt.shown) prompt.close()
        else if (actionSheet.shown) actionSheet.close()
        else if (helpSheet.shown) helpSheet.close()
        else if (playerSheet.shown) playerSheet.close()
        else if (stack.depth > 1) stack.pop()
        else if (tab !== 0) go(0)
    }
    function refocus() {
        if (prompt.shown || actionSheet.shown) return
        if (helpSheet.shown) helpSheet.forceActiveFocus()
        else if (playerSheet.shown) playerSheet.forceActiveFocus()
        else if (stack.currentItem) stack.currentItem.forceActiveFocus()
    }
    function toast(text) { toastText.text = text; toastTimer.restart() }
    function favouriteCurrent() {
        if (player.hasCurrent)
            library.setStarred(player.current.id, "song", !player.current.starred)
    }

    // ---------------- actions for one item ----------------
    function idsOf(item) {
        return item.type === "album" ? library.albumSongIds(item.id)
             : item.type === "artist" ? library.artistSongIds(item.id)
             : item.type === "playlist" ? library.playlistSongIds(item.id)
             : item.type === "local" ? library.localPlaylistSongIds(item.id.replace("device~", "")) : [item.id]
    }
    function showActions(item, extra) {
        if (item && item.type === "mix") {
            actionSheet.open(item.title, item.subtitle, [
                { icon: "play", text: qsTr("Play"), run: () => mixes.play(item.key) },
                { icon: "shuffle", text: qsTr("Shuffle"), run: () => mixes.play(item.key, true) },
                { icon: "spark", text: qsTr("New mixes"), run: () => mixes.refresh(true) }
            ])
            return
        }
        if (item && item.type === "local") {
            var lid = item.id.replace("device~", "")
            var keptLocal = downloads.isPinned("localplaylist", lid)
            var acts = [
                { icon: "play", text: qsTr("Play"), run: () => player.playSongs(idsOf(item), 0, false, "playlist") },
                { icon: "shuffle", text: qsTr("Shuffle"), run: () => player.playSongs(idsOf(item), 0, true, "playlist") },
                { icon: "next", text: qsTr("Play next"), run: () => { player.playNext(idsOf(item)); toast(qsTr("Will play next")) } },
                { icon: "queue", text: qsTr("Add to the queue"), run: () => { player.enqueue(idsOf(item)); toast(qsTr("Added to the queue")) } },
                { icon: keptLocal ? "trash" : "download", text: keptLocal ? qsTr("Stop keeping offline") : qsTr("Keep offline"),
                  run: () => { downloads.setPinned("localplaylist", lid, !keptLocal); toast(keptLocal ? qsTr("No longer kept offline") : qsTr("Will be kept offline")) } },
                { icon: "edit", text: qsTr("Rename"), run: () => ask(qsTr("Rename the playlist"), qsTr("Name"), item.title, (name) => library.renameLocalPlaylist(lid, name)) }
            ]
            var servers = sources.list.filter((s) => s.server)
            for (var si = 0; si < servers.length; ++si)
                acts.push({ icon: "sync", text: qsTr("Copy to %1").arg(servers[si].name),
                            run: ((sid) => () => { toast(qsTr("Sending the playlist…")); library.exportLocalPlaylist(lid, sid) })(servers[si].id) })
            acts.push({ icon: "trash", text: qsTr("Delete the playlist"), run: () => library.deleteLocalPlaylist(lid) })
            actionSheet.open(item.title, qsTr("On this device"), acts)
            return
        }
        if (item && item.type === "smart") {
            var sid = item.id.replace("smart~", "")
            var kept = downloads.isPinned("smart", sid)
            actionSheet.open(item.title, qsTr("Smart playlist"), [
                { icon: "play", text: qsTr("Play"), run: () => player.playSongs(library.smartSongIds(sid), 0, false, "playlist") },
                { icon: "shuffle", text: qsTr("Shuffle"), run: () => player.playSongs(library.smartSongIds(sid), 0, true, "playlist") },
                { icon: "edit", text: qsTr("Edit the rules"), run: () => openSmartEditor(sid) },
                { icon: kept ? "trash" : "download", text: kept ? qsTr("Stop keeping offline") : qsTr("Keep offline"),
                  run: () => downloads.setPinned("smart", sid, !kept) },
                { icon: "trash", text: qsTr("Delete the playlist"), run: () => library.deleteSmartPlaylist(sid) }
            ])
            return
        }
        if (!item || !item.id)
            return
        var list = extra ? extra.slice() : []
        var many = item.type !== "song"
        var ctx = item.type === "playlist" ? "playlist" : ""
        list.push({ icon: "play", text: many ? qsTr("Play") : qsTr("Play now"), run: () => player.playSongs(idsOf(item), 0, false, ctx) })
        if (many)
            list.push({ icon: "shuffle", text: qsTr("Shuffle"), run: () => player.playSongs(idsOf(item), 0, true, ctx) })
        list.push({ icon: "next", text: qsTr("Play next"), run: () => { player.playNext(idsOf(item)); toast(qsTr("Will play next")) } })
        list.push({ icon: "queue", text: qsTr("Add to the queue"), run: () => { player.enqueue(idsOf(item)); toast(qsTr("Added to the queue")) } })
        if (item.type !== "playlist")
            list.push({ icon: item.starred ? "heartFilled" : "heart",
                        text: item.starred ? qsTr("Remove from favourites") : qsTr("Add to favourites"),
                        run: () => library.setStarred(item.id, item.type, !item.starred) })
        if (item.type === "song") {
            if (item.downloaded >= 0)
                list.push({ icon: "trash", text: qsTr("Remove the download"), run: () => downloads.remove([item.id]) })
            else if (item.id.indexOf("local~") !== 0)
                list.push({ icon: "download", text: qsTr("Download"),
                            run: () => { downloads.download([item.id]); toast(downloads.waitingForNetwork ? qsTr("Will download on Wi-Fi") : qsTr("Downloading")) } })
        } else {
            var pinned = downloads.isPinned(item.type, item.id)
            list.push({ icon: pinned ? "trash" : "download",
                        text: pinned ? qsTr("Stop keeping offline") : qsTr("Keep offline"),
                        run: () => { downloads.setPinned(item.type, item.id, !pinned); toast(pinned ? qsTr("No longer kept offline") : qsTr("Will be kept offline")) } })
        }
        if (item.type !== "playlist")
            list.push({ icon: "radio",
                        text: item.type === "song" ? qsTr("Song mix") : (item.type === "album" ? qsTr("Album mix") : qsTr("Artist radio")),
                        run: () => { toast(qsTr("Building a mix…")); mixes.playInstant(item.type, item.id) } })
        if (item.type === "song" && item.albumId)
            list.push({ icon: "note", text: qsTr("Go to the album"), run: () => openAlbum(item.albumId) })
        if (item.type !== "artist" && item.type !== "playlist" && item.artistId)
            list.push({ icon: "person", text: qsTr("Go to the artist"), run: () => openArtist(item.artistId) })
        if (item.type !== "artist")
            list.push({ icon: "playlistAdd", text: qsTr("Add to a playlist"), run: () => choosePlaylist(idsOf(item)) })
        if (item.type === "playlist") {
            list.push({ icon: "download", text: qsTr("Copy to this device"),
                        run: () => { library.importServerPlaylist(item.id); toast(qsTr("Playlist saved")) } })
            list.push({ icon: "edit", text: qsTr("Rename"), run: () => ask(qsTr("Rename the playlist"), qsTr("Name"), item.title, (name) => library.renamePlaylist(item.id, name)) })
            list.push({ icon: "trash", text: qsTr("Delete the playlist"), run: () => library.deletePlaylist(item.id) })
        }
        if (item.type === "genre") {
            actionSheet.open(item.title, qsTr("%n track(s)", "", item.count), [
                { icon: "radio", text: qsTr("Genre radio"), run: () => { toast(qsTr("Building a mix…")); mixes.playInstant("genre", item.id) } },
                { icon: "tag", text: qsTr("Open the genre"), run: () => openGenre(item.id) }
            ])
            return
        }
        actionSheet.rateTarget = item.type === "song" ? item.id : ""
        actionSheet.open(item.title, item.type === "song" || item.type === "album" ? item.artist : "", list, item.coverArt || "",
                         item.type === "song" ? library.rating(item.id) : undefined)
    }
    function showQueueActions(row) {
        var title = player.data(player.index(row, 0), 257)   // Player::TitleRole
        actionSheet.open(title || "", "", [
            { icon: "play", text: qsTr("Play now"), run: () => player.jumpTo(row) },
            { icon: "up", text: qsTr("Move up"), run: () => player.move(row, Math.max(0, row - 1)) },
            { icon: "down", text: qsTr("Move down"), run: () => player.move(row, Math.min(player.count - 1, row + 1)) },
            { icon: "trash", text: qsTr("Remove from the queue"), run: () => player.removeAt(row) }
        ])
    }

    Component { id: homePage; HomePage { } }
    Component { id: libraryPage; LibraryPage { } }
    Component { id: searchPage; SearchPage { } }
    Component { id: settingsPage; SettingsPage { } }
    Component { id: albumPage; AlbumPage { } }
    Component { id: artistPage; ArtistPage { } }
    Component { id: playlistPage; PlaylistPage { } }
    Component { id: addServerPage; AddServerPage { } }
    Component { id: mixPage; MixPage { } }
    Component { id: genrePage; GenrePage { } }
    Component { id: smartPage; SmartPlaylistPage { } }
    Component { id: smartEditor; SmartEditorPage { } }
    Component { id: equalizerPage; EqualizerPage { } }
    Component { id: localPlaylistPage; LocalPlaylistPage { } }

    StackView {
        id: stack
        anchors { fill: parent; leftMargin: win.sideWidth }
        initialItem: homePage
        focus: true
        onCurrentItemChanged: if (currentItem && !win.overlayOpen) currentItem.forceActiveFocus()
        // forward: the new page arrives from the right while the old one steps back; back: the reverse
        pushEnter: Transition {
            NumberAnimation { property: "x"; from: 48; to: 0; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.medium * 0.7 }
        }
        pushExit: Transition {
            NumberAnimation { property: "x"; from: 0; to: -24; duration: Theme.quick; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.accelerate }
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.quick }
        }
        popEnter: Transition {
            NumberAnimation { property: "x"; from: -24; to: 0; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.medium * 0.7 }
        }
        popExit: Transition {
            NumberAnimation { property: "x"; from: 0; to: 48; duration: Theme.quick; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.accelerate }
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.quick }
        }
        replaceEnter: Transition {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.medium * 0.8 }
            NumberAnimation { property: "scale"; from: 0.985; to: 1; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
        }
        replaceExit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Theme.quick * 0.6 } }
    }

    // ---- the frosted bar under the mini player and the navigation ----
    Item {
        id: glass
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: win.bottomInset
        Behavior on height { NumberAnimation { duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate } }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything }
        // the page under the bar must not show through its blurred picture
        Rectangle { anchors.fill: parent; color: Theme.bg; visible: win.effects }
        Loader {
            anchors.fill: parent
            active: win.effects
            sourceComponent: Item {
                ShaderEffectSource {
                    id: behind
                    sourceItem: stack
                    sourceRect: Qt.rect(-stack.x, stack.height - glass.height, glass.width, glass.height)
                    // a third of the pixels is plenty for something that gets blurred anyway
                    textureSize: Qt.size(Math.max(1, glass.width / 3), Math.max(1, glass.height / 3))
                    visible: false
                }
                MultiEffect {
                    anchors.fill: parent
                    source: behind
                    blurEnabled: true
                    blur: 1.0
                    blurMax: 40
                    autoPaddingEnabled: false
                }
            }
        }
        Rectangle { anchors.fill: parent; color: Theme.surface; opacity: win.effects ? 0.80 : 1 }
        Rectangle { width: parent.width; height: 1; color: Theme.text; opacity: 0.08 }
    }
    NavBar {
        id: navBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 58
        visible: !win.wide
        current: win.tab
        onPicked: (index) => win.go(index)
    }
    SideBar {
        id: sideBar
        objectName: "sideBar"
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; bottomMargin: win.bottomInset }
        width: win.sideWidth
        visible: win.wide
        current: win.tab
        onPicked: (index) => win.go(index)
    }
    PlayerSheet {
        id: playerSheet
        anchors.fill: parent
        bottomInset: win.navHeight
        onClosed: win.refocus()
    }
    HelpSheet {
        id: helpSheet
        anchors.fill: parent
        onClosed: win.refocus()
    }
    ActionSheet {
        id: actionSheet
        anchors.fill: parent
        property string rateTarget
        onRated: (stars) => { if (rateTarget !== "") library.setRating(rateTarget, stars) }
        onClosed: win.refocus()
    }
    Prompt {
        id: prompt
        anchors.fill: parent
        onClosed: win.refocus()
    }
    Rectangle {
        id: toastBox
        anchors.horizontalCenter: parent.horizontalCenter
        y: parent.height - win.bottomInset - height - 14 + (toastTimer.running ? 0 : 16)
        Behavior on y { NumberAnimation { duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate } }
        width: Math.min(parent.width - 32, toastText.implicitWidth + 36)
        height: 42
        radius: 21
        color: Theme.dark ? "#ede0da" : "#2b2523"
        opacity: toastTimer.running ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.quick } }
        Text {
            id: toastText
            anchors { fill: parent; leftMargin: 18; rightMargin: 18 }
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
            color: Theme.dark ? "#1e1b19" : "#fbf8f6"
            font.pixelSize: Theme.body
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
        Timer { id: toastTimer; interval: 2600 }
    }

    Connections {
        target: player
        function onErrorChanged() { if (player.error !== "") win.toast(player.error) }
    }
    Connections {
        target: mixes
        function onInstantReady(count) { if (count === 0) win.toast(qsTr("Not enough music for a mix")) }
    }
    Component.onCompleted: if (sources.count > 0) sync.syncIfStale(settings.autoSyncHours)

    // ---------------- keyboard ----------------
    // Letters reach a focused text field first, so typing never triggers these.
    Shortcut { sequences: ["Space", "K", "Media Play"]; onActivated: player.toggle() }
    Shortcut { sequence: "J"; autoRepeat: true; onActivated: player.seekBy(-settings.seekStepSec * 1000) }
    Shortcut { sequence: "L"; autoRepeat: true; onActivated: player.seekBy(settings.seekStepSec * 1000) }
    Shortcut { sequences: ["N", "]", "Media Next"]; autoRepeat: false; onActivated: player.next() }
    Shortcut { sequences: ["P", "Shift+N", "[", "Media Previous"]; autoRepeat: false; onActivated: player.previous() }
    Shortcut { sequence: "F"; autoRepeat: false; onActivated: win.favouriteCurrent() }
    Shortcut { sequence: "Alt+0"; onActivated: if (player.hasCurrent) library.setRating(player.current.id, 0) }
    Shortcut { sequence: "Alt+1"; onActivated: if (player.hasCurrent) library.setRating(player.current.id, 1) }
    Shortcut { sequence: "Alt+2"; onActivated: if (player.hasCurrent) library.setRating(player.current.id, 2) }
    Shortcut { sequence: "Alt+3"; onActivated: if (player.hasCurrent) library.setRating(player.current.id, 3) }
    Shortcut { sequence: "Alt+4"; onActivated: if (player.hasCurrent) library.setRating(player.current.id, 4) }
    Shortcut { sequence: "Alt+5"; onActivated: if (player.hasCurrent) library.setRating(player.current.id, 5) }
    Shortcut { sequence: "Y"; autoRepeat: false; onActivated: { if (!playerSheet.shown) playerSheet.open(false); playerSheet.lyricsShown = !playerSheet.lyricsShown } }
    Shortcut { sequence: "S"; autoRepeat: false; onActivated: player.toggleShuffle() }
    Shortcut { sequence: "R"; autoRepeat: false; onActivated: player.cycleRepeat() }
    Shortcut { sequences: ["/", "Search"]; autoRepeat: false; onActivated: win.go(2) }
    Shortcut { sequence: "H"; autoRepeat: false; onActivated: win.go(0) }
    Shortcut { sequence: "B"; autoRepeat: false; onActivated: win.go(1) }
    Shortcut { sequence: "Ctrl+P"; autoRepeat: false; onActivated: win.go(1, 4) }
    Shortcut { sequence: "Ctrl+,"; autoRepeat: false; onActivated: win.go(3) }
    Shortcut {
        sequence: "V"; autoRepeat: false
        onActivated: playerSheet.shown && !playerSheet.queueShown ? playerSheet.close() : playerSheet.open(false)
    }
    Shortcut {
        sequence: "Q"; autoRepeat: false
        onActivated: playerSheet.shown && playerSheet.queueShown ? playerSheet.close() : playerSheet.open(true)
    }
    Shortcut { sequences: ["?", "Shift+?", "F1"]; autoRepeat: false; onActivated: helpSheet.shown ? helpSheet.close() : helpSheet.open() }
    Shortcut { sequences: ["Escape", "Back"]; autoRepeat: false; enabled: win.openLists === 0; onActivated: win.back() }
}
