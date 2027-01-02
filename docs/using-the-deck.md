# Using the deck

## Controls

| Do this | To |
|---|---|
| Trackball left or right | Switch agents (tabs at the top; a red dot means an unread reply) |
| Trackball up or down | Scroll |
| Hold the trackball | Talk; release to send (up to 20 seconds) |
| Tap the trackball | Stop speech |
| Type, then Enter | Send |
| Enter on an empty line | Settings |

Switching agents takes a deliberate roll, and the ball is ignored while you hold it to talk. If yours
still feels too quick or too slow, the numbers are at the top of `firmware/include/trackball.h`.

While you talk, the input bar shows a red dot, the time and a live level meter. While an agent works,
a "thinking" bubble pulses in its colour.

## Settings

| Setting | Values |
|---|---|
| Volume | 0 to 21 (plays a chime as you change it) |
| Voice replies | Off · Voice msgs (only when you talked) · Always |
| Message chime | Plays the agent's chime when a reply arrives without speech |
| Brightness | 1 to 16 |
| Screen sleep | 30 s · 1 min · 5 min · Never (the first press only wakes it; replies wake it too) |
| Keyboard light | Shows **Alt+B**: the keyboard's own switch. Its stock firmware ignores brightness commands from the deck, so the deck can't dim it or turn it off with the screen. |
| Talk to | This tab · By name ("Nova, what's the weather?" goes to Nova and switches tabs) |
| New conversation | Starts the current agent fresh |
| Relay address | Blank = find it over mDNS |
| Pair again | Asks for a new pairing code |
| Change Wi-Fi | Restarts into Wi-Fi setup |
| Lock screen | Off · On. Press to set, change or turn off a PIN or password |

Settings are kept on the deck across restarts.

The Settings status line shows an estimated battery percentage (`show` over USB serial adds
the voltage). At 15% the deck posts
one *Battery low* message in the chat, and won't again until it has charged past 25%. While it's plugged in,
the reading is the charging voltage, so it shows 100% early.

## Commands

`/new` new conversation · `/again` replay the last spoken reply · `/mute` voice replies off ·
`/talk` voice replies always · `/vol 0-21` · `/lock` lock now · `/wifi` · `/settings`.

## The lock screen

Off until you set it: **Settings → Lock screen**, then a PIN or password of 4 to 32 characters, twice.
From then on the deck locks when it starts, when the screen goes to sleep, and when you type `/lock`.
With **Screen sleep** on *Never*, only a restart or `/lock` locks it.

![The lock screen](images/lock.png)

- **Wrong tries:** after five in a row you wait 30 seconds, doubling with each wrong one up to 15 minutes.
  Restarting doesn't reset the count.
- **While it's locked:** a new reply wakes the screen but isn't shown. A spoken reply you were waiting for
  still plays out loud; tap the trackball to stop it.
- **Change it or turn it off:** same Settings row. It asks for the current PIN first; leave the new one
  blank to turn the lock off.
- **Forgot it?** Flash the deck again from the web flasher with **erase** ticked. That also clears Wi-Fi and
  pairing, so you set those up again.

It keeps people who pick up the deck out of your chats and agents. It doesn't encrypt anything: see
[SECURITY.md](https://github.com/CavemanMakeDo/tdeck-agents/blob/main/SECURITY.md).

## The SD card

Spoken replies are saved to `/tdeck-agents/audio/` and chimes to `/tdeck-agents/sounds/`. Without
a card, the deck still chats; replies are text only.

## The keyboard light

The keyboard is its own little computer (an ESP32-C3) that talks to the deck over I2C. **Alt+B** is
handled entirely on that chip, the same as on Meshtastic, and the firmware LilyGO ships on it ignores
brightness commands from the deck. That's why the deck can't dim the keys or switch them off with
the screen.

Community keyboard firmwares such as [rgrizzell/lilygo-t-deck-keyboard](https://github.com/rgrizzell/lilygo-t-deck-keyboard)
add backlight commands, but flashing one means opening the deck and shorting the keyboard chip's
BOOT pin to ground while it powers up. **Do that at your own risk;** a bad flash leaves you without a
keyboard. If you do, `kb <0-255>` over USB serial sends the brightness command, so you can check it works.
