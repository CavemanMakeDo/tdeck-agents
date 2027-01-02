# Troubleshooting

Two tools do most of the work:

- **`tdeck-agents doctor`** on the relay checks the config and pokes every backend it points at.
- **`show`** on the deck's USB serial (115200 baud: `pio device monitor -b 115200`, `screen`, or any
  serial terminal) prints Wi-Fi, IP, relay, pairing state, SD card and memory.

## Flashing and Wi-Fi

| Symptom | Likely cause | Fix |
|---|---|---|
| Web flasher can't see the deck | Charge-only cable, or not in download mode | Use a data cable. Hold the trackball down while switching the deck on, then try again. |
| "Joining Wi-Fi..." forever | Wrong password, or a 5 GHz-only network | **Settings → Change Wi-Fi**. Use a 2.4 GHz network. `scan` over serial lists what the deck can see. |
| `[wifi] disconnected, reason 202` over serial | The access point refused the sign-in. It can do that with the right password too, for example after quick restarts | Wait: the deck tries again every 15 seconds. If it never joins, check the password. |
| `err pass too long` over serial | Wi-Fi passwords max out at 63 characters | Check what's actually on your clipboard. (Ask me how I know.) |
| Flashed fine, but the page never asked for Wi-Fi | You put the deck in download mode by hand (needed when coming from Meshtastic), so it restarted back into download mode instead of starting the firmware | Switch the deck off and on, then click **Connect** on the flasher page again and pick **Configure Wi-Fi**. Or type the Wi-Fi on the deck. |
| Forgot the lock screen PIN | | Flash again with **erase** ticked, then set up Wi-Fi and pairing again. |
| Stuck on the first screen after flashing | Old settings left by other firmware | Flash again with **erase** ticked. |

## Finding and pairing with the relay

| Symptom | Likely cause | Fix |
|---|---|---|
| "Looking for the relay..." forever | Relay not running, mDNS not installed, or the deck is on another VLAN/subnet | `tdeck-agents run`; `pipx inject tdeck-agents zeroconf`; or set **Settings → Relay address** (e.g. `192.168.1.20:8790`). |
| "Can't reach the relay" | A firewall on the relay machine or between networks | Allow TCP 8790 from the deck to the relay. |
| Pairing code expired | Codes last 10 minutes | **Settings → Pair again**. |
| Back on the pairing screen out of nowhere | The deck was revoked, or the relay's `state_dir` was wiped | Pair again; `tdeck-agents devices` shows who's paired. |

## Chat and voice

| Symptom | Likely cause | Fix |
|---|---|---|
| Agent replies "couldn't answer" | The chat backend is down or the model name is wrong | `tdeck-agents doctor`; check `chat.url` and `model`. |
| "(didn't catch that)" | Speech-to-text heard nothing usable | Talk closer and a bit louder; `mic` over serial shows the levels per channel. Check `stt` with `doctor`. |
| No spoken replies | Voice replies set to Off, no SD card, or `tts: none` | **Settings → Voice replies**; insert a card; configure `tts`. Remember *Voice msgs* only speaks when you talked. |
| Replies are slow | It's the model, not the deck | Try a smaller model, or check the relay log: `tdeck-agents run -v`. |

## USB serial quirks

- **Opening the serial port can reboot the deck** on macOS (the port toggles a reset line on open).
  Harmless, but it restarts whatever the deck was doing, pairing included. Tools that need to talk to
  it right away, like `screenshot.py --wait 12`, can wait out the boot first.
- **After `esptool --after watchdog-reset`, the deck may stop listening on serial** until the next
  normal reset. Use the default hard reset, or unplug it.

Still stuck? Open a [Q&A discussion](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/q-a)
with the `doctor` output and `show` output. Take any keys out first.
