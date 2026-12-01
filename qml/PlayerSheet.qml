import QtQuick
import Slurpdrome

// The player: a bar above the navigation that pulls up into a full-screen surface.
//
// `progress` is 0 (the bar) … 1 (full screen) and follows the finger 1:1 while dragging; on
// release it settles, honouring the speed of the fling. Inside, the artwork follows a sideways
// drag to change the track, and the queue lives in a panel that slides up from the bottom —
// its peek bar shows what comes next.
FocusScope {
    id: sheet
    property real bottomInset: 0            // the navigation bar under the collapsed player
    property real progress: 0
    property real queue: 0                  // 0 = peek bar … 1 = queue panel open
    property bool shown: false              // where it is heading
    property bool queueShown: false
    property bool lyricsShown: false        // lyrics take the artwork's place
    signal closed()

    readonly property real miniH: 64
    readonly property real range: Math.max(1, height - miniH - bottomInset)
    readonly property real queueRange: Math.max(1, height * 0.86 - peekH)
    readonly property real peekH: 60
    // The desktop's player: the queue stands at the right for as long as the player is open,
    // instead of hiding behind a bar that has to be pulled up.
    readonly property bool sideQueue: win.wide && width >= 900
    readonly property real queueWidth: sideQueue ? Math.min(440, Math.max(340, width * 0.32)) : 0
    readonly property real queueOpen: sideQueue ? 1 : queue
    visible: player.hasCurrent

    function open(withQueue) {
        queueShown = withQueue === true
        shown = true
        animateTo(1, 0)
        focusInside()
    }
    function close() {
        if (!shown && progress === 0)
            return
        shown = false
        queueShown = false
        animateTo(0, 0)
        closed()
    }
    function toggleQueue() {
        queueShown = !queueShown
        focusInside()
    }
    function focusInside() { (queueShown ? queueList : playButton).forceActiveFocus() }

    function animateTo(target, speed) {     // speed: progress units per second
        settle.stop()
        var distance = Math.abs(target - progress)
        settle.to = target
        settle.duration = Theme.reduceMotion ? 0
            : Math.max(140, Math.min(420, speed > 0.4 ? distance / speed * 1600 : 360 * Math.sqrt(distance + 0.04)))
        settle.start()
    }
    NumberAnimation { id: settle; target: sheet; property: "progress"; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
    NumberAnimation { id: queueSettle; target: sheet; property: "queue"; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
    // stop first: start() on a running animation does nothing, and the panel would stay where
    // the interrupted one was heading
    function animateQueue(target) { queueSettle.stop(); queueSettle.to = target; queueSettle.start() }
    onQueueShownChanged: animateQueue(queueShown ? 1 : 0)
    onVisibleChanged: if (!visible) { progress = 0; shown = false; queueShown = false }

    // lyrics are only fetched while someone is looking at them
    Binding { target: lyrics; property: "wanted"; value: sheet.lyricsShown && sheet.progress > 0.5 }
    ArtColor { id: artColor; art: player.current.coverArt || "" }
    property color tint: artColor.known ? artColor.color : Theme.surfaceHighest
    Behavior on tint { ColorAnimation { duration: 600 } }

    // ---- what is behind the rising player goes dark, and cannot be touched ----
    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        opacity: sheet.progress * 0.6
        visible: sheet.progress > 0.001
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }
        // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }
    }

    Item {
        id: surface
        width: parent.width
        y: (sheet.height - sheet.bottomInset - sheet.miniH) * (1 - sheet.progress)
        height: sheet.miniH + (sheet.height - sheet.miniH) * sheet.progress
        clip: true

        // nothing under the player ever receives what is pressed on it
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onWheel: (wheel) => wheel.accepted = true }
        // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
        TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }

        Rectangle { anchors.fill: parent; color: Theme.bg; opacity: Math.min(1, sheet.progress * 2.5) }
        Rectangle {   // the cover's colour, fading into the background
            anchors.fill: parent
            opacity: Math.min(1, sheet.progress * 1.6)
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.rgba(sheet.tint.r, sheet.tint.g, sheet.tint.b, Theme.dark ? 0.55 : 0.38) }
                GradientStop { position: 0.72; color: Qt.rgba(sheet.tint.r, sheet.tint.g, sheet.tint.b, 0) }
            }
        }

        // ---- pull up / push down: the whole surface is the handle ----
        DragHandler {
            id: pull
            target: null
            xAxis.enabled: false
            dragThreshold: 10
            property real start: 0
            property real over: 0             // how far past "fully open" the finger went up
            onActiveChanged: {
                if (active) {
                    settle.stop()
                    start = sheet.progress
                    over = 0
                    return
                }
                var vy = centroid.velocity.y
                if (!sheet.queueShown && sheet.progress >= 0.999 && (over > 90 || vy < -1200)) {
                    sheet.queueShown = true   // a pull up on the open player opens the queue
                    return
                }
                var target = vy > 900 ? 0 : (vy < -900 ? 1 : (sheet.progress > 0.5 ? 1 : 0))
                sheet.shown = target === 1
                if (target === 0) { sheet.queueShown = false; sheet.closed() }
                sheet.animateTo(target, Math.abs(vy) / sheet.range)
                if (target === 1) sheet.focusInside()
            }
            onActiveTranslationChanged: {
                if (!active)
                    return
                var p = start - activeTranslation.y / sheet.range
                over = p > 1 ? (p - 1) * sheet.range : 0
                sheet.progress = Math.max(0, Math.min(1, p))
            }
        }

        // ======================= the bar =======================
        Item {
            id: mini
            width: parent.width
            height: sheet.miniH
            opacity: Math.max(0, 1 - sheet.progress * 3)
            visible: opacity > 0
            clip: true
            activeFocusOnTab: sheet.progress === 0
            Keys.onReturnPressed: sheet.open(false)
            Keys.onEnterPressed: sheet.open(false)
            Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
            Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Now playing: %1").arg(player.current.title || "")

            // progress as a fill across the whole bar, with a crisp leading edge
            readonly property real fraction: player.duration > 0 ? Math.min(1, player.position / player.duration) : 0
            property real fill: 0
            onFractionChanged: { glide.enabled = fraction > fill && fraction - fill < 0.05 && !Theme.reduceMotion; fill = fraction }
            Behavior on fill { id: glide; NumberAnimation { duration: 260; easing.type: Easing.Linear } }
            Rectangle { width: parent.width * mini.fill; height: parent.height; color: Theme.accent; opacity: 0.14 }
            Rectangle { x: parent.width * mini.fill - 1; width: 2; height: parent.height; color: Theme.accent; opacity: 0.55; visible: mini.fill > 0 }
            Rectangle { anchors.fill: parent; color: "transparent"; border.width: mini.activeFocus ? 2 : 0; border.color: Theme.accent }

            Item {   // slides with the finger on a sideways swipe
                id: miniContent
                width: parent.width
                height: parent.height
                Cover {
                    id: miniCover
                    art: player.current.coverArt || ""
                    size: 46
                    corner: 14
                    anchors { left: parent.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                }
                Item {
                    id: miniText
                    anchors { left: miniCover.right; leftMargin: 12; right: miniButtons.left; rightMargin: 8; top: parent.top; bottom: parent.bottom }
                    clip: true
                    // a new track's name slides up into place
                    property string shownId: player.current.id || ""
                    onShownIdChanged: if (!Theme.reduceMotion) arrive.restart()
                    ParallelAnimation {
                        id: arrive
                        NumberAnimation { target: miniNames; property: "y"; from: 14; to: 0; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
                        NumberAnimation { target: miniNames; property: "opacity"; from: 0; to: 1; duration: Theme.medium }
                    }
                    Column {
                        id: miniNames
                        width: parent.width
                        height: parent.height
                        Item { width: 1; height: (miniText.height - 40) / 2 }
                        Text {
                            width: parent.width
                            text: player.current.title || ""
                            color: Theme.text
                            font.pixelSize: Theme.body
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Item { width: 1; height: 2 }
                        Text {
                            width: parent.width
                            text: player.error !== "" ? player.error : (player.buffering && player.playing ? qsTr("Buffering…") : (player.current.artist || ""))
                            color: player.error !== "" ? Theme.danger : Theme.textDim
                            font.pixelSize: Theme.small + 1
                            elide: Text.ElideRight
                        }
                    }
                }
                Row {
                    id: miniButtons
                    anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    IconButton {
                        icon: player.current.starred ? "heartFilled" : "heart"
                        color: player.current.starred ? Theme.favourite : Theme.textDim
                        visible: sheet.width > 440
                        label: player.current.starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
                        activeFocusOnTab: false
                        iconSize: 22
                        onClicked: library.setStarred(player.current.id, "song", !player.current.starred)
                    }
                    IconButton { icon: "prev"; label: qsTr("Previous"); visible: win.wide; activeFocusOnTab: false; onClicked: player.previous() }
                    IconButton {
                        icon: player.playing ? "pause" : "play"
                        label: player.playing ? qsTr("Pause") : qsTr("Play")
                        activeFocusOnTab: false
                        iconSize: 28
                        onClicked: player.toggle()
                    }
                    IconButton { icon: "next"; label: qsTr("Next"); activeFocusOnTab: false; onClicked: player.next() }
                    Text {
                        visible: win.wide
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: 10
                        rightPadding: 10
                        text: Theme.time(player.position) + " / " + Theme.time(player.duration)
                        color: Theme.textDim
                        font.pixelSize: Theme.small
                        font.family: Theme.mono
                    }
                    Item {   // volume: drag, click or turn the wheel
                        id: volume
                        objectName: "miniVolume"
                        visible: win.wide && !player.remote
                        width: 104
                        height: 44
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.role: Accessible.Slider
                        Accessible.name: qsTr("Volume")
                        Rectangle {
                            id: volumeTrack
                            x: 6
                            width: parent.width - 12
                            height: 4
                            radius: 2
                            anchors.verticalCenter: parent.verticalCenter
                            color: Theme.surfaceHighest
                            Rectangle { width: parent.width * player.volume; height: parent.height; radius: 2; color: volumeArea.containsMouse || volumeArea.pressed ? Theme.accent : Theme.textDim }
                            Rectangle {
                                visible: volumeArea.containsMouse || volumeArea.pressed
                                x: parent.width * player.volume - 6
                                width: 12; height: 12; radius: 6
                                anchors.verticalCenter: parent.verticalCenter
                                color: Theme.text
                            }
                        }
                        MouseArea {
                            id: volumeArea
                            anchors.fill: parent
                            hoverEnabled: true
                            preventStealing: true
                            function put(x) { player.volume = Math.max(0, Math.min(1, (x - volumeTrack.x) / volumeTrack.width)) }
                            onPressed: (mouse) => put(mouse.x)
                            onPositionChanged: (mouse) => { if (pressed) put(mouse.x) }
                            onWheel: (wheel) => player.volume = Math.max(0, Math.min(1, player.volume + (wheel.angleDelta.y > 0 ? 0.05 : -0.05)))
                        }
                    }
                    IconButton { icon: "queue"; label: qsTr("Queue"); visible: win.wide; activeFocusOnTab: false; iconSize: 22; onClicked: sheet.open(true) }
                }
            }
            TapHandler { enabled: sheet.progress < 0.05; onTapped: sheet.open(false) }
            DragHandler {   // sideways on the bar: the next / previous track
                id: miniSwipe
                target: null
                yAxis.enabled: false
                dragThreshold: 12
                enabled: sheet.progress < 0.05
                onActiveTranslationChanged: if (active) miniContent.x = activeTranslation.x
                onActiveChanged: {
                    if (active) { miniTurn.stop(); miniBack.stop(); return }
                    var dx = activeTranslation.x, vx = centroid.velocity.x
                    if ((dx < -80 || vx < -900) && player.neighbour(1).id !== undefined) { miniTurn.direction = -1; miniTurn.start() }
                    else if ((dx > 80 || vx > 900) && player.neighbour(-1).id !== undefined) { miniTurn.direction = 1; miniTurn.start() }
                    else miniBack.start()
                }
            }
            SequentialAnimation {   // the old track leaves on one side, the new one arrives from the other
                id: miniTurn
                property int direction: -1
                NumberAnimation { target: miniContent; property: "x"; to: miniTurn.direction * mini.width; duration: Theme.quick; easing.type: Easing.InCubic }
                ScriptAction { script: { if (miniTurn.direction < 0) player.next(); else player.skipBack(); miniContent.x = -miniTurn.direction * mini.width } }
                NumberAnimation { target: miniContent; property: "x"; to: 0; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate }
            }
            SpringAnimation { id: miniBack; target: miniContent; property: "x"; to: 0; spring: 4.5; damping: 0.5 }
        }

        // ======================= the full player =======================
        Item {
            id: full
            // on a big screen the player keeps to a column in the middle
            width: win.wide ? Math.min(parent.width - sheet.queueWidth, 860) : parent.width
            x: (parent.width - sheet.queueWidth - width) / 2
            height: sheet.height
            y: 48 * (1 - sheet.progress)        // settles in slightly after the surface
            opacity: Math.max(0, Math.min(1, (sheet.progress - 0.1) / 0.5))
            visible: sheet.progress > 0.004
            enabled: sheet.progress > 0.9

            readonly property real artSize: Math.max(96, Math.min(width - 112, height - 384))

            Rectangle {   // grab handle
                visible: !win.wide
                width: 40; height: 4; radius: 2
                y: 8
                anchors.horizontalCenter: parent.horizontalCenter
                color: Theme.text
                opacity: 0.25
            }
            Item {
                id: header
                y: 12
                width: parent.width
                height: 48
                IconButton {
                    id: downButton
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "down"
                    label: qsTr("Close")
                    onClicked: sheet.close()
                    KeyNavigation.down: seek
                    KeyNavigation.right: lyricsButton
                }
                Text {
                    anchors { left: downButton.right; right: headerActions.left; margins: 8; verticalCenter: parent.verticalCenter }
                    horizontalAlignment: Text.AlignHCenter
                    text: player.context.indexOf("mix:") === 0 ? qsTr("Playing a mix")
                        : player.context === "radio" || player.radio ? qsTr("Radio")
                        : player.context === "playlist" ? qsTr("Playing a playlist") : qsTr("Now playing")
                    color: Theme.textDim
                    font.pixelSize: Theme.small
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.8
                    font.capitalization: Font.AllUppercase
                    elide: Text.ElideRight
                }
                Row {
                    id: headerActions
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    Rectangle {   // playing on another device; a tap opens the choice of outputs
                        visible: dlna.activeUdn !== ""
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(castText.implicitWidth + 20, 150)
                        height: 30
                        radius: 15
                        color: Theme.accentSoft
                        Text {
                            id: castText
                            anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
                            verticalAlignment: Text.AlignVCenter
                            horizontalAlignment: Text.AlignHCenter
                            text: dlna.activeName
                            color: Theme.accent
                            font.pixelSize: Theme.small
                            elide: Text.ElideRight
                        }
                        TapHandler { onTapped: win.showOutputs() }
                    }
                    Rectangle {   // a speed other than normal; a tap opens the choice
                        visible: Math.abs(player.speed - 1) > 0.01
                        anchors.verticalCenter: parent.verticalCenter
                        width: speedText.implicitWidth + 20
                        height: 30
                        radius: 15
                        color: Theme.accentSoft
                        Text {
                            id: speedText
                            anchors.centerIn: parent
                            text: "×" + player.speed
                            color: Theme.accent
                            font.pixelSize: Theme.small
                            font.family: Theme.mono
                        }
                        TapHandler { onTapped: win.showSpeedOptions() }
                    }
                    Rectangle {   // the sleep timer, while it runs; a tap opens its options
                        visible: player.sleepRemaining > 0 || player.sleepAtEndOfTrack
                        anchors.verticalCenter: parent.verticalCenter
                        width: sleepText.implicitWidth + 34
                        height: 30
                        radius: 15
                        color: Theme.accentSoft
                        Icon { name: "moon"; size: 14; color: Theme.accent; x: 9; anchors.verticalCenter: parent.verticalCenter }
                        Text {
                            id: sleepText
                            x: 27
                            anchors.verticalCenter: parent.verticalCenter
                            text: player.sleepAtEndOfTrack ? qsTr("end of track") : Theme.time(player.sleepRemaining * 1000)
                            color: Theme.accent
                            font.pixelSize: Theme.small
                            font.family: Theme.mono
                        }
                        TapHandler { onTapped: win.showSleepOptions() }
                    }
                    IconButton {
                        id: lyricsButton
                        icon: "lyrics"
                        checked: sheet.lyricsShown
                        label: sheet.lyricsShown ? qsTr("Show the cover") : qsTr("Show the lyrics")
                        onClicked: sheet.lyricsShown = !sheet.lyricsShown
                        KeyNavigation.down: seek
                        KeyNavigation.left: downButton
                        KeyNavigation.right: radioButton
                    }
                    IconButton {
                        id: radioButton
                        icon: "radio"
                        checked: player.radio || player.context === "radio"
                        label: checked ? qsTr("Radio is on: similar music follows") : qsTr("Radio is off")
                        onClicked: player.toggleRadio()
                        KeyNavigation.down: seek
                        KeyNavigation.left: lyricsButton
                        KeyNavigation.right: menuButton
                    }
                    IconButton {
                        id: menuButton
                        icon: "more"
                        label: qsTr("Actions")
                        onClicked: win.showPlayerMenu()
                        KeyNavigation.down: seek
                        KeyNavigation.left: radioButton
                    }
                }
            }

            // ---- artwork: a pager. The neighbouring covers wait at the sides and come in with
            // the finger; past a quarter of the way (or on a flick) the page turns ----
            Item {
                id: stage
                anchors { top: header.bottom; left: parent.left; right: parent.right }
                height: full.artSize + 12
                clip: true
                opacity: sheet.lyricsShown ? 0 : 1
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: Theme.medium } }
                property real offset: 0
                readonly property real page: width
                readonly property var before: { player.index; player.count; return player.neighbour(-1) }
                readonly property var after: { player.index; player.count; player.repeat; return player.neighbour(1) }
                property real artScale: player.playing ? 1 : 0.9
                Behavior on artScale { SpringAnimation { spring: 3.2; damping: 0.32 } }

                Cover {
                    visible: stage.offset > 0 && stage.before.id !== undefined
                    art: stage.before.coverArt || ""
                    size: full.artSize
                    corner: 5
                    x: (stage.width - width) / 2 - stage.page + stage.offset
                    y: 4
                    scale: stage.artScale
                }
                Cover {
                    id: art
                    art: player.current.coverArt || ""
                    size: full.artSize
                    corner: 5
                    x: (stage.width - width) / 2 + stage.offset
                    y: 4
                    scale: stage.artScale
                }
                Cover {
                    visible: stage.offset < 0 && stage.after.id !== undefined
                    art: stage.after.coverArt || ""
                    size: full.artSize
                    corner: 5
                    x: (stage.width - width) / 2 + stage.page + stage.offset
                    y: 4
                    scale: stage.artScale
                }
                Icon {   // the heart that bursts on a double tap
                    id: burst
                    name: "heartFilled"
                    size: 120
                    color: "#ffffff"
                    anchors.centerIn: art
                    opacity: 0
                    scale: 0.4
                    SequentialAnimation {
                        id: burstAnim
                        ParallelAnimation {
                            NumberAnimation { target: burst; property: "scale"; from: 0.3; to: 1.15; duration: 200; easing.type: Easing.OutBack }
                            NumberAnimation { target: burst; property: "opacity"; from: 0; to: 1; duration: 120 }
                        }
                        NumberAnimation { target: burst; property: "scale"; to: 1.0; duration: 200 }
                        NumberAnimation { target: burst; property: "opacity"; to: 0; duration: 260 }
                    }
                }
                TapHandler {
                    onDoubleTapped: {
                        if (player.hasCurrent && !player.current.starred)
                            library.setStarred(player.current.id, "song", true)
                        burstAnim.restart()
                    }
                }
                DragHandler {
                    id: skip
                    target: null
                    yAxis.enabled: false
                    dragThreshold: 12
                    onActiveTranslationChanged: {
                        if (!active)
                            return
                        var dx = activeTranslation.x
                        // nothing on that side: the page only gives a little
                        var blocked = (dx > 0 && stage.before.id === undefined) || (dx < 0 && stage.after.id === undefined)
                        stage.offset = blocked ? dx * 0.22 : dx
                    }
                    onActiveChanged: {
                        if (active) { turn.stop(); comeBack.stop(); return }
                        var vx = centroid.velocity.x
                        var forward = (stage.offset < -stage.page * 0.25 || vx < -1200) && stage.after.id !== undefined && stage.offset < 0
                        var back = (stage.offset > stage.page * 0.25 || vx > 1200) && stage.before.id !== undefined && stage.offset > 0
                        if (forward || back) {
                            turn.direction = forward ? -1 : 1
                            turn.start()
                        } else {
                            comeBack.start()
                        }
                    }
                }
                SequentialAnimation {
                    id: turn
                    property int direction: -1
                    NumberAnimation {
                        target: stage; property: "offset"; to: turn.direction * stage.page
                        duration: Theme.reduceMotion ? 0 : 240; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.decelerate
                    }
                    // the neighbour is now in the middle: make it the current track and put the
                    // page back in one step — nothing moves on screen
                    ScriptAction { script: { if (turn.direction < 0) player.next(); else player.skipBack(); stage.offset = 0 } }
                }
                SpringAnimation { id: comeBack; target: stage; property: "offset"; to: 0; spring: 4.5; damping: 0.5 }
            }

            // ---- lyrics, in the artwork's place: the line being sung is lit, and stays in view ----
            Item {
                id: words
                anchors.fill: stage
                opacity: sheet.lyricsShown ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: Theme.medium } }
                Text {
                    anchors.centerIn: parent
                    visible: !lyrics.available
                    text: lyrics.loading ? qsTr("Looking for the lyrics…") : qsTr("No lyrics for this track")
                    color: Theme.textDim
                    font.pixelSize: Theme.body
                }
                ListView {
                    id: lines
                    anchors { fill: parent; leftMargin: 28; rightMargin: 28 }
                    clip: true
                    model: lyrics.lines
                    spacing: 6
                    topMargin: 12
                    bottomMargin: height / 2
                    // follow the song unless the list was scrolled by hand in the last few seconds
                    property bool handled: false
                    onMovementStarted: { handled = true; release.restart() }
                    Timer { id: release; interval: 4000; onTriggered: lines.handled = false }
                    readonly property int line: lyrics.current
                    onLineChanged: if (!handled && line >= 0) follow.restart()
                    NumberAnimation {
                        id: follow
                        target: lines
                        property: "contentY"
                        duration: Theme.slow
                        easing.type: Easing.BezierSpline
                        easing.bezierCurve: Theme.standard
                        function restart() {
                            var item = lines.itemAtIndex(lines.line)
                            if (!item) { lines.positionViewAtIndex(lines.line, ListView.Center); return }
                            stop()
                            to = Math.max(lines.originY - lines.topMargin, item.y - lines.height * 0.38)
                            start()
                        }
                    }
                    delegate: Text {
                        required property int index
                        required property var modelData
                        readonly property bool sung: lyrics.synced && index === lyrics.current
                        width: lines.width
                        text: modelData.v === "" ? "♪" : modelData.v
                        wrapMode: Text.WordWrap
                        color: sung || !lyrics.synced ? Theme.text : Theme.textDim
                        opacity: !lyrics.synced || sung ? 1 : (index < lyrics.current ? 0.45 : 0.7)
                        font.pixelSize: lyrics.synced ? Theme.title : Theme.body + 1
                        font.weight: sung ? Font.Bold : Font.Medium
                        scale: sung ? 1.0 : 0.96
                        transformOrigin: Item.Left
                        Behavior on scale { NumberAnimation { duration: Theme.medium; easing.type: Easing.OutCubic } }
                        Behavior on color { ColorAnimation { duration: Theme.medium } }
                        Behavior on opacity { NumberAnimation { duration: Theme.medium } }
                        TapHandler { enabled: lyrics.synced && modelData.t >= 0; onTapped: player.seek(modelData.t) }
                    }
                }
            }

            // ---- names and the heart ----
            Item {
                id: names
                anchors { top: stage.bottom; topMargin: 10; left: parent.left; right: parent.right; leftMargin: 28; rightMargin: 20 }
                height: 56
                Column {
                    anchors { left: parent.left; right: favourite.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    spacing: 3
                    Text {
                        width: parent.width
                        text: player.current.title || ""
                        color: Theme.text
                        font.pixelSize: Theme.title + 2
                        font.weight: Font.Bold
                        font.letterSpacing: -0.3
                        elide: Text.ElideRight
                    }
                    Text {
                        width: parent.width
                        text: (player.current.artist || "") + (player.current.album ? " · " + player.current.album : "")
                        color: Theme.textDim
                        font.pixelSize: Theme.body
                        elide: Text.ElideRight
                        TapHandler { onTapped: if (player.current.albumId) { var id = player.current.albumId; sheet.close(); win.openAlbum(id) } }
                    }
                }
                IconButton {
                    id: favourite
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    icon: player.current.starred ? "heartFilled" : "heart"
                    color: player.current.starred ? Theme.favourite : Theme.text
                    iconSize: 26
                    label: player.current.starred ? qsTr("Remove from favourites") : qsTr("Add to favourites")
                    onClicked: if (player.hasCurrent) library.setStarred(player.current.id, "song", !player.current.starred)
                    KeyNavigation.down: seek
                    KeyNavigation.up: radioButton
                    // a like pops
                    property bool on: player.current.starred === true
                    onOnChanged: if (on && !Theme.reduceMotion) pop.restart()
                    SequentialAnimation {
                        id: pop
                        NumberAnimation { target: favourite; property: "scale"; to: 1.35; duration: 120; easing.type: Easing.OutCubic }
                        SpringAnimation { target: favourite; property: "scale"; to: 1; spring: 5; damping: 0.3 }
                    }
                }
            }

            // ---- seek ----
            SeekBar {
                id: seek
                anchors { top: names.bottom; topMargin: 0; left: parent.left; right: parent.right; leftMargin: 18; rightMargin: 18 }
                position: player.position
                duration: player.duration
                loaded: player.loaded
                wave: player.waveform
                stepMs: settings.seekStepSec * 1000
                onSeekRequested: (ms) => player.seek(ms)
                KeyNavigation.up: favourite
                KeyNavigation.down: playButton
            }
            Text {
                anchors { top: seek.bottom; topMargin: 2; left: seek.left; leftMargin: 10 }
                text: Theme.time(seek.shown)
                color: Theme.textDim
                font.pixelSize: Theme.small
                font.family: Theme.mono
            }
            Text {
                anchors { top: seek.bottom; topMargin: 2; horizontalCenter: seek.horizontalCenter }
                visible: text !== ""
                text: player.error !== "" ? player.error
                    : player.buffering && player.playing ? qsTr("Buffering…")
                    : (player.current.suffix ? String(player.current.suffix).toUpperCase() + (player.current.bitRate > 0 ? " · " + player.current.bitRate + " kbit/s" : "") : "")
                color: player.error !== "" ? Theme.danger : Theme.textDim
                opacity: player.error !== "" ? 1 : 0.7
                font.pixelSize: Theme.small - 1
                font.family: Theme.mono
            }
            Text {
                anchors { top: seek.bottom; topMargin: 2; right: seek.right; rightMargin: 10 }
                text: "-" + Theme.time(Math.max(0, player.duration - seek.shown))
                color: Theme.textDim
                font.pixelSize: Theme.small
                font.family: Theme.mono
            }

            // ---- transport ----
            Row {
                id: transport
                anchors { top: seek.bottom; topMargin: 24; horizontalCenter: parent.horizontalCenter }
                spacing: Math.max(6, Math.min(22, (full.width - 360) / 4))
                IconButton {
                    id: shuffleButton
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "shuffle"
                    checked: player.shuffle
                    label: player.shuffle ? qsTr("Shuffle is on") : qsTr("Shuffle is off")
                    onClicked: player.toggleShuffle()
                    KeyNavigation.right: prevButton
                    KeyNavigation.up: seek
                    KeyNavigation.down: peek
                }
                IconButton {
                    id: prevButton
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "prev"; size: 56; iconSize: 32
                    label: qsTr("Previous")
                    onClicked: player.previous()
                    KeyNavigation.left: shuffleButton
                    KeyNavigation.right: playButton
                    KeyNavigation.up: seek
                    KeyNavigation.down: peek
                }
                IconButton {
                    id: playButton
                    objectName: "playButton"
                    focus: true
                    icon: player.playing ? "pause" : "play"
                    size: 72; iconSize: 36
                    filled: true
                    // a rounded square while playing, a circle when paused: a small morph that reads as state
                    corner: player.playing ? 0.3 : 0.5
                    label: player.playing ? qsTr("Pause") : qsTr("Play")
                    onClicked: player.toggle()
                    KeyNavigation.left: prevButton
                    KeyNavigation.right: nextButton
                    KeyNavigation.up: seek
                    KeyNavigation.down: peek
                }
                IconButton {
                    id: nextButton
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "next"; size: 56; iconSize: 32
                    label: qsTr("Next")
                    onClicked: player.next()
                    KeyNavigation.left: playButton
                    KeyNavigation.right: repeatButton
                    KeyNavigation.up: seek
                    KeyNavigation.down: peek
                }
                IconButton {
                    id: repeatButton
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "repeat"
                    checked: player.repeat !== 0
                    label: [qsTr("Repeat is off"), qsTr("Repeating the queue"), qsTr("Repeating this track")][player.repeat]
                    onClicked: player.cycleRepeat()
                    KeyNavigation.left: nextButton
                    KeyNavigation.up: seek
                    KeyNavigation.down: peek
                    Text {   // "1" badge for repeat-one
                        visible: player.repeat === 2
                        anchors { right: parent.right; rightMargin: 6; top: parent.top; topMargin: 4 }
                        text: "1"
                        color: Theme.accent
                        font.pixelSize: 11
                        font.weight: Font.Bold
                    }
                }
            }

            // ======================= the queue panel =======================
            Rectangle {
                id: panel
                objectName: "queuePanel"
                x: sheet.sideQueue ? sheet.width - sheet.queueWidth - full.x : 0
                y: sheet.sideQueue ? 0 : parent.height - height
                width: sheet.sideQueue ? sheet.queueWidth : parent.width
                height: sheet.sideQueue ? parent.height : sheet.peekH + sheet.queueRange * sheet.queue
                color: sheet.sideQueue ? Qt.rgba(Theme.surface.r, Theme.surface.g, Theme.surface.b, 0.72) : Theme.surfaceHigh
                topLeftRadius: sheet.sideQueue ? 0 : 24
                topRightRadius: sheet.sideQueue ? 0 : 24
                Rectangle { visible: sheet.sideQueue; width: 1; height: parent.height; color: Theme.text; opacity: 0.08 }
                MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: (wheel) => wheel.accepted = true }
                // a MouseArea stops touches, but pointer handlers underneath still see a mouse press: this takes it
                TapHandler { acceptedButtons: Qt.AllButtons; gesturePolicy: TapHandler.WithinBounds; grabPermissions: PointerHandler.ApprovesTakeOverByAnything; }

                Item {
                    id: peek
                    width: parent.width
                    height: sheet.peekH
                    activeFocusOnTab: !sheet.sideQueue
                    Keys.onReturnPressed: sheet.toggleQueue()
                    Keys.onEnterPressed: sheet.toggleQueue()
                    Keys.onUpPressed: playButton.forceActiveFocus()
                    Keys.onDownPressed: if (sheet.queueShown || sheet.sideQueue) queueList.forceActiveFocus()
                    Accessible.role: Accessible.Button
                    Accessible.name: sheet.queueShown ? qsTr("Show the player") : qsTr("Show the queue")
                    readonly property var next: { player.index; player.count; return player.upNext() }

                    Rectangle {
                        anchors { fill: parent; margins: 4 }
                        radius: 20
                        color: "transparent"
                        border.width: peek.activeFocus ? 2 : 0
                        border.color: Theme.accent
                    }
                    Icon {
                        id: peekIcon
                        name: "queue"
                        color: Theme.accent
                        x: 20
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Column {
                        anchors { left: peekIcon.right; leftMargin: 14; right: peekTail.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        spacing: 2
                        Text {
                            width: parent.width
                            text: sheet.queueOpen > 0.5 ? qsTr("Queue") : (peek.next.title ? qsTr("Up next: %1").arg(peek.next.title) : qsTr("End of the queue"))
                            color: Theme.text
                            font.pixelSize: Theme.body
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            width: parent.width
                            text: sheet.queueOpen > 0.5 ? qsTr("%n track(s)", "", player.count) : (peek.next.artist || "")
                            visible: text !== ""
                            color: Theme.textDim
                            font.pixelSize: Theme.small + 1
                            elide: Text.ElideRight
                        }
                    }
                    Row {
                        id: peekTail
                        anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        IconButton {
                            visible: sheet.queueOpen > 0.5 && player.count > 0
                            icon: "trash"
                            color: Theme.textDim
                            label: qsTr("Clear the queue")
                            activeFocusOnTab: sheet.queueShown || sheet.sideQueue
                            onClicked: { player.clear(); sheet.close() }
                        }
                        Icon {
                            name: "up"
                            visible: !sheet.sideQueue
                            color: Theme.textDim
                            rotation: 180 * sheet.queue
                            anchors.verticalCenter: parent.verticalCenter
                            width: 40
                        }
                    }
                    TapHandler { enabled: !sheet.sideQueue; onTapped: sheet.toggleQueue() }
                    DragHandler {
                        enabled: !sheet.sideQueue
                        target: null
                        xAxis.enabled: false
                        dragThreshold: 8
                        property real start: 0
                        onActiveChanged: {
                            if (active) { queueSettle.stop(); start = sheet.queue; return }
                            var vy = centroid.velocity.y
                            var open = vy < -600 ? true : (vy > 600 ? false : sheet.queue > 0.5)
                            if (sheet.queueShown === open) sheet.animateQueue(open ? 1 : 0)
                            else sheet.queueShown = open
                            if (open) queueList.forceActiveFocus()
                        }
                        onActiveTranslationChanged: if (active) sheet.queue = Math.max(0, Math.min(1, start - activeTranslation.y / sheet.queueRange))
                    }
                }
                ListView {
                    id: queueList
                    anchors { top: peek.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
                    visible: sheet.queueOpen > 0.02
                    opacity: sheet.queueOpen
                    clip: true
                    activeFocusOnTab: sheet.queueShown || sheet.sideQueue
                    // standing at the side, the list keeps the playing track in view
                    property int playing: player.index
                    onPlayingChanged: if (sheet.sideQueue && !moving) positionViewAtIndex(playing, ListView.Contain)
                    keyNavigationEnabled: true
                    highlightMoveDuration: 0
                    model: player
                    onVisibleChanged: if (visible) { currentIndex = player.index; positionViewAtIndex(player.index, ListView.Center) }
                    // pulling the list down past its top goes back to the player
                    onDragEnded: if (!sheet.sideQueue && contentY < originY - 56) sheet.queueShown = false
                    move: Transition { NumberAnimation { properties: "y"; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.standard } }
                    displaced: Transition { NumberAnimation { properties: "y"; duration: Theme.medium; easing.type: Easing.BezierSpline; easing.bezierCurve: Theme.standard } }
                    remove: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.quick } }
                    delegate: ListRow {
                        width: queueList.width
                        title: model.title
                        subtitle: model.artist
                        art: model.coverArt
                        trailing: Theme.time(model.duration * 1000)
                        starred: model.starred
                        highlighted: index === player.index
                        current: ListView.isCurrentItem && queueList.activeFocus
                        opacity: index < player.index ? 0.5 : 1
                        onActivated: { queueList.currentIndex = index; player.jumpTo(index) }
                        onMenuRequested: { queueList.currentIndex = index; win.showQueueActions(index) }
                    }
                    Keys.onReturnPressed: if (currentIndex >= 0) player.jumpTo(currentIndex)
                    Keys.onEnterPressed: if (currentIndex >= 0) player.jumpTo(currentIndex)
                    Keys.onDeletePressed: if (currentIndex >= 0) player.removeAt(currentIndex)
                    Keys.onPressed: (event) => {
                        if (currentIndex < 0)
                            return
                        var shift = event.modifiers & Qt.ShiftModifier
                        if (shift && event.key === Qt.Key_Up && currentIndex > 0) {
                            player.move(currentIndex, currentIndex - 1); event.accepted = true
                        } else if (shift && event.key === Qt.Key_Down && currentIndex < count - 1) {
                            player.move(currentIndex, currentIndex + 1); event.accepted = true
                        } else if (event.key === Qt.Key_Up && currentIndex === 0) {
                            (sheet.sideQueue ? playButton : peek).forceActiveFocus(); event.accepted = true
                        } else if (event.key === Qt.Key_M || event.key === Qt.Key_Menu) {
                            win.showQueueActions(currentIndex); event.accepted = true
                        }
                    }
                    ScrollMark { view: queueList }
                }
            }
        }
    }
}
