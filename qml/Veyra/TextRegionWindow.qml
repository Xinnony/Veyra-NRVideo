// The on-screen text area, drawn over the live picture: a see-through frame the
// user drags and resizes where the game's subtitles are.
//
// The native video window draws above everything in the main window, so this
// is its own transparent top-level window over the picture (as FullscreenBar),
// owned by the main window and shown only while editing.
import QtQuick
import QtQuick.Layouts
import QtQuick.Window

Window {
    id: win
    objectName: "textRegionWindow"
    required property Window owner
    property rect hostRect            // the video host, in owner coordinates
    property bool editing: false
    property rect draft: Qt.rect(0.08, 0.70, 0.84, 0.27)
    property rect original: draft
    signal finished()

    readonly property var translation: veyra.liveTranslation || null
    readonly property real aspect: veyra.previewAspect > 0.2 ? veyra.previewAspect
        : (veyra.sourceWidth > 0 && veyra.sourceHeight > 0 ? veyra.sourceWidth / veyra.sourceHeight
        : (hostRect.height > 0 ? hostRect.width / hostRect.height : 16 / 9))
    // The picture inside the host, fitted with its aspect (as the native window draws it).
    readonly property real picW: Math.max(1, Math.min(hostRect.width, hostRect.height * aspect))
    readonly property real picH: Math.max(1, picW / aspect)

    function begin() {
        const r = translation ? translation.screenRect : draft
        original = Qt.rect(r.x, r.y, r.width, r.height)
        draft = original
        editing = true
        win.requestActivate()
    }
    function bounded(x, y, w, h) {
        w = Math.max(0.05, Math.min(1, w))
        h = Math.max(0.05, Math.min(1, h))
        x = Math.max(0, Math.min(1 - w, x))
        y = Math.max(0, Math.min(1 - h, y))
        return Qt.rect(x, y, w, h)
    }
    function apply() {
        if (translation) {
            translation.customRegion = draft
            translation.screenRegion = 4
        }
        editing = false
        finished()
    }
    function cancel() {
        editing = false
        finished()
    }

    transientParent: owner
    flags: Qt.Tool | Qt.FramelessWindowHint
    color: "transparent"
    visible: editing && hostRect.width > 8 && hostRect.height > 8
    x: owner.x + Math.round(hostRect.x + (hostRect.width - picW) / 2)
    y: owner.y + Math.round(hostRect.y + (hostRect.height - picH) / 2)
    width: Math.round(picW)
    height: Math.round(picH)

    // The frame in window pixels.
    readonly property real fx: draft.x * width
    readonly property real fy: draft.y * height
    readonly property real fw: draft.width * width
    readonly property real fh: draft.height * height

    Item {
        anchors.fill: parent
        // Outside the area: dimmed, the picture still visible under it.
        Rectangle { x: 0; y: 0; width: parent.width; height: win.fy; color: "#000000"; opacity: 0.45 }
        Rectangle { x: 0; y: win.fy + win.fh; width: parent.width; height: parent.height - y; color: "#000000"; opacity: 0.45 }
        Rectangle { x: 0; y: win.fy; width: win.fx; height: win.fh; color: "#000000"; opacity: 0.45 }
        Rectangle { x: win.fx + win.fw; y: win.fy; width: parent.width - x; height: win.fh; color: "#000000"; opacity: 0.45 }

        Rectangle {
            id: frame
            objectName: "text-region-frame"
            x: win.fx; y: win.fy; width: win.fw; height: win.fh
            color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.16)
            border.width: 2
            border.color: Theme.accent

            // Moving: drag inside the frame.
            MouseArea {
                objectName: "text-region-move"
                anchors.fill: parent
                anchors.margins: 10
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.SizeAllCursor
                property point start
                property rect from
                onPressed: mouse => {
                    start = mapToItem(null, mouse.x, mouse.y)
                    from = win.draft
                }
                onPositionChanged: mouse => {
                    if (!pressed) return
                    const p = mapToItem(null, mouse.x, mouse.y)
                    win.draft = win.bounded(from.x + (p.x - start.x) / win.width, from.y + (p.y - start.y) / win.height,
                                            from.width, from.height)
                }
            }

            // Resizing: the corners and the middle of each side.
            Repeater {
                model: [
                    {h: -1, v: -1}, {h: 0, v: -1}, {h: 1, v: -1},
                    {h: -1, v: 0},                 {h: 1, v: 0},
                    {h: -1, v: 1},  {h: 0, v: 1},  {h: 1, v: 1}
                ]
                delegate: Rectangle {
                    required property var modelData
                    width: 14; height: 14; radius: 3
                    x: (modelData.h + 1) / 2 * frame.width - width / 2
                    y: (modelData.v + 1) / 2 * frame.height - height / 2
                    color: "#ffffff"
                    border.width: 2
                    border.color: Theme.accent
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -6
                        cursorShape: parent.modelData.h === 0 ? Qt.SizeVerCursor
                            : parent.modelData.v === 0 ? Qt.SizeHorCursor
                            : parent.modelData.h === parent.modelData.v ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
                        property point start
                        property rect from
                        onPressed: mouse => {
                            start = mapToItem(null, mouse.x, mouse.y)
                            from = win.draft
                        }
                        onPositionChanged: mouse => {
                            if (!pressed) return
                            const p = mapToItem(null, mouse.x, mouse.y)
                            const dx = (p.x - start.x) / win.width, dy = (p.y - start.y) / win.height
                            const h = parent.modelData.h, v = parent.modelData.v
                            let left = from.x, top = from.y, right = from.x + from.width, bottom = from.y + from.height
                            if (h < 0) left = Math.max(0, Math.min(right - 0.05, left + dx))
                            if (h > 0) right = Math.min(1, Math.max(left + 0.05, right + dx))
                            if (v < 0) top = Math.max(0, Math.min(bottom - 0.05, top + dy))
                            if (v > 0) bottom = Math.min(1, Math.max(top + 0.05, bottom + dy))
                            win.draft = Qt.rect(left, top, right - left, bottom - top)
                        }
                    }
                }
            }
        }

        // The actions sit away from the frame: above it when it is low, below otherwise.
        Rectangle {
            id: bar
            anchors.horizontalCenter: parent.horizontalCenter
            y: win.fy + win.fh / 2 > win.height / 2 ? 16 : win.height - height - 16
            width: Math.min(parent.width - 24, actions.implicitWidth + 24)
            height: actions.implicitHeight + 16
            radius: 10
            color: Theme.card
            border.color: Theme.stroke
            ColumnLayout {
                id: actions
                anchors.centerIn: parent
                width: parent.width - 24
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    text: qsTr("拖动框或它的边角，框住游戏字幕所在的位置 · %1% × %2%")
                        .arg(Math.round(win.draft.width * 100)).arg(Math.round(win.draft.height * 100))
                    color: Theme.t1
                    font.family: Theme.fontUi
                    font.pixelSize: Theme.fsSmall
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
                Text {
                    Layout.fillWidth: true
                    readonly property string reading: win.translation && win.translation.enabled
                        && win.translation.screenReading ? win.translation.screenReading : ""
                    visible: reading.length > 0
                    text: qsTr("画面上读到：%1").arg(reading)
                    color: Theme.t2
                    font.family: Theme.fontUi
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignHCenter
                }
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 8
                    VButton {
                        text: qsTr("重置")
                        onClicked: win.draft = Qt.rect(0.08, 0.70, 0.84, 0.27)
                    }
                    VButton { text: qsTr("取消"); onClicked: win.cancel() }
                    VButton {
                        objectName: "text-region-apply"
                        text: qsTr("应用区域")
                        primary: true
                        onClicked: win.apply()
                    }
                }
            }
        }
    }
    Shortcut {
        sequence: "Escape"
        enabled: win.editing
        onActivated: win.cancel()
    }
    Shortcut {
        sequences: ["Return", "Enter"]
        enabled: win.editing
        onActivated: win.apply()
    }
}
