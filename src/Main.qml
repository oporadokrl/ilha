import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The island. The window is a clear overlay larger than the island, so the
// island can grow inside it; only the island itself takes the pointer. Small,
// it sits over the middle of the bar; open, it lists the notifications and
// every plugin with something to say.
ApplicationWindow {
    id: win
    width: 620
    height: 600
    // main.cpp shows it, once it has been made a layer surface.
    visible: false
    title: "Ilha"
    color: "transparent"

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    // Open because the pointer rested on it, because a notification arrived,
    // or because it was asked to stay open (a click, Space, a second launch)
    // until Escape or a click elsewhere.
    property bool pinned: false
    property bool hoverOpen: false
    readonly property bool expanded: pinned || hoverOpen || lingering.running || banner !== null
    property int selected: 0

    readonly property var items: backend.items
    readonly property var featured: backend.featured
    readonly property var notes: notifications.list
    readonly property var banner: {
        const id = notifications.banner
        if (!id)
            return null
        return notes.find(note => note.id === id) || null
    }
    // Everything the open island lists, notifications first; a banner alone.
    readonly property var tileItems: items.filter(item => !item.switch)
    readonly property var switches: items.filter(item => item.switch)
    readonly property var rows: banner !== null
        ? [{ kind: "note", data: banner }]
        : notes.map(note => ({ kind: "note", data: note }))
            .concat(tileItems.map(item => ({ kind: "plugin", data: item })))
            .concat(switches.map(item => ({ kind: "plugin", data: item })))
    // In the small island: the clock (and anything else that asks) as text,
    // the rest as icons.
    readonly property var always: items.filter(item => item.always && item.id !== featured.id)
    // A switch shows in the small island only while it is on.
    readonly property var others: items.filter(item => !item.always && item.id !== featured.id
                                                     && (!item.switch || item.on))

    function expand() { pinned = true }
    // The notifications key: a second press closes what the first opened.
    function toggle() { if (pinned) collapse(); else expand() }
    function collapse() {
        pinned = false
        hoverOpen = false
        lingering.stop()
        if (banner !== null)
            notifications.endBanner()
    }
    function select(step) {
        pinned = true
        if (rows.length > 0)
            selected = (selected + step + rows.length) % rows.length
    }
    // Up and down: one notification at a time, or a row of four tiles.
    function step(direction) {
        const first = notes.length, end = notes.length + tileItems.length
        const inTiles = selected >= first && selected < end && banner === null
        const next = selected + direction * 4
        if (inTiles && next >= first && next < end)
            return direction * 4
        return direction
    }
    function activate(row) {
        if (!row)
            return
        if (row.kind === "note")
            notifications.activate(row.data.id)
        else
            backend.activate(row.data.id)
    }
    function activateSelected() {
        if (expanded && selected < rows.length)
            activate(rows[selected])
        else if (featured.id !== undefined)
            backend.activate(featured.id)
    }
    function dismissSelected() {
        const row = rows[selected]
        if (row && row.kind === "note")
            notifications.dismiss(row.data.id)
    }

    // A named theme color ("red"), a color of its own ("#ff8800"), or the accent.
    function tint(item) {
        if (item.error !== "" || item.urgent)
            return theme.colors.red
        if (item.color.startsWith("#"))
            return item.color
        return theme.colors[item.color] || theme.accent
    }
    function headline(item) {
        if (item.error === "start")
            return qsTr("%1 couldn't start").arg(item.name)
        if (item.error !== "")
            return qsTr("%1 stopped").arg(item.name)
        return item.text
    }
    function glyph(item) {
        return item.error !== "" ? "" : item.icon
    }

    onRowsChanged: selected = Math.min(selected, Math.max(0, rows.length - 1))
    // A click elsewhere unpins it. A banner keeps its own time: the keyboard
    // moving away isn't the user dismissing it.
    onActiveChanged: if (!active) pinned = false
    // The keyboard only while it was opened on purpose.
    onPinnedChanged: surface.setKeyboard(win, pinned)

    // Only the island takes the pointer. While it grows the region is already
    // its final size, so the pointer never falls through the growing edge.
    readonly property rect inputRect: help.visible
        ? Qt.rect(0, 0, width, height)
        : Qt.rect(island.x, island.y, Math.max(island.width, island.targetWidth),
                  Math.max(island.height, island.targetHeight))
    onInputRectChanged: surface.setInputRegion(win, inputRect)

    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; onActivated: win.pinned ? win.collapse() : win.expand() }
    Shortcut { sequence: "Down"; onActivated: win.select(win.step(1)) }
    Shortcut { sequence: "Up"; onActivated: win.select(win.step(-1)) }
    Shortcut { sequence: "Right"; onActivated: win.select(win.rightToLeft ? -1 : 1) }
    Shortcut { sequence: "Left"; onActivated: win.select(win.rightToLeft ? 1 : -1) }
    Shortcut { sequences: ["Return", "Enter"]; onActivated: win.activateSelected() }
    Shortcut { sequences: ["Delete", "Backspace"]; onActivated: win.dismissSelected() }
    Shortcut { sequence: "C"; onActivated: notifications.dismissAll() }
    Shortcut { sequence: "D"; onActivated: notifications.doNotDisturb = !notifications.doNotDisturb }
    Shortcut { sequence: "Escape"; onActivated: win.collapse() }
    Shortcut { sequence: "O"; onActivated: backend.openPluginDirectory() }
    Shortcut { sequence: "R"; onActivated: backend.reload() }

    // The pointer has to rest on the island a moment before it opens, so
    // passing over the bar doesn't; and leaving it doesn't close it at once,
    // so a pointer that slips off the edge doesn't make it jump.
    Timer { id: resting; interval: 250; onTriggered: win.hoverOpen = true }
    Timer { id: lingering; interval: 400 }
    Connections {
        target: hover
        function onHoveredChanged() {
            if (hover.hovered) {
                resting.restart()
            } else {
                resting.stop()
                if (win.hoverOpen)
                    lingering.restart()
                win.hoverOpen = false
            }
        }
    }

    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        Rectangle {
            id: island
            objectName: "island"
            anchors.horizontalCenter: parent.horizontalCenter
            y: 0

            readonly property real compactHeight: 26
            readonly property real compactWidth: Math.min(win.width, Math.max(120, compact.implicitWidth + 28))
            readonly property real targetWidth: win.expanded ? Math.max(440, compactWidth) : compactWidth
            readonly property real targetHeight: win.expanded
                ? Math.min(win.height, content.implicitHeight + 20)
                : compactHeight

            width: targetWidth
            height: targetHeight
            // A capsule while small; open, its corners follow the windows'.
            radius: win.expanded ? theme.radius : height / 2
            color: theme.background
            border.width: 1
            border.color: win.featured.urgent || (win.featured.error || "") !== ""
                || (win.banner !== null && win.banner.critical) ? theme.colors.red : theme.colors.selection
            clip: true

            Behavior on width { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
            Behavior on height { NumberAnimation { duration: 300; easing.type: Easing.OutCubic } }
            Behavior on radius { NumberAnimation { duration: 200 } }

            HoverHandler { id: hover }
            TapHandler {
                enabled: !win.expanded
                onTapped: win.expand()
            }

            // Small: what matters most, the clock, and an icon for the rest.
            RowLayout {
                id: compact
                objectName: "compact"
                anchors.centerIn: parent
                spacing: 9
                opacity: win.expanded ? 0 : 1
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 120 } }

                Label {
                    visible: text !== ""
                    textFormat: Text.PlainText
                    text: win.featured.id !== undefined ? win.glyph(win.featured) : ""
                    color: win.featured.id !== undefined ? win.tint(win.featured) : theme.accent
                    font.pixelSize: 13
                }
                Label {
                    objectName: "headline"
                    Layout.maximumWidth: 300
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: win.featured.id !== undefined ? win.headline(win.featured) : qsTr("No plugins yet")
                    color: win.featured.id !== undefined ? theme.foreground : theme.colors.muted
                    font.pixelSize: 13
                    font.bold: win.featured.id !== undefined
                }
                Repeater {
                    model: win.always
                    delegate: Label {
                        required property var modelData
                        textFormat: Text.PlainText
                        text: modelData.text
                        font.pixelSize: 13
                    }
                }
                Repeater {
                    model: win.others.slice(0, 6)
                    delegate: Label {
                        required property var modelData
                        textFormat: Text.PlainText
                        text: win.glyph(modelData) || "•"
                        color: win.tint(modelData)
                        opacity: 0.8
                        font.pixelSize: 12
                    }
                }
                Label {
                    objectName: "noteCount"
                    visible: win.notes.length > 0
                    textFormat: Text.PlainText
                    text: " " + win.notes.length.toLocaleString(Qt.locale(), 'f', 0)
                    color: theme.accent
                    font.pixelSize: 12
                }
                Label {
                    visible: notifications.doNotDisturb
                    textFormat: Text.PlainText
                    text: ""
                    color: theme.colors.muted
                    font.pixelSize: 12
                }
            }

            // Its progress, along the bottom of the capsule.
            Rectangle {
                visible: !win.expanded && (win.featured.progress ?? -1) >= 0
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 2
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - parent.height
                height: 2
                radius: 1
                color: theme.colors.selection
                Rectangle {
                    width: parent.width * Math.max(0, win.featured.progress ?? 0)
                    height: parent.height
                    radius: 1
                    color: win.featured.id !== undefined ? win.tint(win.featured) : theme.accent
                }
            }

            // Open: the notifications, then every plugin with something to say.
            Flickable {
                id: list
                objectName: "list"
                anchors.fill: parent
                anchors.margins: 10
                opacity: win.expanded ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 180 } }
                contentHeight: content.implicitHeight
                interactive: contentHeight > height
                clip: true

                ColumnLayout {
                    id: content
                    width: list.width
                    spacing: 2

                    // The notifications, as cards: they are there to be read.
                    Repeater {
                        model: win.rows.filter(row => row.kind === "note")
                        delegate: Loader {
                            id: row
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            sourceComponent: noteRow
                            Binding { target: row.item; property: "data_"; value: row.modelData.data; when: row.item !== null }
                            Binding { target: row.item; property: "index_"; value: row.index; when: row.item !== null }
                        }
                    }

                    // The plugins, as tiles: an icon, a short value, a meter.
                    GridLayout {
                        id: tiles
                        objectName: "tiles"
                        visible: win.banner === null && win.tileItems.length > 0
                        Layout.fillWidth: true
                        Layout.topMargin: win.notes.length > 0 ? 6 : 0
                        columns: 4
                        rowSpacing: 6
                        columnSpacing: 6

                        Repeater {
                            model: win.banner === null ? win.tileItems : []
                            delegate: Rectangle {
                                id: tile
                                required property var modelData
                                required property int index
                                readonly property int rowIndex: win.notes.length + index
                                readonly property bool chosen: rowIndex === win.selected
                                objectName: "tile"
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.preferredHeight: 84
                                radius: Math.min(6, theme.radius)
                                color: chosen ? theme.colors.selection : Qt.alpha(theme.colors.selection, 0.35)
                                border.width: modelData.urgent || modelData.error !== "" ? 1 : 0
                                border.color: win.tint(modelData)

                                HoverHandler { onHoveredChanged: if (hovered) win.selected = tile.rowIndex }
                                TapHandler {
                                    onTapped: {
                                        win.selected = tile.rowIndex
                                        backend.activate(tile.modelData.id)
                                    }
                                }

                                ColumnLayout {
                                    anchors.fill: parent
                                    anchors.margins: 6
                                    anchors.bottomMargin: 9
                                    spacing: 2
                                    Label {
                                        Layout.alignment: Qt.AlignHCenter
                                        textFormat: Text.PlainText
                                        text: win.glyph(tile.modelData) || "•"
                                        color: win.tint(tile.modelData)
                                        font.pixelSize: 22
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        maximumLineCount: 2
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                        text: win.headline(tile.modelData)
                                        font.pixelSize: 12
                                        font.bold: true
                                    }
                                }

                                // Its meter, along the bottom of the tile.
                                Rectangle {
                                    visible: (tile.modelData.progress ?? -1) >= 0
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 5
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    width: parent.width - 16
                                    height: 2
                                    radius: 1
                                    color: Qt.alpha(theme.foreground, 0.15)
                                    Rectangle {
                                        x: win.rightToLeft ? parent.width - width : 0
                                        width: parent.width * Math.max(0, Math.min(1, tile.modelData.progress ?? 0))
                                        height: parent.height
                                        radius: 1
                                        color: win.tint(tile.modelData)
                                    }
                                }
                            }
                        }
                    }

                    // The switches: small round buttons, lit while on.
                    Flow {
                        objectName: "switches"
                        visible: win.banner === null && win.switches.length > 0
                        Layout.fillWidth: true
                        Layout.topMargin: 2
                        spacing: 6

                        Repeater {
                            model: win.banner === null ? win.switches : []
                            delegate: Rectangle {
                                id: toggle
                                required property var modelData
                                required property int index
                                readonly property int rowIndex: win.notes.length + win.tileItems.length + index
                                readonly property bool chosen: rowIndex === win.selected
                                objectName: "switch"
                                width: 34
                                height: 34
                                radius: 17
                                color: modelData.on ? win.tint(modelData)
                                     : chosen ? theme.colors.selection : Qt.alpha(theme.colors.selection, 0.35)
                                border.width: chosen ? 2 : 0
                                border.color: theme.foreground

                                HoverHandler { onHoveredChanged: if (hovered) win.selected = toggle.rowIndex }
                                TapHandler {
                                    onTapped: {
                                        win.selected = toggle.rowIndex
                                        backend.activate(toggle.modelData.id)
                                    }
                                }
                                Label {
                                    anchors.centerIn: parent
                                    textFormat: Text.PlainText
                                    text: win.glyph(toggle.modelData) || "•"
                                    color: toggle.modelData.on ? theme.accentForeground : theme.foreground
                                    opacity: toggle.modelData.on ? 1 : 0.7
                                    font.pixelSize: 15
                                }
                            }
                        }
                    }

                    // What the chosen tile says in full.
                    Label {
                        objectName: "tileDetail"
                        readonly property var chosen: {
                            const row = win.rows[win.selected]
                            return row && row.kind === "plugin" ? row.data : null
                        }
                        visible: tiles.visible || win.switches.length > 0 && win.banner === null
                        Layout.fillWidth: true
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        Layout.topMargin: 2
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: chosen === null ? " "
                            : win.headline(chosen) + "  ·  " + (chosen.error !== "" ? chosen.errorDetail : (chosen.detail || chosen.name))
                        color: theme.foreground
                        opacity: chosen === null ? 0 : 0.7
                        font.pixelSize: 12
                    }

                    // Nothing at all: where plugins go.
                    ColumnLayout {
                        objectName: "empty"
                        visible: win.rows.length === 0
                        Layout.fillWidth: true
                        Layout.margins: 6
                        spacing: 4
                        Label {
                            text: qsTr("No plugins yet")
                            font.bold: true
                            font.pixelSize: 14
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: qsTr("Add an executable to %1. Press O to open the folder.").arg(backend.pluginDirectory)
                            color: theme.foreground
                            opacity: 0.6
                            font.pixelSize: 12
                        }
                    }

                    // Do Not Disturb, and clearing the notifications.
                    RowLayout {
                        objectName: "footer"
                        visible: win.banner === null
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        spacing: 8

                        Button {
                            objectName: "dndButton"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            text: (notifications.doNotDisturb ? "  " : "  ") + qsTr("Do Not Disturb")
                            font.pixelSize: 12
                            font.capitalization: Font.MixedCase
                            Material.foreground: notifications.doNotDisturb ? theme.accent : theme.foreground
                            onClicked: notifications.doNotDisturb = !notifications.doNotDisturb
                        }
                        Item { Layout.fillWidth: true }
                        Button {
                            objectName: "clearButton"
                            visible: win.notes.length > 0
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: theme.radius
                            text: qsTr("Clear all")
                            font.pixelSize: 12
                            font.capitalization: Font.MixedCase
                            onClicked: notifications.dismissAll()
                        }
                    }
                }
            }
        }
    }

    // A notification: who sent it, what it says, its buttons.
    Component {
        id: noteRow

        Rectangle {
            id: note
            property var data_: ({})
            property int index_: 0
            objectName: "note"
            implicitHeight: noteLayout.implicitHeight + 16
            radius: Math.min(6, theme.radius)
            color: index_ === win.selected ? theme.colors.selection : "transparent"
            border.width: data_.critical ? 1 : 0
            border.color: theme.colors.red

            HoverHandler { onHoveredChanged: if (hovered) win.selected = note.index_ }
            TapHandler { onTapped: notifications.activate(note.data_.id) }

            RowLayout {
                id: noteLayout
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 8
                spacing: 12

                Item {
                    Layout.alignment: Qt.AlignTop
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                    Image {
                        id: picture
                        anchors.fill: parent
                        visible: status === Image.Ready
                        source: note.data_.icon || ""
                        sourceSize: Qt.size(64, 64)
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                    }
                    Label {
                        anchors.centerIn: parent
                        visible: !picture.visible
                        textFormat: Text.PlainText
                        text: note.data_.glyph || ""
                        color: note.data_.critical ? theme.colors.red : theme.accent
                        font.pixelSize: 20
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: note.data_.appName || ""
                            opacity: 0.6
                            font.pixelSize: 11
                        }
                        Label {
                            textFormat: Text.PlainText
                            text: note.data_.time ? note.data_.time.toLocaleTimeString(Qt.locale(), Locale.ShortFormat) : ""
                            opacity: 0.6
                            font.pixelSize: 11
                        }
                        Label {
                            objectName: "dismiss"
                            textFormat: Text.PlainText
                            text: ""
                            opacity: closeHover.hovered ? 1 : 0.5
                            font.pixelSize: 12
                            HoverHandler { id: closeHover }
                            TapHandler { onTapped: notifications.dismiss(note.data_.id) }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: note.data_.summary || ""
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: note.data_.body || ""
                        opacity: 0.8
                        font.pixelSize: 12
                    }
                    Flow {
                        Layout.fillWidth: true
                        visible: (note.data_.buttons || []).length > 0
                        spacing: 6
                        Repeater {
                            model: note.data_.buttons || []
                            delegate: Button {
                                required property var modelData
                                required property int index
                                flat: true
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: theme.radius
                                font.pixelSize: 12
                                font.capitalization: Font.MixedCase
                                text: modelData
                                onClicked: notifications.press(note.data_.id, index)
                            }
                        }
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        x: (win.width - width) / 2
        y: Math.min(island.y + island.height + 8, win.height - height)
        modal: false
        focus: true
        padding: 20
        background: Rectangle {
            color: theme.background
            border.color: theme.colors.selection
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 6
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Open or close the island") },
                    { keys: "↑ ↓", action: qsTr("Choose a notification or plugin") },
                    { keys: "Enter", action: qsTr("Click the chosen one") },
                    { keys: "Delete", action: qsTr("Dismiss the chosen notification") },
                    { keys: "C", action: qsTr("Clear all notifications") },
                    { keys: "D", action: qsTr("Turn Do Not Disturb on or off") },
                    { keys: "Esc", action: qsTr("Close the island") },
                    { keys: "O", action: qsTr("Open the plugins folder") },
                    { keys: "R", action: qsTr("Restart the plugins") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 20

                    Label {
                        Layout.preferredWidth: 60
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
