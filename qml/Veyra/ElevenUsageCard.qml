// ElevenLabs usage on the voice page (CharacterVoices.elevenUsage): the
// credits left this billing period over a meter that turns amber, then red, as
// the quota runs out, and what Veyra used of them in small tiles.
import QtQuick
import QtQuick.Layouts

Rectangle {
    id: card
    objectName: "live-translation-eleven-usage"
    property var usage: ({})
    signal refreshRequested()

    readonly property bool known: usage.known === true
    readonly property bool busy: usage.busy === true
    readonly property string error: usage.error || ""
    readonly property real fraction: usage.fraction !== undefined ? usage.fraction : -1
    readonly property bool low: fraction >= 0.8
    readonly property color level: fraction >= 0.95 ? Theme.err : Theme.warn
    // "growing_business" -> "Growing Business"
    readonly property string tier: String(usage.tier || "").split("_").filter(w => w.length)
        .map(w => w.charAt(0).toUpperCase() + w.slice(1)).join(" ")
    // The big number rolls to its new value.
    property real shownLeft: known ? usage.left : 0
    Behavior on shownLeft { NumberAnimation { duration: Theme.d(Theme.durSlow); easing.type: Easing.OutCubic } }

    function count(n) { return Number(Math.max(0, Math.round(n))).toLocaleString(Qt.locale(), "f", 0) }

    Layout.fillWidth: true
    Layout.topMargin: 6
    Layout.bottomMargin: 4
    implicitHeight: column.implicitHeight + 28
    radius: Theme.rCtl + 2
    color: Theme.card
    border.width: 1
    border.color: Theme.stroke

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 14
        spacing: 10

        // Header: what this is, the plan, refresh.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            VEyebrow {
                text: qsTr("ElevenLabs 用量")
                font.weight: Font.DemiBold; font.variableAxes: Theme.axesDemiBold
            }
            VTag {
                visible: card.tier.length > 0
                text: card.tier
                kind: "acc"
            }
            Item { Layout.fillWidth: true }
            VSpinner { visible: card.busy; size: 12 }
            VButton {
                ghost: true; icon: true; iconName: "refresh"
                tip: qsTr("刷新用量")
                enabled: !card.busy
                implicitWidth: 26; implicitHeight: 26
                onClicked: card.refreshRequested()
            }
        }

        // Credits left, and how much of the quota is used.
        RowLayout {
            visible: card.known
            Layout.fillWidth: true
            spacing: 8
            Text {
                objectName: "live-translation-eleven-left"
                Layout.alignment: Qt.AlignBaseline
                text: card.count(card.shownLeft)
                color: card.fraction >= 0.95 ? Theme.err : Theme.t1
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsH1
                font.weight: Font.DemiBold; font.variableAxes: Theme.axesDemiBold
                font.features: { "tnum": 1 }
            }
            Text {
                Layout.alignment: Qt.AlignBaseline
                text: qsTr("剩余额度")
                color: Theme.t2
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsBody
            }
            Item { Layout.fillWidth: true }
            Text {
                Layout.alignment: Qt.AlignBaseline
                text: card.known ? qsTr("已用 %1 / %2").arg(card.count(card.usage.used)).arg(card.count(card.usage.limit)) : ""
                color: Theme.t3
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsSmall
                font.features: { "tnum": 1 }
            }
        }

        // The meter: accent while there is room, amber past 80 %, red past 95 %.
        Item {
            visible: card.known && card.fraction >= 0
            Layout.fillWidth: true
            implicitHeight: 6
            Rectangle {
                anchors.fill: parent
                radius: 3
                color: Theme.tint(0.08)
            }
            Item {
                id: fillArea
                height: parent.height
                width: card.fraction > 0 ? Math.max(height, parent.width * card.fraction) : 0
                Behavior on width { NumberAnimation { duration: Theme.d(Theme.durSlow); easing.type: Easing.OutCubic } }
                VAccentFill {
                    anchors.fill: parent
                    radius: 3
                    visible: !card.low
                    span: fillArea.parent.width
                }
                Rectangle {
                    anchors.fill: parent
                    radius: 3
                    visible: card.low
                    color: card.level
                    Behavior on color { ColorAnimation { duration: Theme.d(Theme.durNormal) } }
                }
            }
        }

        Text {
            visible: card.known && String(card.usage.reset || "").length > 0
            text: qsTr("%1 重置额度").arg(card.usage.reset || "")
            color: Theme.t3
            font.family: Theme.fontUi
            font.pixelSize: Theme.fsSmall
        }

        // Not read yet, or could not be read.
        RowLayout {
            visible: !card.known || card.error.length > 0
            Layout.fillWidth: true
            spacing: 8
            Rectangle {
                visible: card.error.length > 0
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: 4
                implicitWidth: 8; implicitHeight: 8; radius: 4
                color: card.known ? Theme.warn : Theme.err
            }
            Text {
                Layout.fillWidth: true
                text: card.error.length > 0 ? card.error : qsTr("正在读取 ElevenLabs 用量…")
                color: Theme.t2
                font.family: Theme.fontUi
                font.pixelSize: Theme.fsSmall
                wrapMode: Text.Wrap
            }
        }

        // What Veyra used: since it started, what it read, the next invoice.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: [
                    { key: "session", label: qsTr("本次启动以来"), unit: qsTr("额度"),
                      value: card.known && card.usage.session >= 0 ? card.count(card.usage.session) : "" },
                    { key: "sent", label: qsTr("已朗读字符"), unit: "",
                      value: card.count(card.usage.sent || 0) },
                    { key: "invoice", label: qsTr("下期账单"), unit: "",
                      value: card.known ? String(card.usage.invoice || "") : "" }
                ].filter(t => t.value.length > 0)
                delegate: Rectangle {
                    required property var modelData
                    objectName: "live-translation-eleven-" + modelData.key
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    implicitHeight: tile.implicitHeight + 18
                    radius: Theme.rCtl
                    color: Theme.tint(0.035)
                    border.width: 1
                    border.color: Theme.stroke
                    ColumnLayout {
                        id: tile
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 3
                        VEyebrow {
                            Layout.fillWidth: true
                            text: modelData.label
                            elide: Text.ElideRight
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Text {
                                Layout.alignment: Qt.AlignBaseline
                                Layout.minimumWidth: 0
                                Layout.fillWidth: modelData.unit.length === 0
                                text: modelData.value
                                color: Theme.t1
                                elide: Text.ElideRight
                                font.family: Theme.fontUi
                                font.pixelSize: Theme.fsH3
                                font.weight: Font.DemiBold; font.variableAxes: Theme.axesDemiBold
                                font.features: { "tnum": 1 }
                            }
                            Text {
                                visible: modelData.unit.length > 0
                                Layout.alignment: Qt.AlignBaseline
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: modelData.unit
                                color: Theme.t3
                                elide: Text.ElideRight
                                font.family: Theme.fontUi
                                font.pixelSize: Theme.fsSmall
                            }
                        }
                    }
                }
            }
        }
    }
}
