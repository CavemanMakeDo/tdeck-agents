# Troubleshooting

Start with `tdeck-agents doctor` on the relay and `show` on the deck's USB serial
(`pio device monitor -b 115200`, or any serial terminal at 115200).

| Symptom | Likely cause | Fix |
|---|---|---|
| Web flasher can't see the deck | Charge-only cable, or not in download mode | Use a data cable; hold the trackball while switching on |
| "Joining Wi-Fi..." forever | Wrong password, or a 5 GHz-only network | Settings → Change Wi-Fi; use a 2.4 GHz network. `scan` over serial lists what the deck sees |
| "No relay found" | Relay not running, mDNS blocked (different VLAN), or no `[mdns]` extra | `tdeck-agents run`; set Settings → Relay address; `pipx inject tdeck-agents zeroconf` |
| "Can't reach the relay" | Firewall on the relay machine or between networks | Allow TCP 8790 from the deck to the relay |
| Pairing code expired | Codes last 10 minutes | Settings → Pair again |
| Agent replies "couldn't answer" | The chat backend is down or the model name is wrong | `tdeck-agents doctor`; check `chat.url` and `model` |
| "(didn't catch that)" | Speech-to-text heard nothing | Speak closer; check `stt` with `doctor` |
| No spoken replies | Voice replies off, no SD card, or `tts: none` | Settings → Voice replies; insert a card; configure `tts` |
| Screen stuck on the first screen after flashing | Old settings from other firmware | Flash again with "erase" ticked |

Still stuck? Open a [Discussion](https://github.com/CavemanMakeDo/tdeck-agents/discussions) with the
`doctor` output (remove any keys first).
