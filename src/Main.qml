pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Shapes
import QtQuick.Effects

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

    Material.theme: (Theme.light && !notch) || pastel ? Material.Light : Material.Dark
    Material.accent: accent
    Material.background: notch ? paint : Theme.shell.surface
    Material.foreground: words

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft

    // Open because the pointer rested on it, because a notification arrived,
    // or because it was asked to stay open (a click, Space, a second launch)
    // until Escape or a click elsewhere.
    property bool pinned: false
    property bool hoverOpen: false
    // A list of choices open (in the settings) reaches past the island's
    // edge: the pointer going down to it isn't the pointer leaving.
    readonly property bool choosing: alertTime.popup.visible || edgePressure.popup.visible || animationTime.popup.visible || voiceAgent.popup.visible || position.popup.visible || screenChoice.popup.visible || notchColor.popup.visible
    readonly property bool expanded: (pinned || hoverOpen || lingering.running || banner !== null || choosing) && !voicing && !questioning
    // Speaking to the favorite agent (F9, `ilha voice toggle`): the island
    // listens, writes it down and says where it went, over anything else.
    readonly property bool voicing: Voice.active
    // An agent put a question to the user (`ilha ask`): the options, over
    // anything else but the voice, to choose by a click.
    readonly property var asking: Backend.asking
    readonly property bool questioning: asking.id !== undefined
    // Pinned open, a question comes over it and goes: the island closes rather
    // than opening again when it is answered.
    onQuestioningChanged: {
        if (questioning) { pinned = false; hoverOpen = false }
        else Surface.setKeyboard(win, pinned || voicing, prompting)
    }
    property int selected: 0
    // The arrows chose last, not the pointer: a chosen notification opens up.
    property bool byKeyboard: false
    // The plugin whose panel is open in place of the tiles, and which month
    // the month panel shows, counted from this one.
    property string panelId: ""
    property int monthOffset: 0
    // The day clicked in the month ("YYYY-MM-DD"), whose own rows show
    // under it in place of the ones ahead; "" for none.
    property string monthDay: ""
    // Writing in a panel's field: the keys are its, not the island's.
    readonly property bool typing: prompting || (activeFocusItem !== null && ["inputField", "notchHex", "askOther"].includes(activeFocusItem.objectName))
    // Writing a prompt to the agent in the island (`ilha voice type`).
    readonly property bool prompting: Voice.state === "typing"
    readonly property var panelItem: panelId === "" || banner !== null
        ? null : (items.find(item => item.id === panelId) || null)

    readonly property var items: Backend.items
    // A plugin that asked for the whole island a moment (the charger going
    // in): big, then small again. Opening the island takes over from it.
    readonly property var splash: Backend.splash
    readonly property bool splashing: splash.id !== undefined && !expanded && !voicing && !questioning
    // Icons only, in the settings: the splash as a big icon in a squarer
    // island, inside a ring that fills when it has a meter.
    readonly property bool iconSplashing: splashing && Settings.iconSplash
    readonly property bool splashMeter: (splash.progress ?? -1) >= 0
    // Hidden, in the settings: the island stays above the top of the screen
    // until something changes (a splash, such as the charger, a switch or the
    // volume; a plugin in front a moment, or urgent) or the pointer comes to
    // the top edge where it sits, which brings it down (peek).
    property bool peek: false
    readonly property bool changing: splashing || voicing || questioning
        || (featured.id !== undefined && (featured.urgent || featured.fresh || (featured.error || "") !== ""))
    readonly property bool tucked: Settings.hidden && !expanded && !changing && !peek
    // Hidden with the edge pressure at Never: the pointer at the top edge
    // doesn't bring it; only a change, a notification or a key binding.
    readonly property bool edgeReveals: Settings.hidden && Settings.edgePressure >= 0
    readonly property var featured: Backend.featured
    readonly property var notes: Notifications.list
    readonly property var banner: {
        const id = Notifications.banner
        if (!id)
            return null
        return notes.find(note => note.id === id) || null
    }
    // Everything the open island lists, notifications first; a banner alone.
    readonly property var tileItems: items.filter(item => !item.switch && !(item.controls || []).length)
    // A plugin with buttons of its own, a player's: a wide card at the foot.
    readonly property var players: items.filter(item => !item.switch && (item.controls || []).length > 0)
    readonly property var switches: items.filter(item => item.switch)
    // The notifications' rows: two or more from one app are one line, a
    // group, until it is opened; then the group's line, and each under it.
    // A critical one is always on its own.
    property var openApps: []
    readonly property var noteRows: {
        const groups = [], byApp = {}
        for (const note of notes) {
            const app = note.critical ? "" : (note.appName || "")
            if (app === "") {
                groups.push({ app: "", notes: [note] })
                continue
            }
            if (byApp[app] === undefined) {
                byApp[app] = groups.length
                groups.push({ app: app, notes: [] })
            }
            groups[byApp[app]].notes.push(note)
        }
        const list = []
        for (const group of groups) {
            if (group.notes.length < 2) {
                list.push({ kind: "note", data: group.notes[0], grouped: false })
                continue
            }
            const open = openApps.indexOf(group.app) >= 0
            list.push({ kind: "group", app: group.app, notes: group.notes, open: open, data: group.notes[0] })
            if (open)
                for (const note of group.notes)
                    list.push({ kind: "note", data: note, grouped: true })
        }
        return list
    }
    function toggleApp(app: string): void {
        const open = openApps.slice()
        const at = open.indexOf(app)
        if (at >= 0) open.splice(at, 1)
        else open.push(app)
        openApps = open
    }
    readonly property var rows: banner !== null
        ? [{ kind: "note", data: banner, grouped: false }]
        : noteRows.concat(tileItems.map(item => ({ kind: "plugin", data: item })))
            .concat(switches.map(item => ({ kind: "plugin", data: item })))
            .concat(players.map(item => ({ kind: "plugin", data: item })))
    // The player the arrows chose, if they chose one: left and right press
    // its first and last buttons (back and skip) rather than move on.
    readonly property var chosenPlayer: {
        if (!expanded || !overview || banner !== null)
            return null
        const row = rows[selected]
        return row && row.kind === "plugin" && (row.data.controls || []).length > 1 ? row.data : null
    }
    // In the small island: the clock (and anything else that asks) as text,
    // the rest as icons.
    readonly property var always: items.filter(item => item.always)
    // What the small island shows beside the time: the plugin in front, but
    // only while something is happening there.
    readonly property var news: featured.id !== undefined && !featured.always
        && (featured.urgent || featured.fresh || featured.priority > 0 || featured.error !== "") ? featured : null
    readonly property var battery: items.find(item => item.id === "battery") || null
    // The settings view, in place of everything else while open.
    // The island's own colors: the shell's, or with glass on, frosted, see-
    // through over the blur Hyprland draws behind it, with light rims as a
    // pane of glass catches the light.
    // Joined to the edge of the screen and black, as a Mac's notch: it wins
    // over glass and the theme's light colors.
    readonly property bool notch: Settings.notch
    // The notch's background: black, or one of these, which take dark words
    // and the theme's colors darkened to be read on them.
    readonly property var pastels: ({ pink: "#ffd1dc", peach: "#ffdab9", yellow: "#fff1b8",
        green: "#cdeac0", blue: "#c5dcf7", lilac: "#e0d1f5" })
    // A pastel's name, or a color written as #rrggbb.
    readonly property color notchFill: pastels.hasOwnProperty(Settings.notchColor) ? pastels[Settings.notchColor]
        : /^#[0-9a-fA-F]{6}$/.test(Settings.notchColor) ? Settings.notchColor : "#000000"
    // Light enough to want dark words.
    readonly property bool pastel: notch && 0.2126 * notchFill.r + 0.7152 * notchFill.g + 0.0722 * notchFill.b > 0.5
    function shade(color) { return pastel ? Qt.darker(color, 1.9) : color }
    readonly property color accent: shade(Theme.accent)
    readonly property color accentForeground: pastel ? "#ffffff" : Theme.accentForeground
    readonly property var hues: {
        const shaded = {}
        for (const name in Theme.colors)
            shaded[name] = shade(Theme.colors[name])
        return shaded
    }
    readonly property color ink: !notch ? Theme.foreground : pastel ? "#1d1d1f" : "#f5f5f7"
    readonly property color words: !notch ? Theme.shell.text : pastel ? "#1d1d1f" : "#f5f5f7"
    // What the notch's fills and rims are a wash of.
    readonly property color wash: pastel ? "#000000" : frost
    readonly property bool glass: Settings.glass && !notch
    // How long every animation takes, from the settings: 1 as they are, 2
    // twice as slow, 0 none at all.
    readonly property real motion: Settings.animationTime / 100
    readonly property color frost: "#ffffff"
    readonly property color paint: notch ? notchFill : glass ? Qt.alpha(Theme.shell.surface, Theme.light ? 0.5 : 0.42) : Theme.shell.surface
    readonly property color edge: notch ? Qt.alpha(wash, 0.14) : glass ? Qt.alpha(frost, Theme.light ? 0.8 : 0.24) : Theme.shell.border
    readonly property color controlFill: notch ? Qt.alpha(wash, 0.08) : glass ? Qt.alpha(frost, Theme.light ? 0.35 : 0.07) : Theme.shell.controlFill
    readonly property color controlBorder: notch ? Qt.alpha(wash, 0.12) : glass ? Qt.alpha(frost, Theme.light ? 0.6 : 0.13) : Theme.shell.controlBorder
    readonly property color hoverFill: notch ? Qt.alpha(wash, 0.16) : glass ? Qt.alpha(frost, Theme.light ? 0.6 : 0.16) : Theme.shell.hoverFill
    readonly property color hoverBorder: notch ? Qt.alpha(wash, 0.28) : glass ? Qt.alpha(frost, Theme.light ? 0.9 : 0.3) : Theme.shell.hoverBorder

    property bool settingsOpen: false
    // The settings group shown open, if any: all closed to begin with.
    property string openGroup: ""
    // The plugin store, opened from the settings.
    property bool storeOpen: false
    readonly property bool overview: panelItem === null && !settingsOpen && !storeOpen
    // Minimal (Hidden, edge pressure never): opened, the island offers only to
    // come back; a notification arriving still shows as itself.
    readonly property bool minimal: Settings.minimal
    readonly property bool minimalView: minimal && banner === null
    // A catalog's text in the island's language: "pt-BR", then "pt", then English.
    function localized(texts: var, language: string): string {
        if (!texts)
            return ""
        const base = language.split("-")[0]
        return texts[language] || texts[base]
            || Object.keys(texts).filter(key => key.split("-")[0] === base).map(key => texts[key])[0]
            || texts.en || ""
    }
    function openStore() {
        pinned = true
        storeOpen = true
        Store.refresh()
    }
    function expand() { pinned = true; Backend.endSplash() }
    // The notifications key: a second press closes what the first opened.
    function toggle() { if (pinned) collapse(); else expand() }
    // A tile with a panel opens it; any other is clicked.
    function openTile(item: var): void {
        if (item.panel && item.panel.kind) {
            monthOffset = 0
            monthDay = ""
            panelId = item.id
            pinned = true
        } else {
            if (item.close || item.window)
                collapse()
            Backend.activate(item.id)
        }
    }
    function closePanel() { panelId = ""; monthDay = ""; settingsOpen = false; storeOpen = false }
    function back() {
        if (choosing) { alertTime.popup.close(); edgePressure.popup.close(); animationTime.popup.close() }
        else if (splashing) Backend.endSplash()
        else if (storeOpen) storeOpen = false // back to the settings
        else if (panelItem !== null || settingsOpen) closePanel()
        else collapse()
    }
    function collapse() {
        panelId = ""
        settingsOpen = false
        storeOpen = false
        byKeyboard = false
        pinned = false
        hoverOpen = false
        lingering.stop()
        if (banner !== null)
            Notifications.endBanner()
    }
    // However it closed (Escape, a click elsewhere, the pointer leaving), the
    // island opens again on its first view, not on the panel left open.
    onExpandedChanged: if (!expanded) {
        openApps = []
        unpeek.restart()
        panelId = ""
        settingsOpen = false
        storeOpen = false
        monthOffset = 0
        monthDay = ""
        selected = 0
        byKeyboard = false
    }
    function select(step: int): void {
        pinned = true
        byKeyboard = true
        if (rows.length > 0)
            selected = (selected + step + rows.length) % rows.length
    }
    // Up and down: one notification at a time, or a row of four tiles.
    function step(direction: int): int {
        const first = noteRows.length, end = noteRows.length + tileItems.length
        const inTiles = selected >= first && selected < end && banner === null
        const next = selected + direction * 4
        if (inTiles && next >= first && next < end)
            return direction * 4
        return direction
    }
    function activate(row: var): void {
        if (!row)
            return
        if (row.kind === "group")
            toggleApp(row.app)
        else if (row.kind === "note")
            Notifications.activate(row.data.id)
        else
            openTile(row.data)
    }
    function activateSelected() {
        if (panelItem !== null) {
            if (panelItem.action !== "")
                Backend.activate(panelItem.id)
        } else if (expanded && selected < rows.length)
            activate(rows[selected])
        else if (featured.id !== undefined)
            Backend.activate(featured.id)
    }
    // The chosen player's first button (0) or last (1).
    // The clock the players' time bars count on from, ticking while one is
    // shown and running.
    property real now: Date.now()
    Timer {
        interval: 1000
        repeat: true
        running: win.expanded && win.overview && win.players.some(player => player.running && player.duration > 0)
        onTriggered: win.now = Date.now()
        onRunningChanged: win.now = Date.now()
    }
    function position(item: var): real {
        const counted = item.running ? Math.max(0, (now - item.stated) / 1000) : 0
        return Math.min(item.duration, item.elapsed + counted)
    }
    // 75 seconds: "1:15"; an hour or more: "1:02:05".
    function clock(seconds: real): string {
        const whole = Math.floor(Math.max(0, seconds))
        const h = Math.floor(whole / 3600), m = Math.floor(whole / 60) % 60, s = whole % 60
        const two = n => (n < 10 ? "0" : "") + n
        return h > 0 ? h + ":" + two(m) + ":" + two(s) : m + ":" + two(s)
    }
    function pressEnd(last: int): void {
        const player = chosenPlayer
        if (player !== null)
            Backend.control(player.id, last === 1 ? player.controls.length - 1 : 0)
    }
    function dismissSelected() {
        const row = rows[selected]
        if (row && row.kind === "group")
            for (const note of row.notes)
                Notifications.dismiss(note.id)
        else if (row && row.kind === "note")
            Notifications.dismiss(row.data.id)
    }

    // A named theme color ("red"), a color of its own ("#ff8800"), or the accent.
    function tint(item: var): color {
        if (item.error !== "" || item.urgent)
            return win.hues.red
        if (item.color.startsWith("#"))
            return shade(item.color)
        return win.hues[item.color] || win.accent
    }
    function headline(item: var): string {
        if (item.error === "start")
            return qsTr("%1 couldn't start").arg(item.name)
        if (item.error !== "")
            return qsTr("%1 stopped").arg(item.name)
        return item.text
    }
    function glyph(item: var): string {
        return item.error !== "" ? "" : item.icon
    }

    onRowsChanged: selected = Math.min(selected, Math.max(0, rows.length - 1))
    // A click elsewhere unpins it. A banner keeps its own time: the keyboard
    // moving away isn't the user dismissing it.
    onActiveChanged: if (!active) pinned = false
    // The keyboard only while it was opened on purpose.
    onPinnedChanged: Surface.setKeyboard(win, pinned || voicing, prompting)
    onPromptingChanged: Surface.setKeyboard(win, pinned || voicing, prompting)
    // At the top of the screen or its foot, as the settings say.
    readonly property bool bottom: Settings.bottom
    onBottomChanged: Surface.setBottom(win, bottom)
    // Not to be moved to another screen from under a hand.
    readonly property bool busy: expanded || questioning || voicing || prompting || pinned
    onBusyChanged: if (!busy) Surface.applyMonitor(win)
    readonly property string monitor: Settings.monitor
    onMonitorChanged: Surface.setMonitor(win, monitor)
    // Once it has settled on show: made again while it is being mapped, it comes back as it was.
    onVisibleChanged: if (visible) onShow.restart()
    Timer { id: onShow; interval: 500; onTriggered: Surface.applyMonitor(win) }
    onNotchChanged: Surface.setFlush(win, notch)
    Component.onCompleted: { Surface.setBottom(win, bottom); Surface.setFlush(win, notch); Surface.setMonitor(win, monitor) }
    // Listening, Escape is there to take it back.
    onVoicingChanged: Surface.setKeyboard(win, pinned || voicing, prompting)

    // Only the island takes the pointer. While it grows the region is already
    // its final size, so the pointer never falls through the growing edge.
    // A popup (the shortcuts, a list of choices) can reach past the island.
    // Hidden, only the strip along the top edge takes it.
    readonly property rect inputRect: help.visible || choosing
        ? Qt.rect(0, 0, width, height)
        : tucked ? (edgeReveals ? Qt.rect(edge.x, edge.y, edge.width, edge.height) : Qt.rect(edge.x, edge.y, 1, 1))
        : Qt.rect(island.x, island.y, Math.max(island.width, island.targetWidth),
                  Math.max(island.height, island.targetHeight))
    onInputRectChanged: Surface.setInputRegion(win, inputRect)

    Shortcut { enabled: !win.typing; sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { enabled: !win.typing; sequence: "Q"; onActivated: Qt.quit() }
    Shortcut { enabled: !win.typing && !win.questioning; sequence: "Space"; onActivated: win.pinned ? win.collapse() : win.expand() }
    Shortcut { enabled: !win.typing && !win.minimalView && !win.questioning; sequence: "Down"; onActivated: win.select(win.step(1)) }
    Shortcut { enabled: !win.typing && !win.minimalView && !win.questioning; sequence: "Up"; onActivated: win.select(win.step(-1)) }
    Shortcut {
        enabled: !win.typing && !win.minimalView && !win.questioning
        sequence: "Right"
        onActivated: win.panelItem !== null ? win.monthOffset += (win.rightToLeft ? -1 : 1)
            : win.chosenPlayer !== null ? win.pressEnd(win.rightToLeft ? 0 : 1)
            : win.select(win.rightToLeft ? -1 : 1)
    }
    Shortcut {
        enabled: !win.typing && !win.minimalView && !win.questioning
        sequence: "Left"
        onActivated: win.panelItem !== null ? win.monthOffset -= (win.rightToLeft ? -1 : 1)
            : win.chosenPlayer !== null ? win.pressEnd(win.rightToLeft ? 1 : 0)
            : win.select(win.rightToLeft ? 1 : -1)
    }
    Shortcut { enabled: !win.typing && !win.questioning; sequences: ["Return", "Enter"]; onActivated: win.minimalView ? Settings.showAgain() : win.activateSelected() }
    Shortcut {
        enabled: !win.typing && !win.minimalView
        sequences: ["Delete", "Backspace"]
        onActivated: !win.overview ? win.closePanel() : win.dismissSelected()
    }
    Shortcut { enabled: !win.typing && !win.minimalView; sequence: "C"; onActivated: Notifications.dismissAll() }
    Shortcut { enabled: !win.typing; sequence: "D"; onActivated: Notifications.doNotDisturb = !Notifications.doNotDisturb }
    Shortcut { enabled: !win.typing || win.voicing; sequence: "Escape"; onActivated: win.voicing ? Voice.cancel() : win.questioning ? Backend.answer(-1) : win.back() }
    // The question on show: its options by number, Esc giving it back, Enter sending
    // what was ticked. Only with the island's keyboard (the same keys, from anywhere,
    // are `ilha answer N`).
    function askKey(number) {
        if (!questioning) return
        if (number === 0) Backend.answer(-1)
        else if (number <= (asking.options ?? []).length) askView.pick(number - 1)
    }
    Connections { target: Backend; function onAnswerKey(number) { win.askKey(number) } }
    Shortcut { enabled: win.questioning && !win.typing && askView.multi; sequences: ["Return", "Enter"]; onActivated: askView.send() }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "1"; onActivated: win.askKey(1) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "2"; onActivated: win.askKey(2) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "3"; onActivated: win.askKey(3) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "4"; onActivated: win.askKey(4) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "5"; onActivated: win.askKey(5) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "6"; onActivated: win.askKey(6) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "7"; onActivated: win.askKey(7) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "8"; onActivated: win.askKey(8) }
    Shortcut { enabled: win.questioning && !win.typing; sequence: "9"; onActivated: win.askKey(9) }
    Shortcut { enabled: !win.typing && !win.minimalView; sequence: "O"; onActivated: Backend.openPluginDirectory() }
    Shortcut { enabled: !win.typing && !win.minimalView; sequence: "R"; onActivated: Backend.reload() }
    Shortcut {
        enabled: !win.typing && !win.minimalView
        sequence: "P"
        onActivated: { win.expand(); win.panelId = ""; win.settingsOpen = true; win.openStore() }
    }
    Shortcut {
        enabled: !win.typing && !win.minimalView
        sequence: "S"
        onActivated: { win.expand(); win.panelId = ""; win.settingsOpen = true }
    }

    // The pointer has to rest on the island a moment before it opens, so
    // passing over the bar doesn't; and leaving it doesn't close it at once,
    // so a pointer that slips off the edge doesn't make it jump.
    Timer { id: resting; interval: 250; onTriggered: win.hoverOpen = true }
    Timer { id: lingering; interval: 400 }
    // The pointer gone from the edge and the island: back up, a moment later.
    Timer {
        id: unpeek
        interval: 600
        onTriggered: if (!hover.hovered && !edgeHover.hovered) win.peek = false
    }
    // Pressing on the edge: the pointer has to stay there as long as the
    // settings ask, so passing by the top of the screen doesn't bring it.
    Timer {
        id: pressing
        interval: Math.max(1, Settings.edgePressure)
        onTriggered: if (edgeHover.hovered) win.peek = true
    }
    Connections {
        target: edgeHover
        function onHoveredChanged() {
            if (edgeHover.hovered && win.edgeReveals) {
                unpeek.stop()
                if (Settings.edgePressure > 0) pressing.restart()
                else win.peek = true
            } else {
                pressing.stop()
                unpeek.restart()
            }
        }
    }
    Connections {
        target: hover
        function onHoveredChanged() {
            if (hover.hovered) {
                resting.restart()
                unpeek.stop()
            } else {
                unpeek.restart()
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

        // Hidden, the edge where the island sits (the top, or the foot): the
        // pointer there brings it out.
        Item {
            id: edge
            objectName: "edge"
            anchors.horizontalCenter: parent.horizontalCenter
            y: win.bottom ? win.height - height : 0
            width: Math.max(island.compactWidth, 240)
            height: 4
            enabled: win.edgeReveals
            HoverHandler { id: edgeHover; enabled: win.edgeReveals }
        }

        // With glass, listening: light going round behind the island, the
        // colors of the theme, brighter as the voice is louder.
        Item {
            id: aura
            objectName: "voiceAura"
            anchors.horizontalCenter: island.horizontalCenter
            y: island.y - 14
            width: island.width + 28
            height: island.height + 28
            opacity: win.voicing && win.glass ? (Voice.state !== "listening" ? 0.55 : Voice.speaking ? 0.6 + Voice.level * 0.4 : 0.3) : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 180 * win.motion } }
            property real angle: 0
            NumberAnimation on angle {
                running: aura.visible
                from: 0; to: 360; loops: Animation.Infinite
                duration: Voice.state === "transcribing" ? 1600 : 4200
            }
            Shape {
                id: auraShape
                anchors.fill: parent
                anchors.margins: 14
                visible: false
                layer.enabled: true
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeWidth: 0
                    strokeColor: "transparent"
                    fillGradient: ConicalGradient {
                        angle: aura.angle
                        centerX: auraShape.width / 2
                        centerY: auraShape.height / 2
                        GradientStop { position: 0; color: win.accent }
                        GradientStop { position: 0.25; color: win.hues.magenta }
                        GradientStop { position: 0.5; color: win.hues.blue }
                        GradientStop { position: 0.75; color: win.hues.cyan }
                        GradientStop { position: 1; color: win.accent }
                    }
                    PathRectangle {
                        width: auraShape.width
                        height: auraShape.height
                        radius: Math.min(auraShape.height / 2, island.radius)
                    }
                }
            }
            MultiEffect {
                source: auraShape
                anchors.fill: auraShape
                autoPaddingEnabled: true
                blurEnabled: true
                blur: 1
                blurMax: 40
                brightness: 0.1
                saturation: 0.3
            }
        }

        // A soft shadow that lifts the island off what is behind it. Not under
        // glass, which would show it through.
        RectangularShadow {
            x: island.x
            y: island.y
            width: island.width
            height: island.height
            scale: island.scale
            transformOrigin: island.transformOrigin
            radius: island.radius
            blur: win.expanded ? 28 : 14
            offset.y: win.bottom ? -2 : 4
            color: Qt.rgba(0, 0, 0, Theme.light ? 0.22 : 0.42)
            opacity: win.glass || win.notch ? 0 : island.opacity
            visible: opacity > 0
            Behavior on blur { NumberAnimation { duration: 320 * win.motion; easing.type: Easing.OutCubic } }
        }

        // The notch's ears: the edge curving into the island on either side.
        Repeater {
            model: [false, true]
            delegate: Canvas {
                required property bool modelData
                objectName: "ear"
                width: 10
                height: 10
                x: modelData ? island.x + island.width : island.x - width
                y: win.bottom ? island.y + island.height - height : island.y
                visible: win.notch && island.opacity > 0
                readonly property color fill: win.paint
                onFillChanged: requestPaint()
                opacity: island.opacity
                transform: Scale { origin.x: 5; origin.y: 5; xScale: modelData ? -1 : 1; yScale: win.bottom ? -1 : 1 }
                onPaint: {
                    const context = getContext("2d")
                    context.reset()
                    context.fillStyle = fill
                    context.moveTo(0, 0)
                    context.lineTo(width, 0)
                    context.lineTo(width, height)
                    context.quadraticCurveTo(width, 0, 0, 0)
                    context.fill()
                }
            }
        }

        Rectangle {
            id: island
            objectName: "island"
            anchors.horizontalCenter: parent.horizontalCenter
            // Hidden, past the edge of the screen, sliding out when wanted. At
            // the foot it stands on the bottom of the window and grows up.
            // How far it has slid out of sight, 0 to 1: only this moves, so the
            // island grows from its edge with nothing lagging behind.
            property real slide: win.tucked ? 1 : 0
            Behavior on slide { NumberAnimation { duration: 460 * win.motion; easing.type: Easing.BezierSpline; easing.bezierCurve: [0.32, 0.72, 0, 1, 1, 1] } }
            y: win.bottom ? win.height - height + slide * (height + 8) : -slide * (height + 8)
            opacity: win.tucked ? 0 : 1
            Behavior on opacity { NumberAnimation { duration: 320 * win.motion; easing.type: Easing.OutCubic } }

            readonly property real compactHeight: win.notch ? 30 : 26
            readonly property real compactWidth: Math.min(win.width, Math.max(120, compact.implicitWidth + 28))
            readonly property real targetWidth: win.voicing ? 420
                : win.questioning ? 460
                : win.expanded ? Math.max(440, compactWidth)
                : win.iconSplashing ? 140 : win.splashing ? 380 : compactWidth
            readonly property real targetHeight: win.voicing ? Math.max(88, voiceView.implicitHeight + 24)
                : win.questioning ? Math.min(win.height, askView.implicitHeight + 28)
                : win.expanded
                ? Math.min(win.height, (win.minimalView ? minimalContent.implicitHeight : content.implicitHeight) + 20)
                : win.iconSplashing ? 140 : win.splashing ? 100 : compactHeight

            // The spring moves these; the island never looks smaller than the
            // capsule, so a spring settling on it can't dip under it.
            property real springWidth: targetWidth
            property real springHeight: targetHeight
            // A square icon splash may be narrower than the capsule.
            width: win.iconSplashing ? springWidth : Math.max(springWidth, compactWidth)
            height: Math.max(springHeight, compactHeight)
            // A capsule while small; open, its corners follow the windows'.
            // Its corners follow its height while it moves, so it morphs
            // between a capsule and a rounded panel instead of jumping. Open,
            // it keeps the windows' rounding, but never less than a panel's
            // that grew out of a capsule should have.
            property real corner: win.expanded || win.questioning ? Math.max(Theme.radius, win.notch ? 24 : 16) : win.iconSplashing ? 40 : win.notch ? 14 : 400
            // Quick to round off as it opens, so it is never an oval for long;
            // slower to become a capsule again as it closes.
            Behavior on corner { NumberAnimation { duration: (win.expanded ? 220 : 480) * win.motion; easing.type: Easing.OutCubic } }
            radius: Math.min(height / 2, corner)
            // Against the edge, the corners on that side are square.
            topLeftRadius: win.notch && !win.bottom ? 0 : radius
            topRightRadius: win.notch && !win.bottom ? 0 : radius
            bottomLeftRadius: win.notch && win.bottom ? 0 : radius
            bottomRightRadius: win.notch && win.bottom ? 0 : radius
            // Drawn as the shell draws its notifications: their surface, and
            // once open their border, which follows Hyprland's active border.
            // Closed, it sits on the bar with the faint border of a control.
            readonly property bool alarmed: win.featured.urgent || (win.featured.error || "") !== ""
                || (win.banner !== null && win.banner.critical)
            color: win.paint
            border.width: win.notch ? 0 : win.glass ? 1 : win.expanded || win.splashing ? Math.max(1, Theme.shell.borderWidth) : 1
            // In the accent color if the settings ask, always but for an alarm.
            border.color: alarmed && !win.voicing ? win.hues.red : Settings.accentBorder || win.voicing ? win.accent
                : win.expanded || win.splashing ? win.edge : win.hoverBorder
            Behavior on border.color { ColorAnimation { duration: 200 * win.motion } }
            Behavior on color { ColorAnimation { duration: 200 * win.motion } }

            // An alarm joined to the edge: a line along the sides and the round
            // corners only. The island's own border would run along the
            // screen's edge too, and take a pixel of room from what is inside.
            Rectangle {
                objectName: "alarmEdge"
                z: 10
                anchors.fill: parent
                radius: island.radius
                topLeftRadius: island.topLeftRadius
                topRightRadius: island.topRightRadius
                bottomLeftRadius: island.bottomLeftRadius
                bottomRightRadius: island.bottomRightRadius
                anchors.topMargin: win.notch && !win.bottom ? -border.width : 0
                anchors.bottomMargin: win.notch && win.bottom ? -border.width : 0
                color: "transparent"
                border.width: 1
                border.color: win.hues.red
                visible: win.notch && island.alarmed && !win.voicing
            }

            // Glass catches the light along its top, fading down.
            Rectangle {
                anchors.fill: parent
                anchors.margins: parent.border.width
                radius: Math.max(0, parent.radius - parent.border.width)
                visible: win.glass
                gradient: Gradient {
                    GradientStop { position: 0; color: Qt.alpha(win.frost, Theme.light ? 0.4 : 0.12) }
                    GradientStop { position: 0.5; color: Qt.alpha(win.frost, 0) }
                }
            }
            clip: true

            // A spring, as a phone's island moves: growing, quick and a touch
            // past where it is going before it settles; shrinking back to the
            // capsule, softer and slower, easing out with no bounce.
            readonly property bool growing: win.expanded || win.splashing || win.voicing || win.questioning
            readonly property real springStiffness: growing ? 3.2 : 1.7
            readonly property real springDamping: growing ? 0.27 : 0.32
            // The animation time in the settings stretches the spring's own
            // time: four times the mass and twice the damping take twice as
            // long, with the same bounce. None at all, it jumps.
            Behavior on springWidth {
                enabled: win.motion > 0
                SpringAnimation { spring: island.springStiffness; damping: island.springDamping * win.motion; mass: win.motion * win.motion; epsilon: 0.25 }
            }
            Behavior on springHeight {
                enabled: win.motion > 0
                SpringAnimation { spring: island.springStiffness; damping: island.springDamping * win.motion; mass: win.motion * win.motion; epsilon: 0.25 }
            }

            HoverHandler { id: hover }
            // Under the pointer it swells a little; pressed, it gives.
            transformOrigin: win.bottom ? Item.Bottom : Item.Top
            // Joined to the edge it keeps still: swelling, it would leave its ears.
            scale: win.expanded || win.voicing || win.questioning || win.notch ? 1 : press.pressed ? 0.95 : hover.hovered ? 1.05 : 1
            Behavior on scale {
                enabled: win.motion > 0
                SpringAnimation { spring: 4; damping: 0.28; mass: win.motion; epsilon: 0.002 }
            }
            // The wheel, closed: the volume, or the next song while one plays,
            // as the plugins that ask for it decide. A notch is 120.
            WheelHandler {
                enabled: !win.expanded && !win.tucked
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                property real turned: 0
                onWheel: event => {
                    turned += event.angleDelta.y
                    const notches = Math.trunc(turned / 120)
                    if (notches !== 0) {
                        turned -= notches * 120
                        Backend.scroll(notches)
                    }
                }
            }
            TapHandler {
                id: press
                enabled: !win.expanded && !win.voicing && !win.questioning
                // A splash, or the status beside the time, that stands for a
                // window (Claude waiting in a terminal) goes there.
                onTapped: {
                    const target = win.splashing ? win.splash : win.featured
                    if (target.window) {
                        Backend.activate(target.id)
                        if (win.splashing)
                            Backend.endSplash()
                    } else {
                        win.expand()
                    }
                }
            }
            // Listening, a click sends it now; otherwise it puts it away.
            TapHandler {
                enabled: win.voicing && !win.prompting
                onTapped: Voice.state === "listening" ? Voice.finish() : Voice.cancel()
            }

            // Small: what matters most, the clock, and an icon for the rest.
            // Small: the time; beside it, what is happening (music playing,
            // an event about to start, something urgent), a dot while there
            // are notifications, and the battery if the settings ask.
            RowLayout {
                id: compact
                objectName: "compact"
                layer.enabled: opacity > 0 && opacity < 1
                layer.effect: MultiEffect { blurEnabled: true; blurMax: 24; blur: 1 - compact.opacity }
                anchors.centerIn: parent
                spacing: 8
                opacity: win.expanded || win.splashing || win.voicing || win.questioning ? 0 : 1
                scale: win.expanded || win.splashing || win.questioning ? 0.85 : 1
                visible: opacity > 0
                // Out: at once, as the island grows. In: a beat after it starts
                // to shrink, easing in as it settles back into a capsule.
                Behavior on opacity {
                    SequentialAnimation {
                        PauseAnimation { duration: (island.growing ? 0 : 120) * win.motion }
                        NumberAnimation { duration: (island.growing ? 140 : 280) * win.motion; easing.type: Easing.OutCubic }
                    }
                }
                Behavior on scale { NumberAnimation { duration: (island.growing ? 220 : 420) * win.motion; easing.type: Easing.OutCubic } }

                Rectangle {
                    objectName: "noteDot"
                    visible: win.notes.length > 0
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: 7
                    implicitHeight: 7
                    radius: 3.5
                    // Quieter while Do Not Disturb holds them back.
                    color: Notifications.doNotDisturb ? win.hues.muted : win.accent
                }
                Label {
                    visible: win.news !== null
                    textFormat: Text.PlainText
                    text: win.news !== null ? win.glyph(win.news) : ""
                    color: win.news !== null ? win.tint(win.news) : win.accent
                    font.pixelSize: 13
                }
                Label {
                    objectName: "headline"
                    visible: text !== ""
                    Layout.maximumWidth: 260
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: win.news !== null ? win.headline(win.news)
                        : win.items.length === 0 ? qsTr("No plugins yet") : ""
                    color: win.news !== null ? win.ink : win.hues.muted
                    font.pixelSize: 13
                    font.bold: win.news !== null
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
                Label {
                    objectName: "compactBattery"
                    visible: Settings.compactBattery && win.battery !== null
                    textFormat: Text.PlainText
                    text: win.battery !== null ? win.glyph(win.battery) : ""
                    color: win.battery !== null && (win.battery.urgent || win.battery.color !== "")
                        ? win.tint(win.battery) : win.ink
                    font.pixelSize: 17
                }
            }

            // Its progress, along the bottom of the capsule.
            Rectangle {
                visible: !win.expanded && !win.splashing && win.news !== null && (win.news.progress ?? -1) >= 0
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 2
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - parent.height
                height: 2
                radius: 1
                color: win.hoverFill
                Rectangle {
                    width: parent.width * Math.max(0, win.news !== null ? win.news.progress : 0)
                    height: parent.height
                    radius: 1
                    color: win.news !== null ? win.tint(win.news) : win.accent
                }
            }

            // A splash: one plugin, big, the way a phone shows its charger.
            RowLayout {
                id: splashView
                objectName: "splash"
                layer.enabled: opacity > 0 && opacity < 1
                layer.effect: MultiEffect { blurEnabled: true; blurMax: 24; blur: 1 - splashView.opacity }
                anchors.fill: parent
                anchors.leftMargin: 30
                anchors.rightMargin: 34
                spacing: 20
                opacity: win.splashing && !Settings.iconSplash ? 1 : 0
                scale: win.splashing && !Settings.iconSplash ? 1 : 0.9
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 260 * win.motion; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 380 * win.motion; easing.type: Easing.OutBack } }

                Label {
                    id: splashGlyph
                    textFormat: Text.PlainText
                    text: win.splash.id !== undefined ? (win.glyph(win.splash) || "•") : ""
                    color: win.splash.id !== undefined ? win.tint(win.splash) : win.accent
                    font.pixelSize: 52
                    // It arrives with a little bounce.
                    SequentialAnimation on scale {
                        running: win.splashing
                        NumberAnimation { from: 0.4; to: 1.12; duration: 260 * win.motion; easing.type: Easing.OutCubic }
                        NumberAnimation { to: 1; duration: 160 * win.motion; easing.type: Easing.InOutQuad }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Label {
                        objectName: "splashText"
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: win.splash.id !== undefined ? win.headline(win.splash) : ""
                        font.pixelSize: 26
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: win.splash.id !== undefined ? win.splash.detail : ""
                        opacity: 0.7
                        font.pixelSize: 13
                    }
                    Rectangle {
                        visible: (win.splash.progress ?? -1) >= 0
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        implicitHeight: 6
                        radius: 3
                        color: Qt.alpha(win.ink, 0.15)
                        Rectangle {
                            x: win.rightToLeft ? parent.width - width : 0
                            width: parent.width * Math.max(0, Math.min(1, win.splash.progress ?? 0))
                            height: parent.height
                            radius: 3
                            color: win.splash.id !== undefined ? win.tint(win.splash) : win.accent
                            Behavior on width { NumberAnimation { duration: 600 * win.motion; easing.type: Easing.OutCubic } }
                        }
                    }
                }
            }

            // A splash as an icon alone: big, and inside a ring that fills
            // as its meter when it has one (the battery, the volume).
            Item {
                id: iconSplash
                objectName: "iconSplash"
                anchors.centerIn: parent
                width: 108
                height: 108
                opacity: win.iconSplashing ? 1 : 0
                scale: win.iconSplashing ? 1 : 0.9
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 260 * win.motion; easing.type: Easing.OutCubic } }
                Behavior on scale { NumberAnimation { duration: 380 * win.motion; easing.type: Easing.OutBack } }
                readonly property color tint: win.splash.id !== undefined ? win.tint(win.splash) : win.accent
                property real progress: Math.max(0, Math.min(1, win.splash.progress ?? 0))
                Behavior on progress { NumberAnimation { duration: 600 * win.motion; easing.type: Easing.OutCubic } }

                Shape {
                    objectName: "iconSplashRing"
                    anchors.fill: parent
                    visible: win.splashMeter
                    preferredRendererType: Shape.CurveRenderer
                    // The track, then the meter from the top, clockwise.
                    ShapePath {
                        strokeColor: Qt.alpha(win.ink, 0.15)
                        strokeWidth: 8
                        fillColor: "transparent"
                        PathAngleArc { centerX: 54; centerY: 54; radiusX: 48; radiusY: 48; startAngle: 0; sweepAngle: 360 }
                    }
                    ShapePath {
                        strokeColor: iconSplash.tint
                        strokeWidth: 8
                        fillColor: "transparent"
                        capStyle: ShapePath.RoundCap
                        PathAngleArc {
                            centerX: 54; centerY: 54; radiusX: 48; radiusY: 48
                            startAngle: -90
                            sweepAngle: 360 * iconSplash.progress * (win.rightToLeft ? -1 : 1)
                        }
                    }
                }
                Label {
                    objectName: "iconSplashGlyph"
                    anchors.centerIn: parent
                    textFormat: Text.PlainText
                    text: win.splash.id !== undefined ? (win.glyph(win.splash) || "•") : ""
                    color: iconSplash.tint
                    font.pixelSize: win.splashMeter ? 46 : 72
                    // It arrives with a little bounce.
                    SequentialAnimation on scale {
                        running: win.iconSplashing
                        NumberAnimation { from: 0.4; to: 1.12; duration: 260 * win.motion; easing.type: Easing.OutCubic }
                        NumberAnimation { to: 1; duration: 160 * win.motion; easing.type: Easing.InOutQuad }
                    }
                }
            }

            // Speaking to the agent: the voice as it comes, then what was heard.
            // Without glass, waves; with it, a light that breathes inside.
            Item {
                id: voiceView
                objectName: "voiceView"
                layer.enabled: opacity > 0 && opacity < 1
                layer.effect: MultiEffect { blurEnabled: true; blurMax: 24; blur: 1 - voiceView.opacity }
                anchors.fill: parent
                opacity: win.voicing ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 220 * win.motion; easing.type: Easing.OutCubic } }
                readonly property bool hearing: Voice.state === "listening" || Voice.state === "transcribing"
                implicitHeight: hearing ? 64 : said.implicitHeight + 24

                // How much the voice moves them: with the level, listening;
                // a ripple, writing it down; still, done.
                property real amplitude: Voice.state === "listening" ? (Voice.speaking ? 0.25 + Voice.level * 0.75 : 0.06 + Voice.level * 0.2)
                    : Voice.state === "transcribing" ? 0.1 : 0
                Behavior on amplitude { NumberAnimation { duration: 110 } }

                Canvas {
                    id: waves
                    objectName: "voiceWaves"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 56
                    anchors.rightMargin: 26
                    anchors.top: parent.top
                    height: 56
                    anchors.topMargin: 8
                    visible: !win.glass && voiceView.hearing
                    // Waiting for a voice, faint; hearing one, bright.
                    opacity: Voice.speaking || Voice.state === "transcribing" ? 1 : 0.45
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    property real phase: 0
                    readonly property var strands: [
                        { color: win.accent, frequency: 1.6, speed: 1.0, weight: 1 },
                        { color: win.hues.magenta, frequency: 2.3, speed: -1.3, weight: 0.7 },
                        { color: win.hues.cyan, frequency: 3.1, speed: 1.7, weight: 0.5 }
                    ]
                    FrameAnimation {
                        running: waves.visible
                        onTriggered: { waves.phase += frameTime * (Voice.speaking ? 6 : 2.5); waves.requestPaint() }
                    }
                    onPaint: {
                        const ctx = getContext("2d");
                        ctx.reset();
                        const middle = height / 2;
                        ctx.lineWidth = 2;
                        for (const strand of strands) {
                            ctx.beginPath();
                            for (let x = 0; x <= width; x += 2) {
                                const t = x / width;
                                const envelope = Math.pow(4 * t * (1 - t), 2);
                                const y = middle + voiceView.amplitude * middle * 0.9 * strand.weight * envelope
                                    * Math.sin(strand.frequency * t * Math.PI * 2 + phase * strand.speed);
                                if (x === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
                            }
                            ctx.strokeStyle = strand.color;
                            ctx.globalAlpha = 0.9 * strand.weight + 0.1;
                            ctx.stroke();
                        }
                    }
                }

                // Glass: lights of the theme's colors drifting into each other
                // inside, blurred, larger as the voice is louder.
                Item {
                    id: orb
                    objectName: "voiceOrb"
                    anchors.centerIn: waves
                    width: 300
                    height: 56
                    visible: win.glass && voiceView.hearing
                    opacity: Voice.speaking || Voice.state === "transcribing" ? 1 : 0.5
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    property real phase: 0
                    FrameAnimation {
                        running: orb.visible
                        onTriggered: orb.phase += frameTime * (Voice.state === "transcribing" ? 3 : 1.4)
                    }
                    Item {
                        id: lights
                        anchors.fill: parent
                        visible: false
                        layer.enabled: true
                        Repeater {
                            model: [
                                { color: win.accent, offset: 0, speed: 1 },
                                { color: win.hues.magenta, offset: 2.1, speed: -1.3 },
                                { color: win.hues.cyan, offset: 4.2, speed: 0.8 }
                            ]
                            delegate: Rectangle {
                                required property var modelData
                                readonly property real size: lights.height * (0.5 + voiceView.amplitude * 0.5)
                                width: size * 1.8
                                height: size
                                radius: height / 2
                                color: modelData.color
                                x: lights.width / 2 - width / 2
                                    + Math.sin(orb.phase * modelData.speed + modelData.offset) * lights.width * (0.12 + voiceView.amplitude * 0.16)
                                y: lights.height / 2 - height / 2
                                    + Math.cos(orb.phase * modelData.speed * 1.3 + modelData.offset) * lights.height * 0.12
                            }
                        }
                    }
                    MultiEffect {
                        source: lights
                        anchors.fill: lights
                        autoPaddingEnabled: true
                        blurEnabled: true
                        blur: 1
                        blurMax: 48
                        saturation: 0.25
                        opacity: 0.95
                    }
                }

                // The microphone, at the left: it lights up and beats with the
                // voice while it hears one.
                Item {
                    objectName: "voiceMic"
                    anchors.left: parent.left
                    anchors.leftMargin: 16
                    anchors.verticalCenter: waves.verticalCenter
                    width: 34
                    height: 34
                    visible: Voice.state === "listening"
                    Rectangle {
                        anchors.centerIn: parent
                        width: parent.width
                        height: width
                        radius: width / 2
                        color: win.accent
                        opacity: Voice.speaking ? 0.3 : 0
                        scale: Voice.speaking ? 1 + Voice.level * 0.6 : 0.6
                        Behavior on opacity { NumberAnimation { duration: 150 } }
                        Behavior on scale { NumberAnimation { duration: 90 } }
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        width: 26
                        height: 26
                        radius: 13
                        color: Voice.speaking ? win.accent : win.controlFill
                        Behavior on color { ColorAnimation { duration: 150 } }
                        Label {
                            anchors.centerIn: parent
                            textFormat: Text.PlainText
                            text: "\u{F036C}"
                            font.pixelSize: 15
                            color: Voice.speaking ? win.accentForeground : win.words
                        }
                    }
                    // Waiting, it breathes, so it is plainly on.
                    SequentialAnimation on opacity {
                        running: Voice.state === "listening" && !Voice.speaking
                        loops: Animation.Infinite
                        alwaysRunToEnd: true
                        NumberAnimation { to: 0.45; duration: 700; easing.type: Easing.InOutSine }
                        NumberAnimation { to: 1; duration: 700; easing.type: Easing.InOutSine }
                    }
                }

                // Hearing a voice, the island's edge lights up with it.
                Rectangle {
                    objectName: "voiceEdge"
                    parent: island
                    anchors.fill: parent
                    radius: island.radius
                    // The island's shape; joined to the edge, its line there
                    // is past it, clipped away.
                    topLeftRadius: island.topLeftRadius
                    topRightRadius: island.topRightRadius
                    bottomLeftRadius: island.bottomLeftRadius
                    bottomRightRadius: island.bottomRightRadius
                    anchors.topMargin: win.notch && !win.bottom ? -border.width : 0
                    anchors.bottomMargin: win.notch && win.bottom ? -border.width : 0
                    color: "transparent"
                    border.width: 2
                    border.color: win.accent
                    opacity: Voice.speaking ? 0.45 + Voice.level * 0.55 : 0
                    Behavior on opacity { NumberAnimation { duration: 120 } }
                }

                Label {
                    objectName: "voiceHint"
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    visible: voiceView.hearing
                    textFormat: Text.PlainText
                    font.pixelSize: 11
                    font.weight: Voice.speaking ? Font.DemiBold : Font.Normal
                    color: Voice.speaking ? win.accent : win.words
                    opacity: Voice.speaking ? 1 : 0.65
                    Behavior on color { ColorAnimation { duration: 150 } }
                    text: Voice.state === "transcribing" ? qsTr("Writing it down…")
                        : Voice.speaking ? qsTr("I hear you")
                        : qsTr("Listening… F9 to send, Esc to cancel")
                }

                // What was heard and sent, or why nothing was.
                ColumnLayout {
                    id: said
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 26
                    anchors.rightMargin: 26
                    visible: !voiceView.hearing
                    spacing: 4
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                        color: win.words
                        visible: win.prompting
                        text: qsTr("Ask the agent…")
                    }
                    // Empty until written in, and as tall as what is written.
                    // As tall as what is written, up to a point; then it scrolls.
                    ScrollView {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(48, Math.min(200, promptField.implicitHeight))
                        Layout.topMargin: 4
                        Layout.bottomMargin: 4
                        visible: win.prompting
                        TextArea {
                            id: promptField
                            objectName: "promptField"
                            font.pixelSize: 15
                            color: win.words
                            wrapMode: TextEdit.Wrap
                            // Each side by name: the style's own would win over
                            // padding, and write above the box.
                            topPadding: 12
                            bottomPadding: 12
                            leftPadding: 14
                            rightPadding: 14
                            verticalAlignment: TextEdit.AlignVCenter
                            background: Rectangle {
                                radius: 12
                                color: Qt.alpha(win.words, 0.08)
                            }
                            // Gone, it lets go of the keys, or it would eat the next.
                            onVisibleChanged: {
                                // What was said, to be reviewed; else empty.
                                if (visible) { text = Voice.text; cursorPosition = length; forceActiveFocus() }
                                else focus = false
                            }
                            Keys.onReturnPressed: Voice.send(text)
                            Keys.onEnterPressed: Voice.send(text)
                            Keys.onEscapePressed: Voice.cancel()
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                        font.pixelSize: 11
                        opacity: 0.65
                        visible: win.prompting
                        text: qsTr("Enter to send, Esc to cancel")
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                        font.pixelSize: 11
                        opacity: 0.65
                        visible: Voice.state === "sent"
                        text: Settings.voiceAgent === "" ? qsTr("Sent to the favorite agent")
                            : qsTr("Sent to %1").arg((Voice.agents.find(agent => agent.id === Settings.voiceAgent) || { name: Settings.voiceAgent }).name)
                    }
                    Label {
                        objectName: "voiceText"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.pixelSize: 14
                        color: Voice.state === "failed" ? win.hues.red : win.words
                        visible: !win.prompting
                        text: Voice.text
                    }
                }
            }

            // A question from an agent: what it asks, and a button for each
            // answer it offers, or to answer where it was asked.
            Item {
                id: askView
                objectName: "askView"
                layer.enabled: opacity > 0 && opacity < 1
                layer.effect: MultiEffect { blurEnabled: true; blurMax: 24; blur: 1 - askView.opacity }
                anchors.fill: parent
                opacity: win.questioning && !win.voicing ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { NumberAnimation { duration: 220 * win.motion; easing.type: Easing.OutCubic } }
                implicitHeight: asked.implicitHeight

                // The options ticked, when several may be (their numbers).
                property var chosen: []
                readonly property bool multi: win.asking.multi === true
                readonly property bool canSend: chosen.length > 0 || askOther.text.trim() !== ""
                function pick(index) {
                    if (!multi) { Backend.answer(index); return }
                    const now = chosen.slice()
                    const at = now.indexOf(index)
                    if (at >= 0) now.splice(at, 1); else now.push(index)
                    chosen = now
                }
                // What was ticked, and what was written, as one answer.
                function send() {
                    if (!canSend) return
                    const options = win.asking.options ?? []
                    const parts = chosen.slice().sort((a, b) => a - b).map(i => options[i].label)
                    if (askOther.text.trim() !== "") parts.push(askOther.text.trim())
                    Backend.reply(parts.join(", "))
                }
                Connections {
                    target: win
                    function onAskingChanged() { askView.chosen = []; askOther.text = "" }
                }

                ColumnLayout {
                    id: asked
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 24
                    anchors.rightMargin: 24
                    spacing: 6
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        color: win.accent
                        text: [win.asking.header, win.asking.detail].filter(part => part).join(" · ")
                    }
                    Label {
                        objectName: "askQuestion"
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        maximumLineCount: 4
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        color: win.words
                        text: win.asking.question ?? ""
                    }
                    // What it is about: a command, a file.
                    Label {
                        objectName: "askBody"
                        Layout.fillWidth: true
                        visible: text !== ""
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: 8
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font.family: "monospace"
                        font.pixelSize: 12
                        color: win.words
                        padding: 9
                        background: Rectangle { radius: 8; color: Qt.alpha(win.words, 0.07) }
                        text: win.asking.body ?? ""
                    }
                    Repeater {
                        model: win.asking.options ?? []
                        delegate: Rectangle {
                            id: choice
                            required property var modelData
                            required property int index
                            objectName: "askOption"
                            Layout.fillWidth: true
                            Layout.topMargin: index === 0 ? 4 : 0
                            implicitHeight: choiceText.implicitHeight + 20
                            radius: 10
                            readonly property bool ticked: askView.chosen.indexOf(index) >= 0
                            color: choice.ticked ? Qt.alpha(win.accent, 0.3) : Qt.alpha(win.words, choiceHover.hovered ? 0.18 : 0.08)
                            Behavior on color { ColorAnimation { duration: 120 } }
                            HoverHandler { id: choiceHover }
                            TapHandler { onTapped: askView.pick(choice.index) }
                            Label {
                                anchors.right: parent.right
                                anchors.rightMargin: 14
                                anchors.verticalCenter: parent.verticalCenter
                                visible: choice.ticked
                                text: "✓"
                                font.pixelSize: 15
                                font.bold: true
                                color: win.accent
                            }
                            // The key for it.
                            Label {
                                anchors.left: parent.left
                                anchors.leftMargin: 12
                                anchors.verticalCenter: parent.verticalCenter
                                visible: choice.index < 9
                                text: choice.index + 1
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                color: Qt.alpha(win.words, 0.45)
                            }
                            ColumnLayout {
                                id: choiceText
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.leftMargin: 32
                                anchors.rightMargin: 32
                                spacing: 1
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                    color: win.words
                                    text: choice.modelData.label
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text !== ""
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    font.pixelSize: 11
                                    color: win.words
                                    opacity: 0.65
                                    text: choice.modelData.description
                                }
                            }
                        }
                    }
                    // An answer of one's own: written, and sent with Enter.
                    TextField {
                        id: askOther
                        objectName: "askOther"
                        Layout.fillWidth: true
                        visible: win.asking.other === true
                        placeholderText: qsTr("Something else…")
                        placeholderTextColor: Qt.alpha(win.words, 0.5)
                        color: win.words
                        font.pixelSize: 14
                        topPadding: 10
                        bottomPadding: 10
                        leftPadding: 14
                        rightPadding: 14
                        background: Rectangle { radius: 10; color: Qt.alpha(win.words, 0.08) }
                        // The keyboard only while writing: it is not the island's
                        // otherwise, and a question coming up mustn't take it.
                        onActiveFocusChanged: Surface.setKeyboard(win, activeFocus || win.pinned || win.voicing, activeFocus || win.prompting)
                        Keys.onReturnPressed: askView.send()
                        Keys.onEnterPressed: askView.send()
                        Keys.onEscapePressed: focus = false
                    }
                    // Several ticked, sent together.
                    Rectangle {
                        objectName: "askConfirm"
                        Layout.fillWidth: true
                        visible: askView.multi
                        implicitHeight: 38
                        radius: 10
                        opacity: askView.canSend ? 1 : 0.4
                        color: Qt.alpha(win.accent, confirmHover.hovered && askView.canSend ? 0.55 : 0.4)
                        HoverHandler { id: confirmHover }
                        TapHandler { enabled: askView.canSend; onTapped: askView.send() }
                        Label {
                            anchors.centerIn: parent
                            textFormat: Text.PlainText
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                            color: win.words
                            text: qsTr("Confirm")
                        }
                    }
                    Label {
                        objectName: "askElsewhere"
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: 2
                        textFormat: Text.PlainText
                        font.pixelSize: 11
                        color: win.words
                        opacity: elsewhere.hovered ? 1 : 0.6
                        text: qsTr("Answer in the terminal")
                        HoverHandler { id: elsewhere; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: Backend.answer(-1) }
                    }
                }
            }

            // Open: the notifications, then every plugin with something to say.
            Flickable {
                id: list
                objectName: "list"
                layer.enabled: opacity > 0 && opacity < 1
                layer.effect: MultiEffect { blurEnabled: true; blurMax: 24; blur: 1 - list.opacity }
                // Its open width, whatever the island's width on the way: the
                // tiles never squeeze as it shrinks, the edge just clips them.
                anchors.top: parent.top
                anchors.topMargin: 10
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.max(440, island.compactWidth) - 20
                height: Math.max(0, parent.height - 20)
                opacity: win.expanded ? 1 : 0
                scale: win.expanded ? 1 : 0.94
                transformOrigin: win.bottom ? Item.Bottom : Item.Top
                visible: opacity > 0
                // In: a beat after the island starts to grow, so it doesn't
                // spill past the edge. Out: quickly, as it starts to shrink.
                Behavior on opacity {
                    SequentialAnimation {
                        PauseAnimation { duration: (win.expanded ? 90 : 0) * win.motion }
                        NumberAnimation { duration: (win.expanded ? 260 : 120) * win.motion; easing.type: win.expanded ? Easing.OutCubic : Easing.OutQuad }
                    }
                }
                Behavior on scale { NumberAnimation { duration: 380 * win.motion; easing.type: Easing.OutBack; easing.overshoot: 1.2 } }
                contentHeight: win.minimalView ? minimalContent.implicitHeight : content.implicitHeight
                interactive: contentHeight > height
                clip: true
                // Each view starts at its top, not where the last was scrolled.
                Connections {
                    target: win
                    function onSettingsOpenChanged() { list.contentY = 0; win.openGroup = "" }
                    function onStoreOpenChanged() { list.contentY = 0 }
                }

                ColumnLayout {
                    id: minimalContent
                    objectName: "minimalView"
                    width: list.width
                    visible: win.minimalView
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: qsTr("Only changes of status and notifications")
                        opacity: 0.6
                        font.pixelSize: 12
                    }
                    Button {
                        objectName: "showAgain"
                        Layout.alignment: Qt.AlignHCenter
                        Layout.bottomMargin: 2
                        focusPolicy: Qt.NoFocus
                        Material.roundedScale: Theme.radius
                        leftPadding: 18
                        rightPadding: 18
                        topInset: 0
                        bottomInset: 0
                        font.pixelSize: 13
                        font.capitalization: Font.MixedCase
                        text: qsTr("Show the island again")
                        contentItem: Label {
                            text: parent.text
                            font: parent.font
                            color: win.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Rectangle {
                            implicitHeight: 34
                            radius: Math.min(height / 2, Math.max(Theme.radius, 8))
                            color: parent.hovered ? Qt.lighter(win.accent, 1.12) : win.accent
                        }
                        onClicked: Settings.showAgain()
                    }
                }

                ColumnLayout {
                    id: content
                    width: list.width
                    visible: !win.minimalView
                    spacing: 2

                    // A notification just arrived, alone: one card that the next
                    // one only fills again, so a second arriving before the
                    // first is gone takes its place without the card being
                    // made anew, growing from nothing.
                    Loader {
                        id: bannerRow
                        objectName: "bannerRow"
                        Layout.fillWidth: true
                        active: win.overview && win.banner !== null
                        // Empty, it keeps its last card's height in the layout.
                        visible: active
                        sourceComponent: noteRow
                        Binding { target: bannerRow.item; property: "data_"; value: win.banner || ({}); when: bannerRow.item !== null }
                        Binding { target: bannerRow.item; property: "index_"; value: 0; when: bannerRow.item !== null }
                    }

                    // The notifications, as cards: they are there to be read.
                    Repeater {
                        model: !win.overview || win.banner !== null ? []
                            : win.rows.filter(row => row.kind === "note" || row.kind === "group")
                        delegate: Loader {
                            id: row
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            // One of an open group: set in under its line.
                            Layout.leftMargin: row.modelData.grouped ? 18 : 0
                            sourceComponent: row.modelData.kind === "group" ? groupRow : noteRow
                            Binding { target: row.item; property: "data_"; value: row.modelData.data; when: row.item !== null }
                            Binding { target: row.item; property: "index_"; value: row.index; when: row.item !== null }
                            Binding {
                                target: row.item; property: "group_"; value: row.modelData
                                when: row.item !== null && row.modelData.kind === "group"
                            }
                        }
                    }

                    // The plugins, as tiles: an icon, a short value, a meter.
                    GridLayout {
                        id: tiles
                        objectName: "tiles"
                        visible: win.banner === null && win.overview && win.tileItems.length > 0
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
                                readonly property int rowIndex: win.noteRows.length + index
                                readonly property bool chosen: rowIndex === win.selected
                                objectName: "tile"
                                // Opening, they rise into place one after the other.
                                property real arrived: win.expanded ? 1 : 0
                                Behavior on arrived {
                                    enabled: win.motion > 0
                                    SequentialAnimation {
                                        PauseAnimation { duration: (win.expanded ? 60 + tile.index * 28 : 0) * win.motion }
                                        NumberAnimation { duration: (win.expanded ? 420 : 120) * win.motion; easing.type: Easing.OutBack; easing.overshoot: 1.1 }
                                    }
                                }
                                opacity: Math.min(1, arrived)
                                transform: Translate { y: (1 - tile.arrived) * (win.bottom ? -14 : 14) }
                                property real give: tileTap.pressed ? 0.94 : 1
                                Behavior on give { NumberAnimation { duration: 160 * win.motion; easing.type: Easing.OutCubic } }
                                scale: give * (0.9 + 0.1 * arrived)
                                Behavior on color { ColorAnimation { duration: 180 * win.motion } }
                                Layout.fillWidth: true
                                Layout.preferredWidth: 1
                                Layout.preferredHeight: 84
                                radius: Math.min(6, Theme.radius)
                                // A control of the shell's: its fill and border at rest, and
                                // the pointer's under it or the arrows on it.
                                readonly property bool alarmed: modelData.urgent || modelData.error !== ""
                                color: chosen ? win.hoverFill : win.controlFill
                                border.width: alarmed ? 1 : chosen ? Theme.shell.hoverBorderWidth : Theme.shell.controlBorderWidth
                                border.color: alarmed ? win.tint(modelData) : chosen ? win.hoverBorder : win.controlBorder

                                HoverHandler {
                                    onHoveredChanged: if (hovered) { win.selected = tile.rowIndex; win.byKeyboard = false }
                                }
                                TapHandler {
                                    id: tileTap
                                    onTapped: {
                                        win.selected = tile.rowIndex
                                        win.openTile(tile.modelData)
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
                                    color: Qt.alpha(win.ink, 0.15)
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
                        visible: win.banner === null && win.overview && win.switches.length > 0
                        Layout.fillWidth: true
                        Layout.topMargin: 2
                        spacing: 6

                        Repeater {
                            model: win.banner === null ? win.switches : []
                            delegate: Rectangle {
                                id: toggle
                                required property var modelData
                                required property int index
                                readonly property int rowIndex: win.noteRows.length + win.tileItems.length + index
                                readonly property bool chosen: rowIndex === win.selected
                                objectName: "switch"
                                width: 34
                                height: 34
                                radius: 17
                                color: modelData.on ? win.tint(modelData)
                                     : chosen ? win.hoverFill : win.controlFill
                                border.width: modelData.on && !chosen ? 0
                                    : chosen ? Math.max(1, Theme.shell.hoverBorderWidth) : Theme.shell.controlBorderWidth
                                border.color: modelData.on ? win.words : chosen ? win.hoverBorder : win.controlBorder

                                HoverHandler { onHoveredChanged: if (hovered) win.selected = toggle.rowIndex }
                                TapHandler {
                                    onTapped: {
                                        win.selected = toggle.rowIndex
                                        win.openTile(toggle.modelData)
                                    }
                                }
                                Label {
                                    anchors.centerIn: parent
                                    textFormat: Text.PlainText
                                    text: win.glyph(toggle.modelData) || "•"
                                    color: toggle.modelData.on ? win.accentForeground : win.ink
                                    opacity: toggle.modelData.on ? 1 : 0.7
                                    font.pixelSize: 15
                                }
                            }
                        }
                    }

                    // The players: a wide card each, what is on and its buttons.
                    Repeater {
                        model: win.banner === null && win.overview ? win.players : []
                        delegate: Rectangle {
                            id: player
                            required property var modelData
                            required property int index
                            readonly property int rowIndex: win.noteRows.length + win.tileItems.length + win.switches.length + index
                            readonly property bool chosen: rowIndex === win.selected
                            objectName: "player"
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            readonly property bool timed: modelData.duration > 0
                            Layout.preferredHeight: timed ? 80 : 64
                            radius: Math.min(6, Theme.radius)
                            color: player.chosen ? win.hoverFill : win.controlFill
                            border.width: player.chosen ? Theme.shell.hoverBorderWidth : Theme.shell.controlBorderWidth
                            border.color: player.chosen ? win.hoverBorder : win.controlBorder

                            HoverHandler {
                                onHoveredChanged: if (hovered) { win.selected = player.rowIndex; win.byKeyboard = false }
                            }
                            TapHandler {
                                onTapped: {
                                    win.selected = player.rowIndex
                                    win.openTile(player.modelData)
                                }
                            }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 14
                                anchors.rightMargin: 8
                                spacing: 12
                                // Its cover, or else its icon.
                                Item {
                                    Layout.preferredWidth: cover.status === Image.Ready ? 52 : 28
                                    Layout.preferredHeight: 52
                                    Image {
                                        id: cover
                                        objectName: "cover"
                                        anchors.fill: parent
                                        visible: status === Image.Ready
                                        source: player.modelData.image
                                        sourceSize: Qt.size(104, 104)
                                        fillMode: Image.PreserveAspectCrop
                                        asynchronous: true
                                    }
                                    Label {
                                        anchors.centerIn: parent
                                        visible: !cover.visible
                                        textFormat: Text.PlainText
                                        text: win.glyph(player.modelData) || "•"
                                        color: win.tint(player.modelData)
                                        font.pixelSize: 24
                                    }
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Label {
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                        text: player.modelData.text
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        visible: text !== ""
                                        elide: Text.ElideRight
                                        textFormat: Text.PlainText
                                        text: player.modelData.detail
                                        font.pixelSize: 11
                                        opacity: 0.7
                                    }
                                    // Where it is in the song: a bar to click
                                    // to go there, and the time, of the time.
                                    RowLayout {
                                        visible: player.timed
                                        Layout.fillWidth: true
                                        Layout.topMargin: 4
                                        spacing: 8
                                        Item {
                                            id: timeBar
                                            objectName: "timeBar"
                                            Layout.fillWidth: true
                                            implicitHeight: 12
                                            readonly property real at: player.timed
                                                ? win.position(player.modelData) / player.modelData.duration : 0
                                            Rectangle {
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width
                                                height: 4
                                                radius: 2
                                                color: Qt.alpha(win.ink, 0.15)
                                                Rectangle {
                                                    x: win.rightToLeft ? parent.width - width : 0
                                                    width: parent.width * Math.max(0, Math.min(1, timeBar.at))
                                                    height: parent.height
                                                    radius: 2
                                                    color: win.tint(player.modelData)
                                                }
                                            }
                                            TapHandler {
                                                // The tap is the bar's alone, not the card's play or pause.
                                                gesturePolicy: TapHandler.ReleaseWithinBounds
                                                grabPermissions: PointerHandler.CanTakeOverFromAnything
                                                onTapped: point => {
                                                    const x = win.rightToLeft ? timeBar.width - point.position.x : point.position.x
                                                    Backend.seek(player.modelData.id,
                                                                 Math.round(player.modelData.duration * Math.max(0, Math.min(1, x / timeBar.width))))
                                                }
                                            }
                                        }
                                        Label {
                                            objectName: "timeText"
                                            textFormat: Text.PlainText
                                            text: win.clock(win.position(player.modelData)) + " / " + win.clock(player.modelData.duration)
                                            font.pixelSize: 10
                                            font.features: { "tnum": 1 }
                                            opacity: 0.7
                                        }
                                    }
                                }
                                Repeater {
                                    model: player.modelData.controls
                                    delegate: ToolButton {
                                        id: controlButton
                                        required property var modelData
                                        required property int index
                                        objectName: "control"
                                        focusPolicy: Qt.NoFocus
                                        Layout.preferredWidth: 40
                                        Layout.preferredHeight: 40
                                        Material.roundedScale: Material.FullScale
                                        text: modelData.icon
                                        font.pixelSize: 20
                                        ToolTip.visible: hovered && modelData.text !== ""
                                        ToolTip.text: modelData.text
                                        onClicked: Backend.control(player.modelData.id, index)
                                    }
                                }
                            }
                        }
                    }

                    // A plugin's panel, in place of the tiles.
                    ColumnLayout {
                        id: panel
                        objectName: "panel"
                        visible: win.panelItem !== null
                        Layout.fillWidth: true
                        spacing: 8

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            ToolButton {
                                objectName: "back"
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: Theme.radius
                                implicitWidth: 34
                                implicitHeight: 34
                                text: win.rightToLeft ? "›" : "‹"
                                font.pixelSize: 20
                                onClicked: win.closePanel()
                            }
                            Label {
                                textFormat: Text.PlainText
                                text: win.panelItem !== null ? win.glyph(win.panelItem) : ""
                                color: win.panelItem !== null ? win.tint(win.panelItem) : win.accent
                                font.pixelSize: 18
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    text: win.panelItem !== null ? win.headline(win.panelItem) : ""
                                    font.pixelSize: 14
                                    font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text !== ""
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    text: win.panelItem !== null ? win.panelItem.detail : ""
                                    opacity: 0.6
                                    font.pixelSize: 12
                                }
                            }
                        }

                        Loader {
                            id: panelBody
                            Layout.fillWidth: true
                            active: win.panelItem !== null
                            sourceComponent: win.panelItem === null ? null
                                : win.panelItem.panel.kind === "month" ? monthPanel : rowsPanel
                            Binding { target: panelBody.item; property: "item_"; value: win.panelItem; when: panelBody.item !== null }
                        }
                        // Under a month, its rows: the events ahead, or the
                        // chosen day's.
                        Loader {
                            id: panelRows
                            Layout.fillWidth: true
                            active: win.panelItem !== null && win.panelItem.panel.kind === "month"
                                && (win.monthDay !== "" || (win.panelItem.panel.rows || []).length > 0)
                            sourceComponent: rowsPanel
                            Binding { target: panelRows.item; property: "item_"; value: win.panelItem; when: panelRows.item !== null }
                            Binding { target: panelRows.item; property: "day_"; value: win.monthDay; when: panelRows.item !== null }
                        }

                        // A field at the foot of the panel, when the plugin
                        // asks for one: what is written goes to it as it is
                        // written, and Enter or the button sends it.
                        ColumnLayout {
                            id: panelInput
                            objectName: "panelInput"
                            readonly property var input: win.panelItem !== null && win.panelItem.input ? win.panelItem.input : ({})
                            visible: (input.hint || "") !== ""
                            Layout.fillWidth: true
                            Layout.topMargin: 6
                            spacing: 4

                            readonly property int clears: input.clears || 0
                            onClearsChanged: inputField.clear()
                            Connections {
                                target: win
                                function onPanelIdChanged() { inputField.clear() }
                            }
                            function send(): void {
                                if (inputField.text.trim() === "" || win.panelItem === null)
                                    return
                                Backend.enter(win.panelItem.id, inputField.text)
                            }

                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: 36
                                radius: Math.min(18, Theme.radius)
                                color: win.hoverFill
                                border.color: inputField.activeFocus ? win.accent : "transparent"
                                border.width: 1
                                // The scrolling panel around it keeps the press:
                                // a tap anywhere on the bar writes in it.
                                TapHandler { onTapped: inputField.forceActiveFocus() }
                                HoverHandler { cursorShape: Qt.IBeamCursor }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 4
                                    spacing: 4
                                    TextField {
                                        id: inputField
                                        objectName: "inputField"
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        background: null
                                        padding: 0
                                        topPadding: 0
                                        bottomPadding: 0
                                        topInset: 0
                                        bottomInset: 0
                                        leftPadding: 0
                                        rightPadding: 0
                                        verticalAlignment: TextInput.AlignVCenter
                                        font.pixelSize: 13
                                        color: win.ink
                                        // Its own hint: Material's floats above
                                        // the text once there is some.
                                        Label {
                                            objectName: "inputHint"
                                            anchors.verticalCenter: parent.verticalCenter
                                            visible: inputField.text === ""
                                            textFormat: Text.PlainText
                                            text: panelInput.input.hint || ""
                                            font.pixelSize: 13
                                            opacity: 0.45
                                        }
                                        maximumLength: 300
                                        selectByMouse: true
                                        onTextEdited: typing.restart()
                                        onAccepted: panelInput.send()
                                        // Escape empties it, then leaves it.
                                        Keys.onEscapePressed: {
                                            if (text !== "") clear()
                                            else win.contentItem.forceActiveFocus()
                                        }
                                        Timer {
                                            id: typing
                                            interval: 250
                                            onTriggered: if (win.panelItem !== null) Backend.type(win.panelItem.id, inputField.text)
                                        }
                                    }
                                    ToolButton {
                                        objectName: "inputSend"
                                        focusPolicy: Qt.NoFocus
                                        Material.roundedScale: Theme.radius
                                        implicitWidth: 30
                                        implicitHeight: 30
                                        enabled: inputField.text.trim() !== ""
                                        text: "\udb80\udf11"
                                        font.pixelSize: 16
                                        Material.foreground: win.accent
                                        onClicked: panelInput.send()
                                    }
                                }
                            }
                            Label {
                                objectName: "inputNote"
                                visible: text !== ""
                                Layout.fillWidth: true
                                Layout.leftMargin: 12
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                text: panelInput.input.note || ""
                                color: panelInput.input.error ? win.hues.red : win.ink
                                opacity: panelInput.input.error ? 1 : 0.6
                                font.pixelSize: 11
                            }
                        }

                        Button {
                            objectName: "panelAction"
                            visible: win.panelItem !== null && win.panelItem.action !== ""
                            Layout.alignment: Qt.AlignRight
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: Theme.radius
                            font.pixelSize: 12
                            font.capitalization: Font.MixedCase
                            text: win.panelItem !== null ? win.panelItem.action : ""
                            onClicked: Backend.activate(win.panelItem.id)
                        }
                    }

                    // The island's settings, in place of everything else.
                    ColumnLayout {
                        objectName: "settingsView"
                        visible: win.settingsOpen && !win.storeOpen && win.banner === null
                        Layout.fillWidth: true
                        Layout.bottomMargin: 6
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            ToolButton {
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: Theme.radius
                                implicitWidth: 34
                                implicitHeight: 34
                                text: win.rightToLeft ? "\u203a" : "\u2039"
                                font.pixelSize: 20
                                onClicked: win.closePanel()
                            }
                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: qsTr("Settings")
                                font.pixelSize: 14
                                font.bold: true
                            }
                        }

                        // One setting: the label and what it does, its switch.
                        // A group's title: a click opens it, closing the rest.
                        AbstractButton {
                            objectName: "group_appearance"
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            implicitHeight: 34
                            focusPolicy: Qt.NoFocus
                            readonly property bool open: win.openGroup === "appearance"
                            onClicked: { win.pinned = true; win.openGroup = open ? "" : "appearance" }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            contentItem: RowLayout {
                                Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: qsTr("Appearance")
                                    color: win.accent
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    font.capitalization: Font.AllUppercase
                                }
                                Label {
                                    text: "›"
                                    color: win.accent
                                    font.pixelSize: 18
                                    rotation: parent.parent.open ? 90 : 0
                                    Behavior on rotation { NumberAnimation { duration: 160 * win.motion } }
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: win.openGroup === "appearance"
                            spacing: parent.spacing
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Glass")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Frosted glass: the island lets what is behind it show through, blurred.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "glassSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.glass
                                    onToggled: { win.pinned = true; Settings.glass = checked }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Notch")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Black and joined to the edge of the screen, as a Mac's notch.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "notchSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.notch
                                    onToggled: { win.pinned = true; Settings.notch = checked }
                                }
                            }

                            RowLayout {
                                visible: Settings.notch
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Notch color")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("The notch's background.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: notchColor
                                    objectName: "notchColor"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 110
                                    font.pixelSize: 12
                                    readonly property var ids: ["", "pink", "peach", "yellow", "green", "blue", "lilac", "custom"]
                                    model: [qsTr("Black"), qsTr("Pink"), qsTr("Peach"), qsTr("Yellow"), qsTr("Green"), qsTr("Blue"), qsTr("Lilac"), qsTr("Custom")]
                                    currentIndex: Settings.notchColor.startsWith("#") ? ids.length - 1 : Math.max(0, ids.indexOf(Settings.notchColor))
                                    // Custom starts from the color shown, black from a slate.
                                    onActivated: index => Settings.notchColor = ids[index] !== "custom" ? ids[index]
                                        : Settings.notchColor === "" ? "#334155" : String(win.notchFill)
                                    onPressedChanged: if (pressed) win.pinned = true
                                    Connections {
                                        target: notchColor.popup
                                        function onOpened() { notchColor.popup.forceActiveFocus() }
                                    }
                                }
                            }

                            TextField {
                                objectName: "notchHex"
                                visible: Settings.notch && Settings.notchColor.startsWith("#")
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                Layout.rightMargin: 8
                                font.pixelSize: 13
                                maximumLength: 7
                                placeholderText: qsTr("Color as #rrggbb")
                                text: Settings.notchColor
                                onPressed: win.pinned = true
                                onTextEdited: if (/^#[0-9a-fA-F]{6}$/.test(text)) Settings.notchColor = text.toLowerCase()
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Accent border")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("The island's border in the theme's accent color.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "accentBorderSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.accentBorder
                                    onToggled: { win.pinned = true; Settings.accentBorder = checked }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Battery in the small island")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Shows the battery's icon beside the time while the island is closed.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "compactBatterySwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.compactBattery
                                    onToggled: { win.pinned = true; Settings.compactBattery = checked }
                                }
                            }
                        }

                        // A group's title: a click opens it, closing the rest.
                        AbstractButton {
                            objectName: "group_position"
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            implicitHeight: 34
                            focusPolicy: Qt.NoFocus
                            readonly property bool open: win.openGroup === "position"
                            onClicked: { win.pinned = true; win.openGroup = open ? "" : "position" }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            contentItem: RowLayout {
                                Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: qsTr("Position and visibility")
                                    color: win.accent
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    font.capitalization: Font.AllUppercase
                                }
                                Label {
                                    text: "›"
                                    color: win.accent
                                    font.pixelSize: 18
                                    rotation: parent.parent.open ? 90 : 0
                                    Behavior on rotation { NumberAnimation { duration: 160 * win.motion } }
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: win.openGroup === "position"
                            spacing: parent.spacing
                            // At the top of the screen, or at its foot.
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Position")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Where on the screen the island sits.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: position
                                    objectName: "position"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 130
                                    font.pixelSize: 12
                                    model: [qsTr("Top"), qsTr("Bottom")]
                                    currentIndex: Settings.bottom ? 1 : 0
                                    onActivated: index => Settings.bottom = index === 1
                                    onPressedChanged: if (pressed) win.pinned = true
                                    Connections {
                                        target: position.popup
                                        function onOpened() { position.popup.forceActiveFocus() }
                                    }
                                }
                            }

                            // On which screen, with more than one.
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Screen")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Which screen the island sits on.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: screenChoice
                                    objectName: "screen"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 130
                                    font.pixelSize: 12
                                    textRole: "text"
                                    valueRole: "value"
                                    // The screens now connected, and the one chosen if it isn't.
                                    model: {
                                        const list = [{ text: qsTr("Automatic"), value: "" }, { text: qsTr("Follow focus"), value: "focused" }]
                                        const names = Qt.application.screens.map(screen => screen.name)
                                        if (Settings.monitor !== "" && Settings.monitor !== "focused" && !names.includes(Settings.monitor))
                                            names.push(Settings.monitor)
                                        return list.concat(names.map(name => ({ text: name, value: name })))
                                    }
                                    currentIndex: Math.max(0, indexOfValue(Settings.monitor))
                                    onActivated: index => Settings.monitor = model[index].value
                                    onPressedChanged: if (pressed) win.pinned = true
                                    Connections {
                                        target: screenChoice.popup
                                        function onOpened() { screenChoice.popup.forceActiveFocus() }
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Hidden")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Nothing at the top of the screen until something changes, such as the charger or the volume, or the pointer reaches the top edge.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "hiddenSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.hidden
                                    onToggled: { win.pinned = true; Settings.hidden = checked }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                visible: Settings.hidden
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Edge pressure")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("How long the pointer has to press on the top edge before the hidden island comes down. Never: it comes down only for a change of status or a notification; only the plugins that show changes run, and the key binding opens it to bring it back.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: edgePressure
                                    objectName: "edgePressure"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 110
                                    font.pixelSize: 12
                                    readonly property list<int> milliseconds: [0, 200, 500, 1000, -1]
                                    model: [qsTr("None"), qsTr("Light"), qsTr("Medium"), qsTr("Firm"), qsTr("Never")]
                                    // A value set by hand in the file shows as the nearest choice.
                                    currentIndex: {
                                        let best = 0
                                        for (let i = 0; i < milliseconds.length; ++i)
                                            if (Math.abs(milliseconds[i] - Settings.edgePressure) < Math.abs(milliseconds[best] - Settings.edgePressure))
                                                best = i
                                        return best
                                    }
                                    onActivated: index => Settings.edgePressure = milliseconds[index]
                                    onPressedChanged: if (pressed) win.pinned = true
                                    Connections {
                                        target: edgePressure.popup
                                        function onOpened() { edgePressure.popup.forceActiveFocus() }
                                    }
                                }
                            }
                        }

                        // A group's title: a click opens it, closing the rest.
                        AbstractButton {
                            objectName: "group_alerts"
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            implicitHeight: 34
                            focusPolicy: Qt.NoFocus
                            readonly property bool open: win.openGroup === "alerts"
                            onClicked: { win.pinned = true; win.openGroup = open ? "" : "alerts" }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            contentItem: RowLayout {
                                Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: qsTr("Animation and alerts")
                                    color: win.accent
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    font.capitalization: Font.AllUppercase
                                }
                                Label {
                                    text: "›"
                                    color: win.accent
                                    font.pixelSize: 18
                                    rotation: parent.parent.open ? 90 : 0
                                    Behavior on rotation { NumberAnimation { duration: 160 * win.motion } }
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: win.openGroup === "alerts"
                            spacing: parent.spacing
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Icons only")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("A change of status, such as the charger or the volume, shows as a big icon, inside a ring when it has a meter.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "iconSplashSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.iconSplash
                                    onToggled: { win.pinned = true; Settings.iconSplash = checked }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Animation time")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("How long the island takes to grow, shrink and fade.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: animationTime
                                    objectName: "animationTime"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 110
                                    font.pixelSize: 12
                                    readonly property list<int> percents: [0, 50, 100, 150, 200]
                                    model: [qsTr("Off"), qsTr("Fast"), qsTr("Normal"), qsTr("Slow"), qsTr("Slower")]
                                    // A value set by hand in the file shows as the nearest choice.
                                    currentIndex: {
                                        let best = 0
                                        for (let i = 0; i < percents.length; ++i)
                                            if (Math.abs(percents[i] - Settings.animationTime) < Math.abs(percents[best] - Settings.animationTime))
                                                best = i
                                        return best
                                    }
                                    onActivated: index => Settings.animationTime = percents[index]
                                    onPressedChanged: if (pressed) win.pinned = true
                                    Connections {
                                        target: animationTime.popup
                                        function onOpened() { animationTime.popup.forceActiveFocus() }
                                    }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                Layout.topMargin: 6
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Alert time")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("How long an alert, such as a coding agent near its limit, stays beside the time before going back to its tile.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: alertTime
                                    objectName: "alertTime"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 110
                                    font.pixelSize: 12
                                    readonly property list<int> seconds: [5, 10, 30, 60, 300]
                                    model: seconds.map(value => value < 60
                                        ? qsTr("%Ln s", "", value)
                                        : qsTr("%Ln min", "", value / 60))
                                    // A value set by hand in the file shows as the nearest choice.
                                    currentIndex: {
                                        let best = 0
                                        for (let i = 0; i < seconds.length; ++i)
                                            if (Math.abs(seconds[i] - Settings.alertSeconds) < Math.abs(seconds[best] - Settings.alertSeconds))
                                                best = i
                                        return best
                                    }
                                    onActivated: index => Settings.alertSeconds = seconds[index]
                                    // Choosing keeps the island open, as a click on it does.
                                    onPressedChanged: if (pressed) win.pinned = true
                                    // The list takes the keyboard while open, so Escape and
                                    // the arrows reach it rather than nothing.
                                    Connections {
                                        target: alertTime.popup
                                        function onOpened() { alertTime.popup.forceActiveFocus() }
                                    }
                                }
                            }
                        }

                        // A group's title: a click opens it, closing the rest.
                        AbstractButton {
                            objectName: "group_agent"
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            Layout.rightMargin: 8
                            implicitHeight: 34
                            focusPolicy: Qt.NoFocus
                            readonly property bool open: win.openGroup === "agent"
                            onClicked: { win.pinned = true; win.openGroup = open ? "" : "agent" }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            contentItem: RowLayout {
                                Label {
                                    Layout.fillWidth: true
                                    textFormat: Text.PlainText
                                    text: qsTr("Agent")
                                    color: win.accent
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                    font.capitalization: Font.AllUppercase
                                }
                                Label {
                                    text: "›"
                                    color: win.accent
                                    font.pixelSize: 18
                                    rotation: parent.parent.open ? 90 : 0
                                    Behavior on rotation { NumberAnimation { duration: 160 * win.motion } }
                                }
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: win.openGroup === "agent"
                            spacing: parent.spacing
                            // Where what is said to the island (F9) goes.
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Review before sending")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("What you say after F9 goes to the field first, to fix and send with Enter.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "voiceReviewSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.voiceReview
                                    onToggled: { win.pinned = true; Settings.voiceReview = checked }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Answer the agent's questions here")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("When Claude Code asks you to choose, or for permission to run something, it comes up in the island. A question waits for you there (the link under the options gives it back to the terminal); a permission is asked in the terminal too, and whichever you answer first counts.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                Switch {
                                    objectName: "answerHereSwitch"
                                    focusPolicy: Qt.NoFocus
                                    checked: Settings.answerHere
                                    onToggled: { win.pinned = true; Settings.answerHere = checked }
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 8
                                spacing: 12
                                // The agents installed here, asked each time the
                                // settings open: one may have come or gone.
                                onVisibleChanged: if (visible) Voice.findAgents()
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Voice agent")
                                        font.pixelSize: 13
                                        font.bold: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: qsTr("Where what you say after F9 goes.")
                                        opacity: 0.6
                                        font.pixelSize: 12
                                    }
                                }
                                ComboBox {
                                    id: voiceAgent
                                    objectName: "voiceAgent"
                                    focusPolicy: Qt.NoFocus
                                    Material.roundedScale: Theme.radius
                                    implicitWidth: 110
                                    font.pixelSize: 12
                                    // The favorite first, then each installed one; one
                                    // chosen before but gone since still shows.
                                    readonly property var choices: {
                                        const list = [{ id: "", name: qsTr("Favorite") }].concat(Voice.agents)
                                        if (Settings.voiceAgent !== "" && !list.some(agent => agent.id === Settings.voiceAgent))
                                            list.push({ id: Settings.voiceAgent, name: Settings.voiceAgent })
                                        return list
                                    }
                                    model: choices.map(agent => agent.name)
                                    currentIndex: Math.max(0, choices.findIndex(agent => agent.id === Settings.voiceAgent))
                                    onActivated: index => Settings.voiceAgent = choices[index].id
                                    onPressedChanged: if (pressed) win.pinned = true
                                    Connections {
                                        target: voiceAgent.popup
                                        function onOpened() { voiceAgent.popup.forceActiveFocus() }
                                    }
                                }
                            }
                        }

                        // Off altogether: a second click confirms, as there is no
                        // switch left to undo it with.
                        Button {
                            id: turnOff
                            objectName: "turnOffButton"
                            property bool armed: false
                            Layout.fillWidth: true
                            Layout.topMargin: 8
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: Theme.radius
                            font.pixelSize: 13
                            font.capitalization: Font.MixedCase
                            text: "\u23FB  " + (armed ? qsTr("Click again to turn it off") : qsTr("Turn off the island"))
                            onVisibleChanged: armed = false
                            onClicked: {
                                win.pinned = true
                                if (armed) Settings.disabled = true
                                else armed = true
                            }
                            Timer { running: turnOff.armed; interval: 6000; onTriggered: turnOff.armed = false }
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: turnOff.armed
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: qsTr("No notifications from it while off. To bring it back, open Ilha in the app launcher or run ilha on.")
                            opacity: 0.6
                            font.pixelSize: 12
                        }

                        // The plugin store, under the settings.
                        Button {
                            objectName: "storeButton"
                            Layout.fillWidth: true
                            Layout.topMargin: 8
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: Theme.radius
                            font.pixelSize: 13
                            font.capitalization: Font.MixedCase
                            text: "\uDB81\uDCDC  " + qsTr("Plugin store")
                            onClicked: win.openStore()
                        }
                    }

                    // The plugin store: what is installed, to remove; what isn't, to install.
                    ColumnLayout {
                        id: storeView
                        objectName: "storeView"
                        visible: win.storeOpen && win.banner === null
                        Layout.fillWidth: true
                        Layout.bottomMargin: 6
                        spacing: 4

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            ToolButton {
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: Theme.radius
                                implicitWidth: 34
                                implicitHeight: 34
                                text: win.rightToLeft ? "\u203a" : "\u2039"
                                font.pixelSize: 20
                                onClicked: win.storeOpen = false
                            }
                            Label {
                                Layout.fillWidth: true
                                textFormat: Text.PlainText
                                text: "\uDB81\uDCDC  " + qsTr("Plugin store")
                                font.pixelSize: 14
                                font.bold: true
                            }
                            BusyIndicator {
                                visible: Store.loading || Store.busy !== ""
                                running: visible
                                implicitWidth: 24
                                implicitHeight: 24
                            }
                        }

                        Label {
                            objectName: "storeProblem"
                            visible: text !== ""
                            Layout.fillWidth: true
                            Layout.leftMargin: 8
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: ({
                                offline: qsTr("Couldn't reach the store, so only the plugins built into the island are listed."),
                                download: qsTr("Couldn't download the plugin."),
                                mismatch: qsTr("The download isn't what the store lists, so it wasn't installed."),
                                write: qsTr("Couldn't write to the plugins folder."),
                                remove: qsTr("Couldn't move the plugin to the trash.")
                            })[Store.problem] || ""
                            color: Store.problem === "offline" ? win.ink : win.hues.red
                            opacity: Store.problem === "offline" ? 0.6 : 1
                            font.pixelSize: 12
                        }

                        Repeater {
                            model: [
                                { title: qsTr("Installed"), entries: Store.installed, installed: true },
                                { title: qsTr("Available"), entries: Store.available, installed: false }
                            ]
                            delegate: ColumnLayout {
                                id: section
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 0

                                Label {
                                    Layout.leftMargin: 8
                                    Layout.topMargin: 8
                                    Layout.bottomMargin: 2
                                    textFormat: Text.PlainText
                                    text: section.modelData.title
                                    opacity: 0.6
                                    font.pixelSize: 11
                                    font.bold: true
                                    font.capitalization: Font.AllUppercase
                                }
                                Label {
                                    visible: section.modelData.entries.length === 0
                                    Layout.leftMargin: 8
                                    textFormat: Text.PlainText
                                    text: section.modelData.installed ? qsTr("No plugins installed") : qsTr("Everything is installed")
                                    opacity: 0.5
                                    font.pixelSize: 12
                                }
                                Repeater {
                                    model: section.modelData.entries
                                    delegate: RowLayout {
                                        id: entry
                                        required property var modelData
                                        objectName: "storeEntry"
                                        Layout.fillWidth: true
                                        Layout.leftMargin: 8
                                        spacing: 10
                                        readonly property string name: win.localized(modelData.name, Translator.language)
                                        Label {
                                            Layout.preferredWidth: 22
                                            horizontalAlignment: Text.AlignHCenter
                                            textFormat: Text.PlainText
                                            text: entry.modelData.icon || "\uf12e"
                                            color: win.accent
                                            font.pixelSize: 16
                                        }
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            spacing: 0
                                            Label {
                                                Layout.fillWidth: true
                                                elide: Text.ElideRight
                                                textFormat: Text.PlainText
                                                text: entry.name || entry.modelData.id
                                                font.pixelSize: 13
                                                font.bold: true
                                            }
                                            Label {
                                                Layout.fillWidth: true
                                                visible: text !== ""
                                                elide: Text.ElideRight
                                                textFormat: Text.PlainText
                                                text: win.localized(entry.modelData.description, Translator.language)
                                                opacity: 0.6
                                                font.pixelSize: 11
                                            }
                                        }
                                        Button {
                                            objectName: section.modelData.installed ? "removeButton" : "installButton"
                                            flat: true
                                            focusPolicy: Qt.NoFocus
                                            enabled: Store.busy === ""
                                            Material.roundedScale: Theme.radius
                                            Material.foreground: section.modelData.installed ? win.hues.red : win.accent
                                            font.pixelSize: 12
                                            font.capitalization: Font.MixedCase
                                            text: section.modelData.installed ? qsTr("Remove")
                                                : Store.busy === entry.modelData.id ? qsTr("Installing…") : qsTr("Install")
                                            onClicked: section.modelData.installed ? Store.remove(entry.modelData.id)
                                                                                   : Store.install(entry.modelData.id)
                                        }
                                    }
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
                        visible: tiles.visible || win.switches.length > 0 && win.banner === null && win.overview
                        Layout.fillWidth: true
                        Layout.leftMargin: 4
                        Layout.rightMargin: 4
                        Layout.topMargin: 2
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: chosen === null ? " "
                            : win.headline(chosen) + "  ·  " + (chosen.error !== "" ? chosen.errorDetail : (chosen.detail || chosen.name))
                        color: win.ink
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
                            text: qsTr("Add an executable to %1. Press O to open the folder.").arg(Backend.pluginDirectory)
                            color: win.ink
                            opacity: 0.6
                            font.pixelSize: 12
                        }
                    }

                    // Do Not Disturb, and clearing the notifications.
                    RowLayout {
                        objectName: "footer"
                        visible: win.banner === null && win.overview
                        Layout.fillWidth: true
                        Layout.topMargin: 4
                        spacing: 8

                        Button {
                            objectName: "dndButton"
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: Theme.radius
                            text: (Notifications.doNotDisturb ? "  " : "  ") + qsTr("Do Not Disturb")
                            font.pixelSize: 12
                            font.capitalization: Font.MixedCase
                            Material.foreground: Notifications.doNotDisturb ? win.accent : win.ink
                            onClicked: Notifications.doNotDisturb = !Notifications.doNotDisturb
                        }
                        Item { Layout.fillWidth: true }
                        ToolButton {
                            objectName: "settingsButton"
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: Theme.radius
                            implicitWidth: 36
                            implicitHeight: 36
                            text: "\uf013"
                            font.pixelSize: 14
                            opacity: 0.7
                            // Settings are worked with, not glanced at: it stays open
                            // until Escape or a click elsewhere, not just while pointed at.
                            onClicked: { win.pinned = true; win.panelId = ""; win.settingsOpen = true }
                            ToolTip.visible: hovered
                            ToolTip.delay: 600
                            ToolTip.text: qsTr("Settings")
                        }
                        Button {
                            objectName: "clearButton"
                            visible: win.notes.length > 0
                            flat: true
                            focusPolicy: Qt.NoFocus
                            Material.roundedScale: Theme.radius
                            text: qsTr("Clear all")
                            font.pixelSize: 12
                            font.capitalization: Font.MixedCase
                            onClicked: Notifications.dismissAll()
                        }
                    }
                }
            }
        }
    }

    // A group: two or more notifications from one app as one line, its
    // newest, how many, and a chevron; a click opens it, or closes it.
    Component {
        id: groupRow

        Rectangle {
            id: group
            property var data_: ({})
            property var group_: ({ notes: [], app: "", open: false })
            property int index_: 0
            objectName: "noteGroup"
            implicitHeight: groupLayout.implicitHeight + 8
            radius: Math.min(6, Theme.radius)
            color: index_ === win.selected ? win.hoverFill : "transparent"
            border.width: index_ === win.selected ? Theme.shell.hoverBorderWidth : 0
            border.color: win.hoverBorder

            HoverHandler {
                onHoveredChanged: if (hovered) { win.selected = group.index_; win.byKeyboard = false }
            }
            TapHandler {
                onTapped: {
                    win.selected = group.index_
                    win.pinned = true
                    win.toggleApp(group.group_.app)
                }
            }

            RowLayout {
                id: groupLayout
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 4
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 8

                Item {
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    Image {
                        id: groupPicture
                        anchors.fill: parent
                        visible: status === Image.Ready
                        source: group.data_.icon || ""
                        sourceSize: Qt.size(36, 36)
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                    }
                    Label {
                        objectName: "groupGlyph"
                        anchors.centerIn: parent
                        visible: !groupPicture.visible
                        textFormat: Text.PlainText
                        text: group.data_.glyph || "\uf0f3"
                        color: win.accent
                        font.pixelSize: 14
                    }
                }
                Label {
                    textFormat: Text.PlainText
                    text: group.group_.app
                    font.pixelSize: 12
                    font.bold: true
                }
                // How many: a small pill.
                Rectangle {
                    objectName: "groupCount"
                    implicitWidth: Math.max(18, count.implicitWidth + 10)
                    implicitHeight: 16
                    radius: 8
                    color: win.accent
                    Label {
                        id: count
                        anchors.centerIn: parent
                        textFormat: Text.PlainText
                        text: String(group.group_.notes.length)
                        color: win.accentForeground
                        font.pixelSize: 10
                        font.bold: true
                    }
                }
                Label {
                    Layout.fillWidth: true
                    visible: !group.group_.open
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: group.data_.summary || ""
                    opacity: 0.7
                    font.pixelSize: 12
                }
                Item { Layout.fillWidth: true; visible: group.group_.open }
                Label {
                    textFormat: Text.PlainText
                    text: group.group_.open ? "\uf077" : "\uf078"
                    opacity: 0.6
                    font.pixelSize: 10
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
            // One line until the pointer rests on it, or the arrows choose it;
            // a critical one is always whole, and so is one just arrived: the
            // island grows to show what it is.
            readonly property bool open: data_.critical === true || win.banner !== null || noteHover.hovered
                || (index_ === win.selected && win.byKeyboard)
            implicitHeight: noteLayout.implicitHeight + (open ? 16 : 8)
            // It eases between one line and whole as it opens and closes; not
            // as it is first laid out, as when a second notification takes a
            // banner's place, or it would grow from nothing, cut off.
            property bool toggled: false
            onOpenChanged: toggled = true
            Behavior on implicitHeight {
                enabled: note.toggled
                NumberAnimation { duration: 150 * win.motion; easing.type: Easing.OutCubic }
            }
            clip: true
            radius: Math.min(6, Theme.radius)
            color: index_ === win.selected ? win.hoverFill : "transparent"
            border.width: data_.critical ? 1 : index_ === win.selected ? Theme.shell.hoverBorderWidth : 0
            border.color: data_.critical ? win.hues.red : win.hoverBorder

            HoverHandler {
                id: noteHover
                onHoveredChanged: if (hovered) { win.selected = note.index_; win.byKeyboard = false }
            }
            TapHandler { onTapped: Notifications.activate(note.data_.id) }

            RowLayout {
                id: noteLayout
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: note.open ? 8 : 4
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: note.open ? 12 : 8

                Item {
                    Layout.alignment: Qt.AlignTop
                    Layout.preferredWidth: note.open ? 32 : 18
                    Layout.preferredHeight: note.open ? 32 : 18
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
                        color: note.data_.critical ? win.hues.red : win.accent
                        font.pixelSize: note.open ? 20 : 14
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            visible: note.open
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: note.data_.appName || ""
                            opacity: 0.6
                            font.pixelSize: 11
                        }
                        // Closed: the title, and as much of the body as fits.
                        Label {
                            objectName: "noteLine"
                            visible: !note.open
                            Layout.maximumWidth: Math.max(80, noteLayout.width * 0.55)
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: note.data_.summary || note.data_.appName || ""
                            font.pixelSize: 12
                            font.bold: true
                        }
                        Label {
                            visible: !note.open
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: (note.data_.body || "").replace(/\s+/g, " ")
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
                            TapHandler { onTapped: Notifications.dismiss(note.data_.id) }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: note.open && text !== ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: note.data_.summary || ""
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: note.open && text !== ""
                        wrapMode: Text.Wrap
                        maximumLineCount: 12
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: note.data_.body || ""
                        opacity: 0.8
                        font.pixelSize: 12
                    }
                    Flow {
                        Layout.fillWidth: true
                        visible: note.open && (note.data_.buttons || []).length > 0
                        spacing: 6
                        Repeater {
                            model: note.data_.buttons || []
                            delegate: Button {
                                required property var modelData
                                required property int index
                                flat: true
                                focusPolicy: Qt.NoFocus
                                Material.roundedScale: Theme.radius
                                font.pixelSize: 12
                                font.capitalization: Font.MixedCase
                                text: modelData
                                onClicked: Notifications.press(note.data_.id, index)
                            }
                        }
                    }
                }
            }
        }
    }

    // A month: the days of the week as the locale starts them, today ringed,
    // and a dot under each day the plugin marked.
    Component {
        id: monthPanel

        ColumnLayout {
            id: month
            property var item_: ({})
            objectName: "month"
            spacing: 4

            // "Today" moves on at midnight even if nothing else changes.
            property date now: new Date()
            Timer { interval: 60000; running: true; repeat: true; onTriggered: month.now = new Date() }

            readonly property date first: new Date(now.getFullYear(), now.getMonth() + win.monthOffset, 1)
            readonly property var marks: (item_ && item_.panel && item_.panel.marks) || []
            // How many days of the month before sit in front of the 1st.
            readonly property int lead: (first.getDay() - Qt.locale().firstDayOfWeek % 7 + 7) % 7
            readonly property int days: new Date(first.getFullYear(), first.getMonth() + 1, 0).getDate()

            // The language is an argument only so a switch writes them again.
            function title(first: date, language: string): string {
                const name = Qt.locale().standaloneMonthName(first.getMonth(), Locale.LongFormat)
                return name.charAt(0).toLocaleUpperCase() + name.slice(1) + " " + first.getFullYear()
            }
            function weekday(column: int, language: string): string {
                return Qt.locale().dayName((Qt.locale().firstDayOfWeek + column) % 7, Locale.NarrowFormat)
            }
            function key(day: date): string {
                return day.getFullYear() + "-" + String(day.getMonth() + 1).padStart(2, "0")
                    + "-" + String(day.getDate()).padStart(2, "0")
            }

            RowLayout {
                Layout.fillWidth: true
                ToolButton {
                    objectName: "previousMonth"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Theme.radius
                    implicitWidth: 34
                    implicitHeight: 30
                    text: win.rightToLeft ? "›" : "‹"
                    onClicked: win.monthOffset -= 1
                }
                Label {
                    objectName: "monthName"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    textFormat: Text.PlainText
                    text: month.title(month.first, Translator.language)
                    font.pixelSize: 13
                    font.bold: true
                    // Clicking the month's name comes back to this one.
                    TapHandler { onTapped: win.monthOffset = 0 }
                }
                ToolButton {
                    objectName: "nextMonth"
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: Theme.radius
                    implicitWidth: 34
                    implicitHeight: 30
                    text: win.rightToLeft ? "‹" : "›"
                    onClicked: win.monthOffset += 1
                }
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 7
                rowSpacing: 2
                columnSpacing: 2

                Repeater {
                    model: 7
                    delegate: Label {
                        required property int index
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        horizontalAlignment: Text.AlignHCenter
                        textFormat: Text.PlainText
                        text: month.weekday(index, Translator.language)
                        opacity: 0.5
                        font.pixelSize: 11
                    }
                }
                Repeater {
                    model: 42
                    delegate: Item {
                        id: cell
                        required property int index
                        readonly property date day: new Date(month.first.getFullYear(), month.first.getMonth(),
                                                             1 - month.lead + index)
                        readonly property bool inMonth: day.getMonth() === month.first.getMonth()
                        readonly property bool today: month.key(day) === month.key(month.now)
                        // The sixth week only when the month reaches it.
                        visible: index < 35 || month.lead + month.days > 35
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 30

                        readonly property bool chosen: month.key(day) === win.monthDay
                        objectName: "monthDay"

                        Rectangle {
                            anchors.centerIn: parent
                            width: 28
                            height: 28
                            radius: 14
                            color: cell.today ? win.accent : dayHover.hovered ? win.hoverFill : "transparent"
                            border.color: win.accent
                            border.width: cell.chosen && !cell.today ? 1.5 : 0
                        }
                        HoverHandler { id: dayHover; cursorShape: Qt.PointingHandCursor }
                        // A day shows its own events under the month; the
                        // same day again goes back to the ones ahead.
                        TapHandler {
                            onTapped: {
                                const key = month.key(cell.day)
                                win.monthDay = win.monthDay === key ? "" : key
                            }
                        }
                        Label {
                            anchors.centerIn: parent
                            textFormat: Text.PlainText
                            text: cell.day.getDate().toLocaleString(Qt.locale(), 'f', 0)
                            color: cell.today ? win.accentForeground : win.ink
                            opacity: cell.inMonth ? 1 : 0.3
                            font.pixelSize: 12
                            font.bold: cell.today
                        }
                        Rectangle {
                            objectName: "monthMark"
                            visible: month.marks.indexOf(month.key(cell.day)) >= 0
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 1
                            width: 4
                            height: 4
                            radius: 2
                            color: cell.today ? win.accentForeground : win.accent
                            opacity: cell.inMonth ? 1 : 0.4
                        }
                    }
                }
            }
        }
    }

    // Rows a plugin lists: the next events, the days ahead, each limit.
    Component {
        id: rowsPanel

        ColumnLayout {
            id: rowsBody
            property var item_: ({})
            // Under a month, the day chosen: its own rows, under its name.
            property string day_: ""
            readonly property var rows: day_ !== ""
                ? ((item_ && item_.panel && item_.panel.days && item_.panel.days[day_]) || [])
                : ((item_ && item_.panel && item_.panel.rows) || [])
            objectName: "rows"
            spacing: 2

            function dayName(key: string, language: string): string {
                const parts = key.split("-")
                const day = new Date(Number(parts[0]), Number(parts[1]) - 1, Number(parts[2]))
                const name = day.toLocaleDateString(Qt.locale(), "dddd, d MMMM")
                return name.charAt(0).toLocaleUpperCase() + name.slice(1)
            }

            Label {
                objectName: "dayName"
                visible: rowsBody.day_ !== ""
                Layout.fillWidth: true
                Layout.topMargin: 6
                Layout.leftMargin: 8
                textFormat: Text.PlainText
                text: rowsBody.day_ !== "" ? rowsBody.dayName(rowsBody.day_, Translator.language) : ""
                font.pixelSize: 12
                font.bold: true
                opacity: 0.7
            }
            Label {
                objectName: "dayEmpty"
                visible: rowsBody.day_ !== "" && rowsBody.rows.length === 0
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.bottomMargin: 6
                textFormat: Text.PlainText
                text: qsTr("Nothing on this day")
                opacity: 0.5
                font.pixelSize: 12
            }

            Repeater {
                model: rowsBody.rows
                delegate: Rectangle {
                    id: panelRow
                    objectName: "panelRow"
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    implicitHeight: rowLayout.implicitHeight + 12
                    radius: Math.min(6, Theme.radius)
                    color: modelData.clickable && rowHover.hovered ? win.hoverFill : "transparent"

                    HoverHandler {
                        id: rowHover
                        cursorShape: panelRow.modelData.clickable ? Qt.PointingHandCursor : Qt.ArrowCursor
                    }
                    TapHandler {
                        enabled: panelRow.modelData.clickable
                        onTapped: rowsBody.day_ !== ""
                            ? Backend.activateDayRow(rowsBody.item_.id, rowsBody.day_, panelRow.index)
                            : Backend.activateRow(rowsBody.item_.id, panelRow.index)
                    }

                    RowLayout {
                        id: rowLayout
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 10
                        Label {
                            Layout.preferredWidth: 22
                            horizontalAlignment: Text.AlignHCenter
                            textFormat: Text.PlainText
                            text: panelRow.modelData.icon
                            color: win.accent
                            font.pixelSize: 16
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                text: panelRow.modelData.text
                                font.pixelSize: 13
                                font.bold: true
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: text !== ""
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                text: panelRow.modelData.detail
                                opacity: 0.6
                                font.pixelSize: 11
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
            color: win.paint
            border.color: win.edge
            border.width: Math.max(1, Theme.shell.borderWidth)
            radius: Theme.radius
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
                    { keys: "← →", action: qsTr("On the music card: go back, or skip") },
                    { keys: "Enter", action: qsTr("Click the chosen one, or open a group") },
                    { keys: "Delete", action: qsTr("Dismiss the chosen notification, or a group") },
                    { keys: "C", action: qsTr("Clear all notifications") },
                    { keys: "D", action: qsTr("Turn Do Not Disturb on or off") },
                    { keys: "Esc", action: qsTr("Close the island") },
                    { keys: "O", action: qsTr("Open the plugins folder") },
                    { keys: "R", action: qsTr("Restart the plugins") },
                    { keys: "S", action: qsTr("Open the settings") },
                    { keys: "P", action: qsTr("Open the plugin store") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 20

                    Label {
                        Layout.preferredWidth: 60
                        text: modelData.keys
                        color: win.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
