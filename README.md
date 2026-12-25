# Ilha

A dynamic island for the [Omarchy](https://omarchy.org) desktop. *Ilha* is Portuguese for island.

A small capsule over the middle of the bar shows the time and whatever is happening right now. Point at it, or click it, and it opens into tiles for every plugin, with your notifications above them. Plug in the charger and it grows for a moment, the way a phone does.

<p align="center">
  <img src="docs/compact.png" alt="The closed island: the song playing, beside the time">
</p>

<p align="center">
  <img src="docs/open.png" alt="The open island: plugin tiles, switches, and the song playing on a card with its cover, a time bar and its buttons" width="420">
  <img src="docs/month.png" alt="The clock's panel: the month, with the next events under it" width="420">
</p>

<p align="center">
  <img src="docs/notes-closed.png" alt="Three notifications from Signal as one line, with how many, above one from Mail" width="420">
  <img src="docs/notes-open.png" alt="The Signal group opened: each of its three notifications under its line" width="420">
</p>

<p align="center">
  <img src="docs/agents.png" alt="The agents' panel: every usage limit, the default agent's first, then the agents installed, the default starred" width="420">
  <img src="docs/timer.png" alt="The timer's panel: 1, 5, 10 or 25 minutes, or the stopwatch" width="420">
</p>

<p align="center">
  <img src="docs/splash.png" alt="The charger going in: the island grows, big and green">
</p>

<p align="center">
  <img src="docs/icon-splash.png" alt="Icons only: the charger as a big icon inside a ring, and Bluetooth as a big icon alone">
</p>

- **Plugins in any language.** A plugin is an executable that prints a line of JSON whenever its status changes. Ilha comes with a clock, calendar, weather, battery, volume, brightness, music, coding-agent limits, a timer and stopwatch, system updates, and Omarchy's indicators, and its store has the system's load and temperatures, and switches for Wi-Fi, Bluetooth, the microphone, the night light and screen recording.
- **The desktop's notification center.** Ilha is a full `org.freedesktop.Notifications` daemon. Notifications arrive in full, the island growing to show them, then wait one line each, opening in full under the pointer, with their pictures, actions, and Do Not Disturb; several from one app are one line until opened.
- **Panels.** Clicking a tile can open a panel instead of a click: the clock shows the month with your events under it, a day clicked lists its own, and a bar under it adds one in plain words ("dentista sexta às 15h"), the weather the next five days, the agents every limit and a choice of default agent, the timer its lengths.
- **A player.** The song playing is a card with its cover, a bar to click to go anywhere in it, and buttons to go back, play or pause, and skip; the wheel over the closed island turns the volume, or skips while a song plays.
- **Live activities.** A timer, the stopwatch, or a screen recording counts beside the time in the closed island; the charger, the volume, the brightness, and switches such as Bluetooth, Wi-Fi and the microphone go big for a moment, as a phone's island does.
- **Your coding agent at hand.** Speak a prompt (F9) or write it in the island (Shift+F9), to the favorite agent or one you choose, and see when Claude Code finishes or needs you.
- **Made for Omarchy.** It follows the theme (light or dark) and the language live, and draws as Omarchy's shell does: the notification surface and border from the theme's `shell.toml` (and yours in `~/.config/omarchy/shell.toml`), its controls' fills, and Hyprland's rounding, and handles Omarchy's own notification hints the way Omarchy does.
- **Out of the way.** It takes the pointer only where it is drawn. It takes the keyboard only when you open it on purpose, so a pointer passing over the bar never steals the keyboard from the window you are typing in.

## Install

Ilha needs Qt 6 (base, declarative, wayland, svg, dbus, multimedia), `layer-shell-qt`, and CMake. The example plugins use `jq`, `inotifywait` (from inotify-tools), and `curl`, and the brightness plugin `brightnessctl`. Speaking to the agent uses PipeWire (with `wpctl` and `pactl`) and whisper.cpp ([below](#speaking-to-the-agent)).

```sh
git clone https://github.com/oporadokrl/ilha
cd ilha
bin/build                                # build into build/
bin/test                                 # run the tests offscreen
cmake --install build --prefix ~/.local  # install it, with its launcher entry
```

The first run creates `~/.config/ilha/plugins/` and puts the example plugins in it.

### Without compiling

- **Arch / AUR**: `packaging/PKGBUILD` builds the tagged release into a package (`cd packaging && makepkg -si`). It needs the same Qt packages as above and lists the rest as optional dependencies.
- **A build to unpack**: the release workflow (`.github/workflows/release.yml`) builds each tagged release on Arch, runs the tests, and attaches `ilha-<version>-x86_64-linux.tar.gz` (with its `.sha256`) to the release: unpack it, and copy its `bin` and `share` into `~/.local`. It still needs Qt 6 and `layer-shell-qt` installed; it is built against Arch's.

The hook for Claude Code ([below](#when-the-agent-finishes-or-needs-you)) is installed with it, in `share/ilha/hooks/claude-code`, to be copied to `~/.config/ilha/hooks/`.

### Over the middle of Omarchy's bar

To have the island take the place of the bar's middle and of Omarchy's notifications:

1. In `~/.config/omarchy/shell.json`, empty `centerBegin`, `center`, and `centerEnd` in `bar.layout`. Add `omarchy.notifications`, `omarchy.agents`, and `omarchy.weather` (and a calendar plugin, if you have one) to `disabledPlugins`. Then run `omarchy restart shell`.
2. Start it with the desktop by adding `o.launch_on_start("ilha")` to `~/.config/hypr/autostart.lua`.
3. Let D-Bus start it for the first notification, with `~/.local/share/dbus-1/services/org.freedesktop.Notifications.service`:

   ```ini
   [D-BUS Service]
   Name=org.freedesktop.Notifications
   Exec=/home/you/.local/bin/ilha
   ```

4. Point the notification keys at it in `~/.config/hypr/bindings.lua`:

   ```lua
   o.rebind("SUPER + comma", "Click or dismiss the last notification", "ilha notify act")
   o.rebind("SUPER + SHIFT + comma", "Dismiss all notifications", "ilha notify dismiss-all")
   o.rebind("SUPER + ALT + comma", "Dismiss last notification", "ilha notify dismiss")
   o.rebind("SUPER + CTRL + comma", "Open or close the island", "ilha notify toggle")
   o.rebind("SUPER + CTRL + ALT + comma", "Toggle Do Not Disturb", "ilha dnd toggle")
   o.rebind("F9", "Speak a prompt to the favorite agent", "ilha voice toggle")
   o.rebind("SHIFT + F9", "Write a prompt to the agent", "ilha voice type")
   ```

While Omarchy's own daemon is running it holds the name. Ilha waits in the bus's queue and takes over the moment Omarchy's daemon is disabled.

## Using it

**Closed**, the island shows the time and only what is happening right now: music playing, an event about to start, a timer or a screen recording counting, something urgent, or a plugin that has just asked to be seen. A dot beside the time means there are notifications; it turns grey while Do Not Disturb holds them back. The wheel over it turns the volume up or down, or, while a song plays, skips to the next or goes back.

**The settings**, the gear at the foot of the open island (or <kbd>S</kbd>), come in groups, opened one at a time by their titles, and are kept in `~/.config/ilha/settings.json`:

<p align="center">
  <img src="docs/settings.png" alt="The settings, closed into four groups: appearance, position and visibility, animation and alerts, and agent" width="420">
</p>

<p align="center">
  <img src="docs/settings-appearance.png" alt="The appearance group open, with the notch on and its background a custom pastel blue, typed as a hex code" width="420">
  <img src="docs/settings-position.png" alt="The position and visibility group open: position at the top or the foot, the screen (automatic, following the focus, or by name), and hidden" width="420">
</p>

- *Battery in the small island* puts the battery's icon on the other side of the time.
- *Glass* makes the island frosted glass: see-through, over a blur of what is behind it, with light rims. On Hyprland the island asks for that blur itself while glass is on (`hyprctl eval`, with Omarchy's own frosted glass and a layer rule for the island alone), writes nothing to your config, and reloads Hyprland's config to undo it when glass is turned off or the island quits.
- *Notch* joins the island to the edge of the screen and paints it black, as a Mac's notch: square against the edge, rounded away from it. It wins over glass, and the accent border doesn't show. *Notch color*, under it, swaps the black for a pastel (pink, peach, yellow, green, blue or lilac) or any color written as #rrggbb, a light one with dark words and the theme's colors darkened to be read on it.

<p align="center">
  <img src="docs/notch-closed.png" alt="The notch: the closed island black and joined to the top edge of the screen, with the time">
  <img src="docs/notch-alarm.png" alt="An urgent notice in the notch: the island grown, with a red line on its two sides only">
</p>
- *Accent border* draws the island's border, open or closed, in the theme's accent color; an alarm still turns it red.
- *Hidden* keeps the island out of sight, above the top of the screen, until something changes: the charger going in or out, a switch such as Bluetooth turned on or off, the volume, a notification, or a plugin that asks to be seen or is urgent. Bring the pointer to the top edge, where the island sits, and it comes down; it goes back up a moment after the pointer leaves. *Edge pressure*, beside it, sets how long the pointer has to press on that edge first: none, light (0.2 s), medium (0.5 s), or firm (1 s), so a pointer passing by the top of the screen doesn't bring it; or never, so it comes down only for a change of status or a notification. With never, only the plugins that can show a change of status run (those whose file says `splash`: the battery, Bluetooth, Wi-Fi, the volume, the microphone, the brightness, the timer); the others stop, and their alerts with them. The key binding (`ilha notify toggle`) opens it with a single button, *Show the island again*, which turns Hidden off and puts the edge pressure back as it was.
- *Position* puts the island at the top of the screen, over the bar, or at its foot, where it grows up from the bottom edge; hidden, it waits below that edge, and the pointer there brings it up.
- *Turn off the island*, at the foot of the settings (click twice), or `ilha off`, ends it altogether: the plugins stop, and starting it, at login or by D-Bus for a notification, does nothing until `ilha on` or opening Ilha from the app launcher. If Omarchy's own notifications were disabled for it, nothing shows notifications meanwhile.
- *Screen* says which one it sits on with more than one: *Automatic* leaves it to the compositor, *Follow focus* moves it to the screen you focus (when nothing is going on in the island: not while it's open, asking, listening or showing a notice), or a screen by name (`DP-1`) keeps it there. One that isn't connected leaves it where it is. The names are Hyprland's; the following needs Hyprland's events.
- *Icons only* shows a change of status (the charger, a switch, the volume) as an icon alone: the island grows into a rounded square with the icon big in it, and when the change has a meter, such as the battery's charge or the volume, the meter is a ring around the icon.
- *Animation time* sets how long the island takes to grow, shrink and fade: off, fast (half the time), normal, slow (one and a half times), or slower (twice); the spring keeps its bounce at every speed.
- *Alert time* sets how long an alert, such as a coding agent near its limit, stays beside the time before it goes back to its tile.
- *Answer the agent's questions here* (on by default) brings Claude Code's questions up in the island, with a button for each option, instead of in its terminal; *Answer in the terminal* there gives the question back, and the terminal waits meanwhile. A permission (to run a command, to edit a file) comes up too, with what it is about, as Allow or Deny; its prompt stays in the terminal as well, and whichever you answer first counts.
- *Review before sending* puts what you say in the field to write in, to fix it and send it with Enter (F9 again starts over).
- *Voice agent* picks where what you speak or write to the agent goes: the favorite, or always one of the agents installed.

**The plugin store**, at the foot of the settings (or <kbd>P</kbd>), lists the plugins installed, to remove, and the ones you don't have yet, to install. Removing moves a plugin to the trash. The plugins Ilha comes with install from Ilha itself, offline; others are listed in [`store/index.json`](store/index.json) here, and are downloaded and installed only when their size and SHA-256 match it. To add one, put it in `store/plugins/`, list it in the index, and run `bin/store-index`.

**Open**, notifications come first, one line each. Each opens in full when the pointer rests on it or the arrow keys choose it; a critical notification is always shown whole. Below them are the plugins' tiles. Under the tile grid are switches, small round buttons such as *stay awake*, lit while they are on. At the foot, a plugin with buttons of its own is a wide card: the music playing, with its cover, a bar of where it is in the song to click to go there, and buttons to go back, play or pause, and skip. However the island closes (<kbd>Esc</kbd>, a click elsewhere, the pointer leaving), it opens again on this first view, not on the panel left open.

**Notifications** arrive as a banner for five seconds, the island growing to show them whole (who sent it, what it says, its picture and buttons), or for as long as they ask; critical ones stay until dismissed. After the banner, a notification stays in the list until you click or dismiss it. Two or more from one app are one line, with how many and the newest; click it, or press <kbd>Enter</kbd>, to open the group and see each one, and <kbd>Delete</kbd> on it dismisses them all. A critical one is always on its own.
- **Clicking** runs its default action, or else focuses the app that sent it.
- **Omarchy's hints** are honoured with the same checks as Omarchy's daemon: `omarchy-glyph` for the icon, and `omarchy-exec-argv` and `omarchy-actions` to run commands. A command must be an argv of plain strings, is run without a shell, and its program may never start with `-`.
- **Pictures** come as pixels, a local file, or a theme icon. Files under `/proc`, `/sys`, `/dev`, and `/run` are refused.
- **The body** is always shown as plain text.

| Key | Action |
|-----|--------|
| <kbd>Space</kbd> | Open or close the island |
| <kbd>←</kbd> <kbd>→</kbd> <kbd>↑</kbd> <kbd>↓</kbd> | Choose a notification, a group of them, a tile, or the music card |
| <kbd>←</kbd> <kbd>→</kbd> on the music card | Go back, or skip |
| <kbd>Enter</kbd> | Click the chosen one, open its panel, or open or close a group of notifications |
| <kbd>Esc</kbd> | Back out of a panel, or close the island |
| <kbd>Delete</kbd> | Dismiss the chosen notification, or every one of a group |
| <kbd>C</kbd> | Clear all notifications |
| <kbd>D</kbd> | Turn Do Not Disturb on or off |
| <kbd>S</kbd> | Open the settings |
| <kbd>P</kbd> | Open the plugin store |
| <kbd>O</kbd> | Open the plugins folder |
| <kbd>R</kbd> | Restart the plugins |
| <kbd>?</kbd> | Show the shortcuts |
| <kbd>Q</kbd> | Quit |

From a terminal or a key binding:

```sh
ilha notify act            # click the newest notification, or dismiss it
ilha notify dismiss        # dismiss the newest
ilha notify dismiss-all
ilha notify toggle         # open or close the island
ilha dnd [on|off|toggle|status]
ilha voice toggle          # speak a prompt to the favorite agent (start, stop, cancel too)
ilha voice type            # write it instead, in a field in the island
ilha push build '{"icon": "", "text": "Build passed", "timeout": 5}'
ilha push build            # clear what was pushed
ilha ask q '{"question": "Deploy?", "options": [{"label": "Yes"}, {"label": "No"}]}'  # ask in the island; prints the choice
ilha answer 2                  # answer the question on show with its 2nd option (1-9), or `terminal` to give it back
```

`ilha push` exits 1 when the island isn't running. Launching `ilha` while it is already running opens the island.

### Speaking to the agent

<p align="center">
  <img src="docs/voice.png" alt="Listening: waves that follow the voice, the microphone lit, and \"I hear you\"" width="420">
  <img src="docs/prompt.png" alt="The field to write a prompt to the agent in the island" width="420">
</p>

`ilha voice type` (Shift+F9 above) opens a field in the island to write the prompt instead: Enter sends it to the same agent, Escape or the key again closes it.

`ilha voice toggle` (F9 above) listens: the island comes down, even hidden, with waves that follow your voice, or with Glass on, lights drifting inside it and a glow going round it. A pause of a second and a half, F9 again or a click sends it; Escape cancels. While something is playing, it is turned down to 40% while the island listens (and back up after, unless you changed it meanwhile), and it is taken out of what the microphone hears. The microphone always goes through PipeWire's WebRTC filter, as calls do, in a `pipewire` of its own that runs only while the island listens: it cancels what the speakers play (on their monitor), suppresses noise and typing, and evens out how loud the voice is. What was said is written down and opens the favorite agent (the one starred in the agents panel, `omarchy default agent`) with it as the prompt, through `omarchy agent prompt`. To send it always to one agent instead, pick it under Settings › Voice agent (the agents installed here are listed; it opens with `omarchy agent --agent <id> --prompt`).

Writing it down takes [whisper.cpp](https://github.com/ggml-org/whisper.cpp) on your machine, nothing in the cloud: `whisper-cli` on the `PATH` (or in `~/.local/bin`, or built in `~/.local/src/whisper.cpp`), and a model in `~/.local/share/ilha/whisper` (`ggml-small-q5_1.bin`, 190 MB, writes Portuguese well). Built with `-DGGML_VULKAN=ON` (in `build-vulkan`, preferred) it uses the GPU: on a Ryzen's Vega 8, 11 seconds of speech take 1.5 s, against 5 on its CPU. It speaks the language Omarchy is set to. With Silero's voice detection in `~/.local/share/ilha/whisper/vad` (`ggml-silero-v6.2.0.bin`, 900 KB, from `ggml-org/whisper-vad`), whisper reads only where someone speaks, and writes nothing for a noise rather than inventing words. Any other transcriber works through `ILHA_TRANSCRIBE`, a command given the path of a 16 kHz mono WAV that prints the text.

## When the agent finishes, or needs you

`hooks/claude-code` shows Claude Code in the island, and a click there goes to the session's window: a green splash when it finishes, and an orange one that stays while it waits for a permission or an answer, with the folder it works in. Copy it to `~/.config/ilha/hooks/` and add it to `~/.claude/settings.json`, beside any hooks already there:

```json
{"hooks": {
  "Stop": [{"hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code"}]}],
  "Notification": [{"matcher": "permission_prompt|elicitation_dialog", "hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code"}]}],
  "PreToolUse": [{"matcher": "AskUserQuestion|ExitPlanMode", "hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code", "timeout": 600}]}],
  "PermissionRequest": [{"hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code", "timeout": 600}]}],
  "PostToolUse": [{"hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code"}]}],
  "UserPromptSubmit": [{"hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code"}]}],
  "SessionEnd": [{"hooks": [{"type": "command", "command": "~/.config/ilha/hooks/claude-code"}]}]
}}
```

The same hook answers Claude Code's questions (its `AskUserQuestion`) through the island: it sends them with `ilha ask`, waits for your click, and gives Claude the answer, so the terminal never asks. A plan to approve (when Claude leaves plan mode) comes up with its text and Approve or Keep planning; what you write in the field goes back to Claude as what to change. Like a question, answering it there skips the terminal's dialog, and *Answer in the terminal* gives it back. A question that allows several answers has its options ticked and a Confirm button; every question has a field for an answer of your own. One with nothing to choose from stays in the terminal; the 600 seconds above is how long the hook may wait.

<p align="center">
  <img src="docs/plan.png" alt="A plan of Claude Code in the island: its steps in a box, Approve and Keep planning, and a field for what to change" width="420">
</p>

<p align="center">
  <img src="docs/questions.png" alt="A question of Claude Code in the island: three options, each with its number and a line about it, a field for another answer, and the link to answer in the terminal" width="420">
  <img src="docs/permission.png" alt="A permission of Claude Code in the island: the command about to run in a box, and Allow and Deny" width="420">
</p>

A question on show is answered with the keys 1-9 (the option's number, shown beside it), Enter (sends what was ticked) and Esc (gives it back to the terminal) while the island has the keyboard. It doesn't take it on its own, so what you're typing elsewhere isn't interrupted: to answer from anywhere, bind `ilha answer`. Digits are too common to bind everywhere, so use a submap that you enter only while a question is waiting, for example in `~/.config/hypr/hyprland.conf`:

```
bind = SUPER, A, submap, ilha
submap = ilha
bind = , 1, exec, ilha answer 1 ; hyprctl dispatch submap reset
bind = , 2, exec, ilha answer 2 ; hyprctl dispatch submap reset
bind = , Escape, exec, ilha answer terminal ; hyprctl dispatch submap reset
bind = , catchall, submap, reset
submap = reset
```

Other agents can do the same from their own hooks with `ilha push`.

## Writing a plugin

A plugin is any executable in `~/.config/ilha/plugins/`. Ilha runs it for as long as Ilha itself runs. Whenever its status changes, the plugin prints one line on stdout:

```sh
#!/bin/bash
# The load average, every ten seconds.
while true; do
  printf '{"icon": "\uf2db", "text": "%s"}\n' "$(cut -d' ' -f1 /proc/loadavg)"
  sleep 10
done
```

| Field | Meaning |
|-------|---------|
| `text` | What the island shows. An empty text, or an empty line, hides the plugin. |
| `icon` | A glyph; Nerd Font icons work. |
| `detail` | A second line, shown in the open island. |
| `progress` | From 0 to 1: a meter under the tile. |
| `color` | A theme color (`red`, `green`, …) or `#rrggbb`, for the icon. |
| `urgent` | In front, outlined in red. |
| `priority` | Higher comes first. Above 0, it shows beside the time in the closed island. |
| `always` | Always shown as text in the closed island, as the clock is. |
| `flash` | In front for a moment (`true`, or a number of seconds), even if more lines follow. |
| `timeout` | Gone after this many seconds, and in front until then, as a volume change is. |
| `splash` | The whole island, big, for a moment (`true`, or seconds up to 15). As an object, `{"icon", "text", "detail", "color", "seconds"}` shows its own look, while the tile keeps the plugin's. |
| `panel` | What opens when its tile is clicked: `"month"`, or a list of up to twelve rows, `[{"icon", "text", "detail", "click"}]`. |
| `marks`, `rows`, `days` | Beside `"panel": "month"`: the days to mark with a dot (`YYYY-MM-DD`), rows to list under the month, and each day's own rows (`{"YYYY-MM-DD": [rows]}`), listed under it in their place while that day is clicked. |
| `action` | A button at the foot of its panel. |
| `input` | A field at the foot of its panel: its hint, or `{"hint", "note", "error", "clear"}`, with a note under it (red with `"error": true`), and `"clear": true` to empty it. What is written goes to the plugin as `type TEXT`, and Enter, or the button beside it, writes `enter TEXT`. |
| `controls` | Up to five buttons, `[{"icon", "text"}]`, the text as a tooltip: shows it as a wide card at the foot of the open island, with its text, detail and buttons, rather than as a tile. |
| `image` | A picture of its own on its card, such as a song's cover: a local file (a path or `file://`), never under `/proc`, `/sys`, `/dev` or `/run`. |
| `elapsed`, `duration`, `running` | Where it is in something that runs, and how long that is, in seconds: a bar on its card, with the time, that the island counts on while `running` is true. A click on the bar writes `seek S`. |
| `scroll` | Asks for the wheel over the closed island, even while hidden: each notch writes `scroll up` or `scroll down` to the plugin with the highest priority that asks. |
| `switch`, `on` | Shows it as a small round button, lit while `on` is true, rather than as a tile. |
| `close` | Clicking it closes the island first, for what happens on the screen under it (a screenshot, a recording). |

A line that isn't JSON is shown as plain text.

Clicks reach the plugin on its stdin:
- Clicking a tile without a panel, or a panel's `action` button, writes `click`.
- A panel row with `"click": true` writes `click N`, counting from 0; a row of a day clicked in a month writes `click YYYY-MM-DD N`.
- Its panel's field writes `type TEXT` a moment after each change, and `enter TEXT` when sent.
- A button of its `controls` writes `control N`, counting from 0.
- A click on its card's time bar writes `seek S`, the second to go to.

A bash plugin that reads clicks in a background loop has to pass stdin along by name (`exec 3<&0` … `done <&3 &`), because bash gives a background job `/dev/null` otherwise.

The folder is watched, so a plugin you add, edit, or delete is started, restarted, or stopped at once. A plugin that fails is shown with the last line it wrote to stderr. One that stops making sense is stopped, and says so: past 60 lines a second only the latest counts, past 2000 lines a second (or past 1 MiB of stderr a second) it is stopped. Each plugin runs in its own process group, which is stopped with the island.

Plugins should wait for events rather than poll, for example with `pactl subscribe`, `upower --monitor`, `playerctl --follow`, `dbus-monitor`, or `inotifywait` on the file a state lives in. Only two examples check on a schedule, because they have nothing to wait on: `weather`, and parts of `indicators`. `timer` and `screen-record` tick once a second, and only while something runs, to count it. From the store, `system` and `temperature` read the kernel's own files every 5 seconds, starting nothing to do so.

### The examples

| Plugin | What it shows | Click |
|--------|---------------|-------|
| `clock` | The date and time | The month, with the next events from `omarchy-calendar-sync`, and each day's own when it is clicked; a bar under it adds an event in plain Portuguese or English, through the calendar plugin's `omarchy-calendar-event` when it can write |
| `calendar` | An event about to start (counting down from 15 minutes) or on now; its reminders, as notifications | Join the meeting |
| `weather` | The weather where Omarchy's weather is set, from Open-Meteo | The next five days |
| `battery` | The charge; big and green when the charger goes in, an unplugged plug when it comes out; yellow while power saving is on | Turn power saving on or off |
| `volume` | The volume, big across the island for a moment whenever it changes; red and struck through when muted. The wheel over the closed island turns it up or down | Mute |
| `brightness` | The screen's brightness, big across the island for a moment whenever it changes | |
| `music` | What any MPRIS player is playing (Spotify, browsers, VLC, mpv), as a wide card with the song's cover, a bar to click to go anywhere in the song, and buttons to go back, play or pause, and skip. While a song plays, the wheel over the closed island skips to the next or goes back | Play or pause |
| `agents` | The default coding agent's usage limit nearest its end (`omarchy default agent`), or with no default, the nearest of any agent's; yellow from 80%, red from 95%, and beside the time for a while when it crosses either | Every limit, the default agent's first; the agents installed here, to make another the default; and start the agent |
| `update` | An Omarchy update, when there is one | Update |
| `indicators` | Night light, reminders, screen recording, passwordless sudo or login | Stop the recording, or turn the night light off |
| `stay-awake` | A switch that keeps the computer awake | Turn it on or off |
| `timer` | A timer or the stopwatch, counting beside the time; a bell, big, and a notification when a timer is up. From a key binding: `echo 10m > "$XDG_RUNTIME_DIR/ilha-timer"` (or `90s`, `stopwatch`, `pause`, `resume`, `stop`) | 1, 5, 10 or 25 minutes, or the stopwatch; while one runs, pause, one more minute, or stop |
| `network` (store) | The Wi-Fi and its signal, or a cable; red when offline | Every connection, and open the network settings |
| `screen-record` (store) | A switch to record the screen; while recording, a red tile, and how long it has been recording beside the time in the closed island | Pick a region and start, or stop |
| `screenshot` (store) | A button for a screenshot | Close the island and pick what to capture |
| `night-light` (store) | A switch for the night light | Turn it on or off |
| `microphone` (store) | A switch for the microphone, red while muted | Mute or unmute |
| `bluetooth` (store) | A switch for Bluetooth, when there is an adapter; big for a moment when it is turned on or off | Turn it on or off |
| `wifi` (store) | A switch for the Wi-Fi radio, with the network it is on; big for a moment when it is turned on or off | Turn it on or off |
| `system` (store) | How busy the processor is, and the memory in use | Memory, swap, load and uptime, and open btop |
| `temperature` (store) | The processor's temperature, yellow when warm, red and in front when hot | Every sensor (graphics, SSD, Wi-Fi, memory, disks) and the fans |

## What it costs

Measured on a laptop running Omarchy (Ryzen 5 3500U) over five minutes, with eighteen plugins, no sound playing, and a coding agent at work in a terminal:

| | Memory (PSS) | Processor |
|---|---|---|
| The island | about 103 MiB | about 2% of one core |
| The plugins, in 56 small processes | about 22 MiB, none above 1.2 MiB | about 4% of one core |
| **In all** | **about 125 MiB** | **about 6% of one core** |

Most of the island's memory is Qt and QML drawing it, glass included, its QML compiled ahead of time; its RSS, which counts shared libraries in full, is about 190 MiB. Most plugins wait on the system's own events (D-Bus, UPower, udev, inotify, PipeWire); what has no event to wait on, such as the night light or a screen recording in the indicators, is checked every few seconds, and that is most of the processor time. Speaking to the agent costs only while it listens and writes down.

PSS shares the memory of shared libraries out among the processes that use them, so it is the fairest total. To measure it on your own machine:

```sh
root=$(pgrep -x ilha)
walk() { echo "$1"; for c in $(cat /proc/"$1"/task/*/children); do walk "$c"; done; }
for p in $(walk "$root"); do awk '/^Pss:/ { print $2 }' /proc/"$p"/smaps_rollup; done |
  awk '{ kb += $1 } END { printf "%.1f MiB\n", kb / 1024 }'
```

## License

MIT
