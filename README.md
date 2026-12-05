# Ilha

A dynamic island for the Omarchy desktop: a capsule at the top of the screen, under the bar, showing the status of the plugins you add to it. It shows what matters most and opens into the whole list when you point at it.

![The island, small](docs/compact.png)

![The island, open](docs/open.png)

It follows the Omarchy theme and language live, and sits over the middle of the bar as an overlay: it takes the pointer only where it is drawn, and the keyboard only while opened on purpose (a click, Space, or `ilha notify toggle`), so a pointer passing over the bar never takes the keyboard from the window being typed in.

Closed, the island shows the time and nothing else, unless something is happening: music playing, an event about to start, something urgent, or a plugin that just asked to be seen shows beside it. A dot means there are notifications (grey while Do Not Disturb holds them back). The battery's icon can sit on the other side: turn it on in the settings (the gear at the foot of the open island, or S), kept in `~/.config/ilha/settings.json`.

## Notifications

Ilha is also the desktop's notification daemon (`org.freedesktop.Notifications`). A notification opens the island as a banner for five seconds (or the time it asks for; critical ones until dismissed), then stays in the island's list until it is clicked or dismissed. One that sets its own time, or is transient, goes when its time is up. Do Not Disturb keeps the banners away, except critical ones, and survives a restart.

Clicking a notification runs its default action, or else focuses the app that sent it; its buttons are its actions. Omarchy's own hints are honoured as Omarchy's daemon honours them: `omarchy-glyph` for the icon, `omarchy-exec-argv` for the click and `omarchy-actions` for buttons that run commands, held to the same checks (an argv of plain strings, run without a shell, never a program that starts with `-`). Pictures come as pixels (`image-data`), a local file, or a theme icon; files under `/proc`, `/sys`, `/dev`, and `/run` are refused, and the body is always shown as plain text.

While Omarchy's own daemon (`omarchy.notifications`) is running it has the name; Ilha waits in the bus's queue and takes over the moment it is disabled:

```sh
ilha notify act           # click the newest, or dismiss it
ilha notify dismiss       # dismiss the newest
ilha notify dismiss-all
ilha notify toggle        # open or close the island
ilha dnd [on|off|toggle|status]
```

## Plugins

A plugin is any executable in `~/.config/ilha/plugins/`, in any language. The island runs it for as long as it is running itself, and the plugin prints one line on stdout whenever its status changes:

```json
{"icon": "", "text": "Clair de Lune", "detail": "Debussy", "progress": 0.42}
```

| Field      | Meaning |
|------------|---------|
| `text`     | What the island shows. Empty, or an empty line, hides the plugin. |
| `icon`     | A glyph; Nerd Font icons work. |
| `detail`   | A second line, shown when the island is open. |
| `progress` | 0 to 1: a bar under the text. |
| `color`    | A theme color (`red`, `green`, …) or `#rrggbb` for the icon. |
| `urgent`   | Always in front, outlined in red. |
| `priority` | Higher goes in front; the clock sits at -10. |
| `flash`    | In front for a moment (`true` for 3 seconds, or a number of seconds), then back in its place. |
| `timeout`  | Gone after this many seconds, and in front until then, like a volume change. |

A line that isn't JSON is shown as plain text. Clicking a plugin, or Enter on it, writes `click` to its stdin. A bash plugin that reads clicks in a loop sent to the background has to hand it stdin by name (`exec 3<&0` … `done <&3 &`): bash gives a background job `/dev/null` otherwise. The folder is watched: a plugin added, edited, or deleted is started, restarted, or stopped at once. A plugin that exits with an error is shown with the last line it wrote to stderr; one that exits cleanly keeps what it last said.

A line can carry a panel that opens in the island when its tile is clicked, instead of the click going to the plugin: `"panel": "month"` is a month calendar (with a dot on each day listed in `"marks"`, as `YYYY-MM-DD`), and `"panel": [{"icon", "text", "detail", "click"}, ...]` lists up to twelve rows; a row with `"click": true` writes `click N` (counting from 0) to the plugin. `"action"` names a button at the foot of the panel that writes `click`. The examples use them: `clock` shows the month with the calendar's events marked and the next ones under it (`"rows"` beside `"panel": "month"`), `weather` five days, `agents` every limit.

`"splash": true` (or a number of seconds, up to 15) takes the whole island for a moment, big, as a phone shows its charger: `battery` does it when the charger goes in. As an object, `{"icon", "text", "detail", "color", "seconds"}`, it shows that in place of the plugin's own, which the tile keeps: `battery` shows an unplugged plug when the charger comes out. A click opens the island and ends it; a notification goes first.

Notifications show as one line, the title and as much of the body as fits, and open in full while the pointer rests on one or the arrows choose it; a critical one is always whole.

A line with `"switch": true` is a control rather than a status: it shows as a small round button under the tiles, lit while `"on": true`, never comes to the front, and appears in the small island only while on. Its click is the plugin's to act on, as any other.

Plugins should wait on events rather than poll: `pactl subscribe`, `upower --monitor`, `nmcli monitor`, `playerctl --follow`, `dbus-monitor`, `inotifywait` on the files a state lives in. Each runs in its own process group, which is stopped with the island. Two examples have nothing to wait on and check on a schedule: `weather`, and the night light, recording and passwordless parts of `indicators` (every five seconds).

The first run puts the examples in the folder. For the middle of Omarchy's bar: `clock` (the date and time, always in the small island; click it for the month with the next events from `omarchy-calendar-sync` under it), `calendar` (only while an event is about to start or on: counting down from 15 minutes before, then how much has gone; its reminders as notifications; click to join), `weather` (where Omarchy's weather is set, from Open-Meteo, every 30 minutes), `update` (when `omarchy-update-available` says so; click to update), `indicators` (night light, reminders, screen recording, passwordless sudo or login), `stay-awake` (a switch to keep the computer awake), and `agents` (the coding-agent usage limit nearest its end, which also runs `omarchy-agent-usage-update` as the Agents panel does). And four more: `clock`; `volume` (shown for two seconds whenever it changes; click to mute); `battery` (in front when the charger goes in or out, urgent when nearly empty); and `music`, what any MPRIS player (Spotify, a browser, VLC, mpv with mpv-mpris) is playing, in front for a moment on a new track, at the back while paused; click to play or pause. It talks to the players over D-Bus with `dbus-monitor`, `busctl`, and `jq`, so it needs no `playerctl`.

### From outside a plugin

Any script can show a one-off status:

```sh
ilha push build '{"icon": "", "text": "Build passed", "timeout": 5}'
ilha push build   # clears it
```

It exits 1 when the island isn't running. Launching `ilha` again opens the running island.

## Shortcuts

Once the island is clicked:

| Key     | Action |
|---------|--------|
| Space   | Open or close the island |
| ← → ↑ ↓ | Choose a notification or plugin tile |
| Enter   | Click the chosen one |
| Delete  | Dismiss the chosen notification |
| C       | Clear all notifications |
| S       | Open the settings |
| D       | Turn Do Not Disturb on or off |
| Esc     | Close the island |
| O       | Open the plugins folder |
| R       | Restart the plugins |
| ?       | Show or hide the shortcuts |
| Q       | Quit |

## In place of the middle of the bar

To have the island take over the middle of Omarchy's bar and its notifications:

- empty `centerBegin`, `center`, and `centerEnd` in `bar.layout` of `~/.config/omarchy/shell.json`, and add `omarchy.notifications`, `omarchy.agents`, and `omarchy.weather` (and a calendar plugin, if any) to `disabledPlugins`, then `omarchy restart shell`;
- start it with the desktop, in `~/.config/hypr/autostart.lua`: `o.launch_on_start("ilha")`;
- let D-Bus start it for the first notification, with `~/.local/share/dbus-1/services/org.freedesktop.Notifications.service` (`Name=org.freedesktop.Notifications`, `Exec=` the path to `ilha`);
- point the notification keys at it in `~/.config/hypr/bindings.lua`, for example `o.rebind("SUPER + comma", "Click or dismiss the last notification", "ilha notify act")`.

## Building

Needs Qt 6 (base, declarative, wayland, svg, dbus), `layer-shell-qt`, and CMake. The examples use `jq`, `inotifywait` (inotify-tools), and `curl`.

```sh
bin/build                               # build into build/
bin/test                                # build, then run the tests offscreen
cmake --install build --prefix ~/.local # put it in the app launcher
```

## License

MIT
