import QtQuick
import QtQuick.Shapes

// Line icons drawn on a 24 × 24 grid. `s` = stroked outline, otherwise a filled shape.
Item {
    id: root
    property string name
    property color color: Theme.text
    property real size: 24
    implicitWidth: size
    implicitHeight: size

    readonly property var table: ({
        "play": { d: "M8 5 L19 12 L8 19 Z" },
        "pause": { d: "M7 5 H10.5 V19 H7 Z M13.5 5 H17 V19 H13.5 Z" },
        "next": { d: "M6 6 L14.5 12 L6 18 Z M16 6 H18 V18 H16 Z" },
        "prev": { d: "M18 6 L9.5 12 L18 18 Z M6 6 H8 V18 H6 Z" },
        "back": { s: true, d: "M15 5 L8 12 L15 19" },
        "down": { s: true, d: "M5 9 L12 16 L19 9" },
        "search": { s: true, d: "M4 10.5 a6.5 6.5 0 1 0 13 0 a6.5 6.5 0 1 0 -13 0 M15.5 15.5 L20 20" },
        "home": { s: true, d: "M4 11 L12 4 L20 11 V20 H14.5 V14 H9.5 V20 H4 Z" },
        "library": { s: true, d: "M5 4 V20 M9.5 4 V20 M14 5 L19 19.5" },
        "settings": { s: true, d: "M4 7 H9 M13 7 H20 M4 17 H13 M17 17 H20 M9 7 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0 M13 17 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0" },
        "heart": { s: true, d: "M12 20 C5 14.5 3 11.5 3 8.5 A4.5 4.5 0 0 1 12 7 A4.5 4.5 0 0 1 21 8.5 C21 11.5 19 14.5 12 20 Z" },
        "heartFilled": { d: "M12 20 C5 14.5 3 11.5 3 8.5 A4.5 4.5 0 0 1 12 7 A4.5 4.5 0 0 1 21 8.5 C21 11.5 19 14.5 12 20 Z" },
        "queue": { s: true, d: "M4 7 H16 M4 12 H16 M4 17 H11 M15 14.5 L20 17.5 L15 20.5 Z" },
        "shuffle": { s: true, d: "M4 7 H7 C11 7 13 17 17 17 H20 M17.5 14.5 L20 17 L17.5 19.5 M4 17 H7 C8.5 17 9.5 15.8 10.5 14.3 M13.5 9.7 C14.5 8.2 15.5 7 17 7 H20 M17.5 4.5 L20 7 L17.5 9.5" },
        "repeat": { s: true, d: "M17 3.5 L20 6.5 L17 9.5 M4 11 V9.5 A3 3 0 0 1 7 6.5 H20 M7 20.5 L4 17.5 L7 14.5 M20 13 V14.5 A3 3 0 0 1 17 17.5 H4" },
        "more": { d: "M4.4 12 a1.6 1.6 0 1 0 3.2 0 a1.6 1.6 0 1 0 -3.2 0 M10.4 12 a1.6 1.6 0 1 0 3.2 0 a1.6 1.6 0 1 0 -3.2 0 M16.4 12 a1.6 1.6 0 1 0 3.2 0 a1.6 1.6 0 1 0 -3.2 0" },
        "close": { s: true, d: "M6 6 L18 18 M18 6 L6 18" },
        "plus": { s: true, d: "M12 5 V19 M5 12 H19" },
        "sync": { s: true, d: "M19.5 12 A7.5 7.5 0 0 1 6 16.5 M4.5 12 A7.5 7.5 0 0 1 18 7.5 M18 3.5 V7.5 H14 M6 20.5 V16.5 H10" },
        "trash": { s: true, d: "M5 7 H19 M9.5 7 V4.5 H14.5 V7 M7 7 L8 20 H16 L17 7" },
        "note": { s: true, d: "M9 17.5 V6 L19 4 V15.5 M3 17.5 a3 3 0 1 0 6 0 a3 3 0 1 0 -6 0 M13 15.5 a3 3 0 1 0 6 0 a3 3 0 1 0 -6 0" },
        "person": { s: true, d: "M8 8 a4 4 0 1 0 8 0 a4 4 0 1 0 -8 0 M4.5 20 C5.5 15 18.5 15 19.5 20" },
        "list": { s: true, d: "M8 7 H20 M8 12 H20 M8 17 H20 M4 7 H4.1 M4 12 H4.1 M4 17 H4.1" },
        "up": { s: true, d: "M5 15 L12 8 L19 15" },
        "eye": { s: true, d: "M2.5 12 C5.5 6.5 18.5 6.5 21.5 12 C18.5 17.5 5.5 17.5 2.5 12 Z M9.5 12 a2.5 2.5 0 1 0 5 0 a2.5 2.5 0 1 0 -5 0" },
        "eyeOff": { s: true, d: "M2.5 12 C5.5 6.5 18.5 6.5 21.5 12 C18.5 17.5 5.5 17.5 2.5 12 Z M9.5 12 a2.5 2.5 0 1 0 5 0 a2.5 2.5 0 1 0 -5 0 M4.5 4 L19.5 20" },
        "download": { s: true, d: "M12 4 V15 M7 10.5 L12 15.5 L17 10.5 M5 20 H19" },
        "radio": { s: true, d: "M10.5 12 a1.5 1.5 0 1 0 3 0 a1.5 1.5 0 1 0 -3 0 M8.2 8.2 a5.4 5.4 0 0 0 0 7.6 M15.8 8.2 a5.4 5.4 0 0 1 0 7.6 M5.4 5.4 a9.3 9.3 0 0 0 0 13.2 M18.6 5.4 a9.3 9.3 0 0 1 0 13.2" },
        "spark": { s: true, d: "M12 3 L13.8 9.2 L20 11 L13.8 12.8 L12 19 L10.2 12.8 L4 11 L10.2 9.2 Z" },
        "edit": { s: true, d: "M4 20 L5 15.5 L15.5 5 L19 8.5 L8.5 19 Z M13.5 7 L17 10.5" },
        "lyrics": { s: true, d: "M4 7 H14 M4 12 H12 M4 17 H9 M17.5 8 V17 M17.5 8 L21 7 M13.5 17 a2 2 0 1 0 4 0 a2 2 0 1 0 -4 0" },
        "moon": { s: true, d: "M19.5 14.2 A8 8 0 1 1 9.8 4.5 A6.3 6.3 0 0 0 19.5 14.2 Z" },
        "star": { s: true, d: "M12 3.5 L14.6 9 L20.5 9.8 L16.2 13.9 L17.3 19.8 L12 17 L6.7 19.8 L7.8 13.9 L3.5 9.8 L9.4 9 Z" },
        "starFilled": { d: "M12 3.5 L14.6 9 L20.5 9.8 L16.2 13.9 L17.3 19.8 L12 17 L6.7 19.8 L7.8 13.9 L3.5 9.8 L9.4 9 Z" },
        "playlistAdd": { s: true, d: "M4 7 H14 M4 12 H14 M4 17 H10 M17 14 V20 M14 17 H20" },
        "tag": { s: true, d: "M4 4 H11 L20 13 L13 20 L4 11 Z M7.5 7.5 H7.6" },
        "check": { s: true, d: "M5 12.5 L10 17.5 L19 7" }
    })
    readonly property var def: table[name] || { d: "" }

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: root.size / 24
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: root.def.s ? root.color : "transparent"
            strokeWidth: 2
            fillColor: root.def.s ? "transparent" : root.color
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.def.d }
        }
    }
}
