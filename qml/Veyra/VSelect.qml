import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Keyboard.js" as K
Rectangle {
    id: sel
    property string value: ""
    property string displayValue: value
    // One line, elided (the whole name in the tooltip), so rows of selects line up.
    property bool singleLine: false
    readonly property bool compactLabel: displayValue !== value || singleLine
    readonly property var selectedOption: options.find(o => o.label === value) || ({})
    readonly property color valueColor: selectedOption.textColor ? selectedOption.textColor
                                       : selectedOption.danger === true ? Theme.err
                                       : selectedOption.gold === true ? Theme.warn : Theme.t1
    property var options: []      // [{ id, label, danger?, gold?, textColor?, tag?, tagKind?, tags? }]
    // .pop h6: the design titles a select's menu with the row label (core.js sel()).
    property string title: ""
    // An icon button on each option, shown on hover ("play": hear it); the menu stays open.
    property string optionAction: ""
    property string optionActionTip: ""
    signal picked(string id)
    signal optionActionTriggered(string id)
    // Rows of filter chips inside the menu (see VMenu.filters); the owner changes options.
    property var menuFilters: []
    signal filterPicked(string filterId, string optionId)
    // A search field at the top of the menu (see VMenu.searchable), for long lists.
    property bool searchable: false

    implicitWidth: 150
    implicitHeight: compactLabel ? 30 : Math.max(30, valueLabel.implicitHeight + 8)
    radius: 9
    // A disabled select reads as such (callers may still set their own opacity).
    opacity: enabled ? 1 : 0.4
    color: hover.hovered ? Theme.tint(0.09) : Theme.tint(0.05)
    border.width: 1
    border.color: Theme.stroke
    HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
    function openMenu() { menu.openAt(sel, "down") }
    TapHandler { gesturePolicy: TapHandler.WithinBounds; longPressThreshold: 0; onTapped: sel.openMenu() }

    // Keyboard and screen readers: Tab reaches it, Space/Enter/Down open the
    // menu (arrows and Enter pick there), Narrator reads row label and value.
    activeFocusOnTab: enabled
    Accessible.role: Accessible.ComboBox
    Accessible.name: menu.title
    Accessible.description: sel.value
    Accessible.onPressAction: sel.openMenu()
    Keys.onShortcutOverride: event => event.accepted = K.isActivateKey(event) || event.key === Qt.Key_Down
    Keys.onPressed: event => {
        if (K.activate(event, () => sel.openMenu())) return
        if (event.key === Qt.Key_Down) { event.accepted = true; sel.openMenu() }
    }
    VFocusRing {}

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 10
        Text {
            id: valueLabel
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: sel.displayValue
            color: sel.valueColor
            font.family: Theme.fontUi
            font.pixelSize: Theme.fsBody
            font.weight: Font.Medium
            wrapMode: sel.compactLabel ? Text.NoWrap : Text.Wrap
            elide: sel.compactLabel ? Text.ElideRight : Text.ElideNone
        }
        VIcon { name: "down"; size: 14; color: Theme.t3 }
    }

    ToolTip.visible: hover.hovered && (sel.compactLabel || valueLabel.truncated)
    ToolTip.delay: 500
    ToolTip.text: sel.value

    VMenu {
        id: menu
        // Default to the enclosing VRow's label, as the design's sel(label, ...) does.
        title: sel.title.length > 0 ? sel.title : K.rowLabel(sel)
        items: sel.options.map(o => ({ label: o.label, checked: o.label === sel.value, disabled: o.disabled === true, danger: o.danger === true, gold: o.gold === true, textColor: o.textColor || "", note: o.note || "",
                                       tag: o.tag || "", tagKind: o.tagKind || "", tags: o.tags || [], busy: o.busy === true,
                                       // An option may override the action ("stop" while it plays) and keep it shown.
                                       action: o.action || sel.optionAction, actionTip: o.actionTip || sel.optionActionTip,
                                       actionActive: o.actionActive === true }))
        onPicked: (i, o) => sel.picked(sel.options[i].id)
        onActionTriggered: (i, o) => sel.optionActionTriggered(sel.options[i].id)
        filters: sel.menuFilters
        onFilterPicked: (f, o) => sel.filterPicked(f, o)
        searchable: sel.searchable
    }
}
