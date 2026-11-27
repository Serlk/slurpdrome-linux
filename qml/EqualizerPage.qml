import QtQuick

// The equaliser: the response curve, the profiles, the bands of the one being edited, and
// the AutoEq catalogue of headphone corrections. What is heard follows the sliders at once;
// leaving without saving goes back to the saved profile.
FocusScope {
    id: page
    property var draft: equalizer.active
    property string draftOf: equalizer.activeId
    property bool finding: false
    property string query: ""
    readonly property bool dirty: JSON.stringify(strip(draft)) !== JSON.stringify(strip(equalizer.active))
    readonly property var found: { equalizer.catalogState; return finding ? equalizer.search(query) : [] }

    function strip(p) { return { preampDb: p.preampDb, bands: p.bands } }
    function edit(change) {
        var copy = JSON.parse(JSON.stringify(draft))
        change(copy)
        draft = copy
        equalizer.preview(copy)
    }
    function reload() {
        draft = equalizer.active
        draftOf = equalizer.activeId
        equalizer.endPreview()
    }
    function bandLabel(b) {
        var f = b.freq >= 1000 ? qsTr("%1 kHz").arg((b.freq / 1000).toFixed(1)) : qsTr("%1 Hz").arg(Math.round(b.freq))
        return f + (b.type === "LOW_SHELF" ? " LS" : b.type === "HIGH_SHELF" ? " HS" : "")
    }
    Connections {
        target: equalizer
        function onChanged() { if (equalizer.activeId !== page.draftOf || !page.dirty) page.reload() }
        function onImported(name) {
            page.finding = false
            win.toast(qsTr("“%1” is now used for %2").arg(name).arg(equalizer.deviceLabel || qsTr("this device")))
        }
    }
    Component.onDestruction: equalizer.endPreview()

    PageHeader {
        id: header
        width: parent.width
        title: qsTr("Equaliser")
        canGoBack: true
        onBack: win.back()
        TextButton {
            objectName: "eqSwitch"
            primary: equalizer.enabled
            text: equalizer.enabled ? qsTr("On") : qsTr("Off")
            onClicked: equalizer.enabled = !equalizer.enabled
        }
    }
    Flickable {
        id: scroll
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        contentHeight: body.height + 24 + win.bottomInset
        clip: true
        Column {
            id: body
            width: scroll.width

            // ---- the response of the whole chain, 20 Hz … 20 kHz, ±15 dB ----
            Item {
                width: body.width
                height: 176
                Rectangle {
                    id: plot
                    anchors { fill: parent; margins: Theme.pad; topMargin: 8; bottomMargin: 8 }
                    radius: Theme.radiusM
                    color: Theme.surface
                    Canvas {
                        id: curve
                        anchors { fill: parent; margins: 10 }
                        property var points: equalizer.response(page.draft, 96)
                        property color line: equalizer.enabled ? Theme.accent : Theme.outline
                        property color grid: Theme.divider
                        onPointsChanged: requestPaint()
                        onLineChanged: requestPaint()
                        onGridChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.reset()
                            var w = width, h = height
                            function fx(f) { return Math.log(f / 20) / Math.log(1000) * w }
                            function fy(db) { return h / 2 - Math.max(-15, Math.min(15, db)) / 15 * h / 2 }
                            ctx.strokeStyle = grid
                            ctx.lineWidth = 1
                            ctx.beginPath()
                            var marks = [100, 1000, 10000]
                            for (var m = 0; m < marks.length; ++m) { ctx.moveTo(fx(marks[m]), 0); ctx.lineTo(fx(marks[m]), h) }
                            ctx.moveTo(0, h / 2); ctx.lineTo(w, h / 2)
                            ctx.stroke()
                            // the area between the curve and the zero line, then the curve itself
                            ctx.beginPath()
                            ctx.moveTo(0, h / 2)
                            for (var i = 0; i < points.length; ++i)
                                ctx.lineTo(i / (points.length - 1) * w, fy(points[i]))
                            ctx.lineTo(w, h / 2)
                            ctx.closePath()
                            ctx.fillStyle = Qt.rgba(line.r, line.g, line.b, 0.14)
                            ctx.fill()
                            ctx.beginPath()
                            for (var j = 0; j < points.length; ++j) {
                                var x = j / (points.length - 1) * w, y = fy(points[j])
                                if (j === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                            }
                            ctx.strokeStyle = line
                            ctx.lineWidth = 3
                            ctx.lineJoin = "round"
                            ctx.stroke()
                        }
                    }
                    Text { anchors { left: parent.left; bottom: parent.bottom; margins: 6 } text: "20"; color: Theme.textDim; font.pixelSize: 10; font.family: Theme.mono }
                    Text { anchors { right: parent.right; bottom: parent.bottom; margins: 6 } text: "20k"; color: Theme.textDim; font.pixelSize: 10; font.family: Theme.mono }
                    Text { anchors { right: parent.right; top: parent.top; margins: 6 } text: "+15 dB"; color: Theme.textDim; font.pixelSize: 10; font.family: Theme.mono }
                }
            }

            // ---- the output device and its binding ----
            Item {
                width: body.width
                height: 64
                visible: equalizer.deviceLabel !== ""
                Icon { id: deviceIcon; name: "note"; size: 22; color: Theme.accent; x: Theme.pad; anchors.verticalCenter: parent.verticalCenter }
                Column {
                    anchors { left: deviceIcon.right; leftMargin: 12; right: bindButton.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    spacing: 2
                    Text { width: parent.width; text: equalizer.deviceLabel; color: Theme.text; font.pixelSize: Theme.body; elide: Text.ElideRight }
                    Text {
                        width: parent.width
                        text: equalizer.deviceBound ? qsTr("This profile is switched on with the device") : qsTr("No profile of its own")
                        color: Theme.textDim
                        font.pixelSize: Theme.small + 1
                        elide: Text.ElideRight
                    }
                }
                TextButton {
                    id: bindButton
                    objectName: "eqBind"
                    anchors { right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                    primary: equalizer.deviceBound
                    text: equalizer.deviceBound ? qsTr("Bound") : qsTr("Bind")
                    onClicked: equalizer.bindDevice(!equalizer.deviceBound)
                }
            }

            // ---- profiles ----
            Text { x: Theme.pad; height: 34; verticalAlignment: Text.AlignBottom; text: qsTr("Profiles"); color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
            Item { width: 1; height: 8 }
            Flow {
                x: Theme.pad
                width: body.width - 2 * Theme.pad
                spacing: 8
                Repeater {
                    model: equalizer.profiles
                    Rectangle {
                        id: chip
                        required property var modelData
                        readonly property bool current: modelData.id === equalizer.activeId
                        objectName: "eqProfile-" + modelData.id
                        width: Math.min(chipText.implicitWidth + 28, body.width - 2 * Theme.pad)
                        height: 36
                        radius: 18
                        color: current ? Theme.accent : Theme.surfaceHigh
                        border.width: activeFocus ? 2 : 0
                        border.color: current ? Theme.text : Theme.accent
                        activeFocusOnTab: true
                        Behavior on color { ColorAnimation { duration: Theme.quick } }
                        Text {
                            id: chipText
                            anchors { fill: parent; leftMargin: 14; rightMargin: 14 }
                            verticalAlignment: Text.AlignVCenter
                            text: chip.modelData.label
                            color: chip.current ? Theme.accentInk : Theme.text
                            font.pixelSize: Theme.small + 2
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                        }
                        function pick() { equalizer.select(modelData.id); page.reload() }
                        TapHandler { onTapped: chip.pick() }
                        Keys.onReturnPressed: pick()
                        Keys.onEnterPressed: pick()
                        Keys.onSpacePressed: pick()
                        Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
                        Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
                        Keys.onRightPressed: nextItemInFocusChain(true).forceActiveFocus()
                        Keys.onLeftPressed: nextItemInFocusChain(false).forceActiveFocus()
                    }
                }
            }
            Item { width: 1; height: 10 }
            Row {
                x: Theme.pad
                spacing: 8
                TextButton {
                    objectName: "eqFind"
                    icon: page.finding ? "close" : "search"
                    text: page.finding ? qsTr("Close the catalogue") : qsTr("Find my headphones")
                    onClicked: { page.finding = !page.finding; if (page.finding) { equalizer.loadCatalog(); finder.forceActiveFocus() } }
                }
                TextButton {
                    visible: page.draft.origin !== "builtin"
                    icon: "trash"
                    danger: true
                    text: qsTr("Delete")
                    onClicked: { equalizer.remove(page.draft.id); page.reload() }
                }
            }

            // ---- AutoEq: corrections measured for thousands of headphones ----
            Column {
                width: body.width
                visible: page.finding
                Item { width: 1; height: 10 }
                Field {
                    id: finder
                    objectName: "eqQuery"
                    x: Theme.pad
                    width: body.width - 2 * Theme.pad
                    icon: "search"
                    placeholder: qsTr("Headphone model")
                    hints: Qt.ImhNoPredictiveText
                    onTextChanged: page.query = text
                }
                Text {
                    x: Theme.pad
                    width: body.width - 2 * Theme.pad
                    height: 40
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.Wrap
                    color: equalizer.catalogError !== "" ? Theme.danger : Theme.textDim
                    font.pixelSize: Theme.small + 1
                    text: equalizer.catalogError !== "" ? qsTr("AutoEq: %1").arg(equalizer.catalogError)
                          : equalizer.catalogState === "loading" ? qsTr("Loading the catalogue…")
                          : page.query.trim().length < 2 ? qsTr("%n profile(s) from AutoEq", "", equalizer.catalogSize)
                          : page.found.length === 0 ? qsTr("Nothing found") : ""
                }
                Repeater {
                    model: page.found
                    Item {
                        id: hit
                        required property var modelData
                        width: body.width
                        height: 56
                        activeFocusOnTab: true
                        Rectangle {
                            anchors { fill: parent; leftMargin: 6; rightMargin: 6; topMargin: 1; bottomMargin: 1 }
                            radius: Theme.radius
                            color: hit.activeFocus ? Theme.surfaceHigh : "transparent"
                            border.width: hit.activeFocus ? 2 : 0
                            border.color: Theme.accent
                        }
                        Column {
                            anchors { left: parent.left; leftMargin: Theme.pad; right: parent.right; rightMargin: Theme.pad; verticalCenter: parent.verticalCenter }
                            spacing: 2
                            Text { width: parent.width; text: hit.modelData.name; color: Theme.text; font.pixelSize: Theme.body; elide: Text.ElideRight }
                            Text {
                                width: parent.width
                                text: equalizer.importing === hit.modelData.path ? qsTr("Downloading…") : hit.modelData.source
                                color: equalizer.importing === hit.modelData.path ? Theme.accent : Theme.textDim
                                font.pixelSize: Theme.small + 1
                                elide: Text.ElideRight
                            }
                        }
                        function pick() { equalizer.importAutoEq(modelData.path) }
                        TapHandler { onTapped: hit.pick() }
                        Keys.onReturnPressed: pick()
                        Keys.onEnterPressed: pick()
                        Keys.onDownPressed: nextItemInFocusChain(true).forceActiveFocus()
                        Keys.onUpPressed: nextItemInFocusChain(false).forceActiveFocus()
                    }
                }
            }

            // ---- the bands of the profile in effect ----
            Column {
                width: body.width
                visible: !page.finding
                Text { x: Theme.pad; height: 40; verticalAlignment: Text.AlignBottom; text: page.draft.label; color: Theme.accent; font.pixelSize: Theme.small + 1; font.weight: Font.DemiBold }
                Text {
                    x: Theme.pad
                    width: body.width - 2 * Theme.pad
                    visible: page.draft.origin === "autoeq"
                    topPadding: 4
                    wrapMode: Text.Wrap
                    text: qsTr("A measured correction with %n filter(s); it rarely needs touching", "", page.draft.bands.length)
                    color: Theme.textDim
                    font.pixelSize: Theme.small + 1
                }
                Slider {
                    objectName: "eqPreamp"
                    width: body.width
                    label: qsTr("Preamp")
                    from: -15
                    to: 6
                    value: page.draft.preampDb
                    onMoved: (v) => page.edit((p) => p.preampDb = v)
                }
                Repeater {
                    model: page.draft.bands.length
                    Slider {
                        required property int index
                        objectName: "eqBand" + index
                        width: body.width
                        label: page.bandLabel(page.draft.bands[index])
                        value: page.draft.bands[index].gainDb
                        onMoved: (v) => page.edit((p) => p.bands[index].gainDb = v)
                    }
                }
                Item { width: 1; height: 10 }
                Row {
                    x: Theme.pad
                    spacing: 8
                    TextButton {
                        objectName: "eqSave"
                        primary: true
                        enabled: page.dirty
                        text: qsTr("Save")
                        onClicked: { equalizer.commit(page.draft); page.reload(); win.toast(qsTr("Profile saved")) }
                    }
                    TextButton { enabled: page.dirty; text: qsTr("Undo"); onClicked: page.reload() }
                    TextButton {
                        text: qsTr("Flatten")
                        onClicked: page.edit((p) => { p.preampDb = 0; for (var i = 0; i < p.bands.length; ++i) p.bands[i].gainDb = 0 })
                    }
                }
            }
        }
    }
}
