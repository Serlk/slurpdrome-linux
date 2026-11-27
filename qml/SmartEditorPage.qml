import QtQuick

// The rules of a smart playlist: any number of "field — condition — value" lines, matched
// all together or any one of them, with an order and a limit.
FocusScope {
    id: page
    property string playlistId: ""      // "" = a new one
    property bool matchAll: true
    property var rules: []              // [{ field, op, value }]
    property string sort: "RANDOM"
    property int limit: 100
    property int rev: 0                 // bumped on every edit: refreshes what depends on the rules

    readonly property var fields: library.smartFields()
    readonly property var sorts: library.smartSorts()
    readonly property var templates: library.smartTemplates()
    readonly property var limits: [0, 25, 50, 100, 200, 500]
    readonly property string spec: { rev; return JSON.stringify({ matchAll: matchAll, rules: rules, sort: sort, limit: limit }) }
    readonly property int matches: library.smartMatchCount(spec)

    function fieldOf(code) {
        for (var i = 0; i < fields.length; ++i)
            if (fields[i].code === code) return fields[i]
        return fields[0]
    }
    function load(text) {
        var s = {}
        try { s = JSON.parse(text) } catch (e) { }
        matchAll = s.matchAll !== false
        rules = (s.rules || []).map((r) => ({ field: r.field || "GENRE", op: r.op || "CONTAINS", value: r.value || "" }))
        sort = s.sort || "RANDOM"
        limit = s.limit === undefined ? 100 : s.limit
        rev++
    }
    function addRule() {
        rules = rules.concat([{ field: "GENRE", op: "CONTAINS", value: "" }])
        rev++
    }
    function removeRule(i) {
        var copy = rules.slice()
        copy.splice(i, 1)
        rules = copy
        rev++
    }
    function setField(i, code) {
        var ops = library.smartOps(fieldOf(code).type)
        rules[i].field = code
        rules[i].op = ops[0].code       // the old condition may not exist for this kind of field
        rules[i].value = ""
        rules = rules.slice()
        rev++
    }
    function setOp(i, code) { rules[i].op = code; rules = rules.slice(); rev++ }
    function setValue(i, text) { rules[i].value = text; rev++ }   // no rebuild: the field keeps its cursor
    function save() {
        var n = name.text.trim()
        if (n === "") { name.forceActiveFocus(); win.toast(qsTr("Give the playlist a name")); return }
        var id = library.saveSmartPlaylist(playlistId, n, spec)
        downloads.reconcile()
        win.back()
        if (playlistId === "")
            win.openSmartPlaylist(id)
    }
    Component.onCompleted: {
        if (playlistId !== "") {
            var p = library.smartPlaylist(playlistId)
            name.text = p.name || ""
            load(p.spec || "{}")
        } else {
            addRule()
        }
    }

    PageHeader {
        id: header
        width: parent.width
        canGoBack: true
        onBack: win.back()
        title: page.playlistId === "" ? qsTr("New smart playlist") : qsTr("Edit the rules")
        subtitle: qsTr("%n track(s) match", "", page.matches)
        TextButton { primary: true; icon: "check"; text: qsTr("Save"); onClicked: page.save() }
    }
    Flickable {
        id: scroll
        anchors { top: header.bottom; left: parent.left; right: parent.right; bottom: parent.bottom }
        contentHeight: body.height + 24 + win.bottomInset
        clip: true
        Column {
            id: body
            width: scroll.width
            spacing: 4

            Item {
                width: body.width
                height: 52
                Field {
                    id: name
                    focus: true
                    anchors { fill: parent; leftMargin: Theme.pad; rightMargin: Theme.pad; topMargin: 4; bottomMargin: 4 }
                    placeholder: qsTr("Name")
                }
            }
            Choice {
                visible: page.playlistId === ""
                width: body.width
                label: qsTr("Start from")
                names: [qsTr("My own rules")].concat(page.templates.map((t) => t.name))
                property int picked: 0
                index: picked
                onPicked: (i) => {
                    picked = i
                    if (i > 0) {
                        page.load(page.templates[i - 1].spec)
                        if (name.text.trim() === "") name.text = page.templates[i - 1].name
                    }
                }
            }
            Choice {
                width: body.width
                label: qsTr("A track must match")
                names: [qsTr("every rule"), qsTr("any rule")]
                index: page.matchAll ? 0 : 1
                onPicked: (i) => { page.matchAll = i === 0; page.rev++ }
            }

            Repeater {
                model: page.rules.length
                Item {
                    id: line
                    required property int index
                    readonly property var rule: page.rules[index] || ({ field: "GENRE", op: "CONTAINS", value: "" })
                    readonly property var field: page.fieldOf(rule.field)
                    readonly property var ops: library.smartOps(field.type)
                    readonly property bool needsValue: field.type !== "bool" && rule.op !== "NEVER"
                    width: body.width
                    height: 52
                    Row {
                        anchors { left: parent.left; leftMargin: Theme.pad; right: remove.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                        spacing: 6
                        TextButton {
                            id: fieldButton
                            text: line.field.label
                            icon: "down"
                            onClicked: fieldMenu.open()
                            KeyNavigation.right: opButton
                            Dropdown {
                                id: fieldMenu
                                y: parent.height + 4
                                names: page.fields.map((f) => f.label)
                                index: Math.max(0, page.fields.findIndex((f) => f.code === line.rule.field))
                                onPicked: (i) => page.setField(line.index, page.fields[i].code)
                                onClosed: fieldButton.forceActiveFocus()
                            }
                        }
                        TextButton {
                            id: opButton
                            text: (line.ops.find((o) => o.code === line.rule.op) || line.ops[0]).label
                            icon: "down"
                            onClicked: opMenu.open()
                            KeyNavigation.left: fieldButton
                            KeyNavigation.right: line.needsValue ? value : remove
                            Dropdown {
                                id: opMenu
                                y: parent.height + 4
                                names: line.ops.map((o) => o.label)
                                index: Math.max(0, line.ops.findIndex((o) => o.code === line.rule.op))
                                onPicked: (i) => page.setOp(line.index, line.ops[i].code)
                                onClosed: opButton.forceActiveFocus()
                            }
                        }
                        Field {
                            id: value
                            visible: line.needsValue
                            width: Math.max(90, parent.width - fieldButton.width - opButton.width - 12)
                            height: 40
                            placeholder: line.rule.op === "BETWEEN" ? "2000..2009" : (line.field.type === "days" ? qsTr("days") : qsTr("value"))
                            hints: line.field.type === "text" ? Qt.ImhNoAutoUppercase : Qt.ImhPreferNumbers
                            Component.onCompleted: text = line.rule.value
                            onTextChanged: if (text !== line.rule.value) page.setValue(line.index, text)
                            KeyNavigation.left: opButton
                            KeyNavigation.right: remove
                        }
                    }
                    IconButton {
                        id: remove
                        anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        icon: "trash"
                        color: Theme.textDim
                        label: qsTr("Remove this rule")
                        onClicked: page.removeRule(line.index)
                    }
                }
            }
            Item {
                width: body.width
                height: 52
                TextButton {
                    x: Theme.pad
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "plus"
                    text: qsTr("Add a rule")
                    onClicked: page.addRule()
                }
            }
            Choice {
                width: body.width
                label: qsTr("Order")
                names: page.sorts.map((s) => s.label)
                index: Math.max(0, page.sorts.findIndex((s) => s.code === page.sort))
                onPicked: (i) => { page.sort = page.sorts[i].code; page.rev++ }
            }
            Choice {
                width: body.width
                label: qsTr("At most")
                names: page.limits.map((n) => n === 0 ? qsTr("No limit") : qsTr("%n track(s)", "", n))
                index: Math.max(0, page.limits.indexOf(page.limit))
                onPicked: (i) => { page.limit = page.limits[i]; page.rev++ }
            }
            Item {
                visible: page.playlistId !== ""
                width: body.width
                height: 56
                TextButton {
                    x: Theme.pad
                    anchors.verticalCenter: parent.verticalCenter
                    danger: true
                    icon: "trash"
                    property bool armed: false
                    text: armed ? qsTr("Really delete?") : qsTr("Delete the playlist")
                    onClicked: {
                        if (!armed) { armed = true; return }
                        library.deleteSmartPlaylist(page.playlistId)
                        downloads.reconcile()
                        win.back()
                    }
                    onActiveFocusChanged: if (!activeFocus) armed = false
                }
            }
        }
    }
}
