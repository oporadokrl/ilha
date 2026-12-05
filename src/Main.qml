import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The island. The window is a clear overlay larger than the island, so the
// island can grow inside it; only the island itself takes the pointer.
ApplicationWindow {
    id: win
    width: 600
    height: 460
    // main.cpp shows it, once it has been made a layer surface.
    visible: false
    title: "Ilha"
    color: "transparent"

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    // Open because the pointer is over it, or because it was asked to stay
    // open (a click, Space, a second launch), until Escape or a click elsewhere.
    property bool pinned: false
    readonly property bool expanded: pinned || hover.hovered || lingering.running
    property int selected: 0

    readonly property var items: backend.items
    readonly property var featured: backend.featured
    readonly property var others: items.filter(item => item.id !== featured.id)

    function expand() { pinned = true }
    function collapse() { pinned = false; lingering.stop() }
    function select(step) {
        pinned = true
        if (items.length > 0)
            selected = (selected + step + items.length) % items.length
    }
    function activateSelected() {
        if (expanded && selected < items.length)
            backend.activate(items[selected].id)
        else if (featured.id !== undefined)
            backend.activate(featured.id)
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

    onItemsChanged: selected = Math.min(selected, Math.max(0, items.length - 1))
    onActiveChanged: if (!active) collapse()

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
    Shortcut { sequence: "Down"; onActivated: win.select(1) }
    Shortcut { sequence: "Up"; onActivated: win.select(-1) }
    Shortcut { sequences: ["Return", "Enter"]; onActivated: win.activateSelected() }
    Shortcut { sequence: "Escape"; onActivated: win.collapse() }
    Shortcut { sequence: "O"; onActivated: backend.openPluginDirectory() }
    Shortcut { sequence: "R"; onActivated: backend.reload() }

    // Leaving the island doesn't close it at once, so a pointer that slips
    // off the edge for a moment doesn't make it jump.
    Timer { id: lingering; interval: 400 }
    Connections {
        target: hover
        function onHoveredChanged() { if (!hover.hovered) lingering.restart() }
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

            readonly property real compactWidth: Math.min(win.width, Math.max(150, compact.implicitWidth + 32))
            readonly property real targetWidth: win.expanded ? Math.max(420, compactWidth) : compactWidth
            readonly property real targetHeight: win.expanded
                ? Math.min(win.height, 24 + (win.items.length > 0 ? win.items.length * 60 - 2 : empty.implicitHeight + 8))
                : 38

            width: targetWidth
            height: targetHeight
            // A capsule while small; open, its corners follow the windows'.
            radius: win.expanded ? theme.radius : height / 2
            color: theme.background
            border.width: 1
            border.color: win.featured.urgent || (win.featured.error || "") !== ""
                ? theme.colors.red : theme.colors.selection
            clip: true

            Behavior on width { NumberAnimation { duration: 320; easing.type: Easing.OutBack; easing.overshoot: 0.9 } }
            Behavior on height { NumberAnimation { duration: 320; easing.type: Easing.OutBack; easing.overshoot: 0.9 } }
            Behavior on radius { NumberAnimation { duration: 220 } }

            HoverHandler { id: hover }
            TapHandler {
                enabled: !win.expanded || win.items.length === 0
                onTapped: win.pinned ? win.collapse() : win.expand()
            }

            // Small: the status that matters most, and a dot for each of the rest.
            RowLayout {
                id: compact
                objectName: "compact"
                anchors.centerIn: parent
                spacing: 10
                opacity: win.expanded ? 0 : 1
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 150 } }

                Label {
                    visible: text !== ""
                    text: win.featured.id !== undefined ? win.glyph(win.featured) : ""
                    color: win.featured.id !== undefined ? win.tint(win.featured) : theme.accent
                    font.pixelSize: 15
                }
                Label {
                    objectName: "headline"
                    Layout.maximumWidth: 360
                    elide: Text.ElideRight
                    text: win.featured.id !== undefined ? win.headline(win.featured) : qsTr("No plugins yet")
                    color: win.featured.id !== undefined ? theme.foreground : theme.colors.muted
                    font.pixelSize: 14
                    font.bold: win.featured.id !== undefined
                }
                Repeater {
                    model: win.others.slice(0, 4)
                    delegate: Label {
                        required property var modelData
                        text: win.glyph(modelData) || "•"
                        color: win.tint(modelData)
                        opacity: 0.75
                        font.pixelSize: 12
                    }
                }
            }

            // Its progress, along the bottom of the capsule.
            Rectangle {
                visible: !win.expanded && (win.featured.progress ?? -1) >= 0
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 4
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

            // Open: every plugin with something to say.
            ListView {
                id: list
                objectName: "list"
                anchors.fill: parent
                anchors.margins: 12
                opacity: win.expanded ? 1 : 0
                visible: opacity > 0 && win.items.length > 0
                Behavior on opacity { NumberAnimation { duration: 200 } }
                interactive: contentHeight > height
                clip: true
                spacing: 2
                model: win.items
                currentIndex: win.selected

                delegate: Rectangle {
                    id: row
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 58
                    radius: Math.min(4, theme.radius)
                    color: index === win.selected ? theme.colors.selection : "transparent"

                    HoverHandler { onHoveredChanged: if (hovered) win.selected = row.index }
                    TapHandler {
                        onTapped: {
                            win.selected = row.index
                            backend.activate(row.modelData.id)
                        }
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 12

                        Label {
                            Layout.preferredWidth: 22
                            horizontalAlignment: Text.AlignHCenter
                            text: win.glyph(row.modelData) || "•"
                            color: win.tint(row.modelData)
                            font.pixelSize: 17
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: win.headline(row.modelData)
                                font.pixelSize: 14
                                font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                // What it adds, or else which plugin this is.
                                text: row.modelData.error !== "" ? row.modelData.errorDetail
                                    : (row.modelData.detail || row.modelData.name)
                                color: theme.foreground
                                opacity: 0.6
                                font.pixelSize: 12
                            }
                        }
                    }

                    Rectangle {
                        visible: row.modelData.progress >= 0
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 5
                        // Under the text, which mirrors; an explicit x doesn't.
                        x: win.rightToLeft ? 10 : 44
                        width: parent.width - 54
                        height: 2
                        radius: 1
                        color: theme.colors.selection
                        Rectangle {
                            // A bar fills from the start of the line, also right to left.
                            x: win.rightToLeft ? parent.width - width : 0
                            width: parent.width * Math.max(0, row.modelData.progress)
                            height: parent.height
                            radius: 1
                            color: win.tint(row.modelData)
                        }
                    }
                }
            }

            // Open with nothing to show: where plugins go.
            ColumnLayout {
                id: empty
                objectName: "empty"
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 16
                spacing: 4
                opacity: win.expanded && win.items.length === 0 ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 200 } }

                Label {
                    text: qsTr("No plugins yet")
                    font.bold: true
                    font.pixelSize: 14
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("Add an executable to %1. Press O to open the folder.").arg(backend.pluginDirectory)
                    color: theme.foreground
                    opacity: 0.6
                    font.pixelSize: 12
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
                    { keys: "↑ ↓", action: qsTr("Choose a plugin") },
                    { keys: "Enter", action: qsTr("Click the chosen plugin") },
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
                        Layout.preferredWidth: 56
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
