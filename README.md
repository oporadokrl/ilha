# Ilha

A dynamic island for the Omarchy desktop: a capsule at the top of the screen, under the bar, showing the status of the plugins you add to it. It shows what matters most and opens into the whole list when you point at it.

![The island, small](docs/compact.png)

![The island, open](docs/open.png)

It follows the Omarchy theme and language live, and sits on the desktop as an overlay: it takes the pointer only where it is drawn, and the keyboard only once clicked.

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

Plugins should wait on events rather than poll: `pactl subscribe`, `upower --monitor`, `nmcli monitor`, `playerctl --follow`, `dbus-monitor`. Each runs in its own process group, which is stopped with the island.

The first run puts four examples in the folder: `clock`; `volume` (shown for two seconds whenever it changes; click to mute); `battery` (in front when the charger goes in or out, urgent when nearly empty); and `music`, what any MPRIS player (Spotify, a browser, VLC, mpv with mpv-mpris) is playing, in front for a moment on a new track, at the back while paused; click to play or pause. It talks to the players over D-Bus with `dbus-monitor`, `busctl`, and `jq`, so it needs no `playerctl`.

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
| ↑ ↓     | Choose a plugin |
| Enter   | Click the chosen plugin |
| Esc     | Close the island |
| O       | Open the plugins folder |
| R       | Restart the plugins |
| ?       | Show or hide the shortcuts |
| Q       | Quit |

## Starting it with the desktop

Add it to `~/.config/hypr/autostart.conf`:

```
exec-once = ilha
```

## Building

Needs Qt 6 (base, declarative, wayland, svg), `layer-shell-qt`, and CMake.

```sh
bin/build                               # build into build/
bin/test                                # build, then run the tests offscreen
cmake --install build --prefix ~/.local # put it in the app launcher
```

## License

MIT
