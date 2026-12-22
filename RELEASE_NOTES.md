# Ilha 0.1.0

A dynamic island for Omarchy and Hyprland, written in Qt 6 and QML. It shows what your plugins have to say, takes the place of the middle of the bar, and is the desktop's notification center. Released 2026-12-22.

## After 0.1.0 (not released yet)

- **Permissions and plans from the island.** Claude Code's permission prompts (Allow or Deny, with the command shown) and its plans (Approve, or write what to change) can be answered in the island; permissions are still asked in the terminal too, and the first answer wins.
- **Questions:** several answers (tick, then Confirm), a field for an answer of your own, the keys 1-9, Enter and Esc, and `ilha answer <1-9|terminal>` to bind in the compositor.
- **Screen:** choose which screen the island sits on, or have it follow the focus.
- **Packaging:** a PKGBUILD (`packaging/`) and a release workflow that attaches a build to each tag.
- A plugin that floods its standard error is stopped past 1 MiB a second.

## Highlights

- **Plugins in any language.** A plugin is an executable that prints a line of JSON whenever its status changes. Twelve come with the island (clock, calendar, weather, battery, volume, brightness, music, coding-agent limits, timer and stopwatch, system updates, Omarchy's indicators, stay awake), and a store adds more: system load and temperatures, and switches for Wi-Fi, Bluetooth, the microphone, the night light and screen recording.
- **The notification center.** A full `org.freedesktop.Notifications` daemon: notifications arrive whole, wait a line each, open in full under the pointer, with pictures, actions and Do Not Disturb. Several from one app are one line.
- **Live activities.** The charger, the volume, the brightness and switches go big for a moment, as a phone's island does, or as an icon alone inside a ring. A timer, the stopwatch or a screen recording counts beside the time.
- **Panels and a player.** The clock opens the month with your events, and a bar adds one in plain words ("dentista sexta às 15h"). The song playing is a card with its cover, a bar to seek, and buttons; the wheel over the closed island turns the volume or skips.
- **Your coding agent at hand.** Speak a prompt with F9 or write one with Shift+F9, to the favorite agent or one you choose. See in the island when Claude Code finishes or needs you, click it to go to that session's terminal, and **answer its questions from the island** (see below).
- **Looks.** Follows the Omarchy theme and language live. A frosted glass look, an accent border, a hidden island that comes down only for changes, an island at the top or the foot of the screen, and a **notch** mode: black (or any color, or a pastel), joined to the screen's edge, as on a Mac.

## New since the first public build

### Claude Code
- **Answer Claude's questions in the island.** `ilha ask` puts a question and its options in the island and prints the one you click; the hook gives it back to Claude, so the terminal never asks. A question that allows several answers stays in the terminal, and a link under the options gives any question back. On by default; turn it off under Settings › Agent.
- **A click goes to the session's terminal**, from the big notice, the status beside the time, or the open island.
- The notice for "needs you" and "finished" stays until answered; the hook takes one `jq` and about 10 ms per tool instead of 85.

### Speaking to the agent
- F9 listens with a voice-following animation (waves, or lights drifting inside the glass look), writes it down with whisper.cpp and sends it. The microphone always goes through PipeWire's WebRTC filter (echo, noise, typing), what plays is turned down meanwhile, and whisper reads only speech.
- *Review before sending* puts what you said in a field first, to fix and send with Enter.
- Choose the favorite agent, or always one agent.

### Look and feel
- **Notch mode:** joined to the screen's edge with square corners on that side, menus and shortcuts black too, any `#rrggbb` color or one of six pastels (dark words on light colors).
- Settings in groups that open and close.
- Springs that move the island and morph its corners, softer views that melt into each other, an animation-time setting.
- The battery alerts below 15%.

### Fixes
- A notification's picture is read when it arrives: a browser removed its temporary folder first and left a blank icon.
- A plugin stuck in a loop no longer keeps the island busy: past 60 lines a second only the latest counts, and past 2000 it is stopped and says so. (It cost about 90% of a core.)
- The socket drops a line that never ends and holds at most 16 questions.
- Two notifications in quick succession no longer glitch; a banner no longer leaves a gap; a long prompt no longer leaves the screen.
- In notch mode an urgent status draws its red line along the sides only, not along the screen's edge.
- The island stays over the bar when Omarchy's shell restarts.
- Indicators ask Omarchy's costlier questions every half minute, not every five seconds (about 40% less CPU for that plugin).

## Requirements

Qt 6 (base, declarative, wayland, svg, dbus, multimedia), `layer-shell-qt`, CMake. The example plugins use `jq`, `inotifywait` and `curl`; brightness uses `brightnessctl`. Speaking uses PipeWire (`wpctl`, `pactl`) and whisper.cpp.

```sh
git clone https://github.com/oporadokrl/ilha
cd ilha
bin/build
bin/test
cmake --install build --prefix ~/.local
```

## Known limitations

- (0.1.0 only) Questions that allow several answers stay in the terminal and have no field for an answer of your own; fixed after it.
- While a question is in the island, the terminal waits; use the link under the options to answer there.
- (0.1.0 only) Permission prompts are announced but not answered from the island; fixed after it.
- (0.1.0 only) A plugin that floods its *standard error* is read as fast as it writes; fixed after it.
- Clicking a notice goes to the terminal that the session runs under; where one process holds several windows (a terminal server), it goes to the window focused when the prompt was sent.

69 automated tests run offscreen on every push.
