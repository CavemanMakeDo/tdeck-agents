# Building from source

## Firmware

```sh
pip install platformio
pio run -d firmware -e tdeck                # build
pio run -d firmware -e tdeck -t upload      # flash over USB-C
pio device monitor -b 115200
```

The build pins `espressif32@6.3.0` (arduino-esp32 2.0.9): the T-Deck's ES7210 microphone uses the
legacy I2S TDM driver from that core.

`bash firmware/scripts/merge-bin.sh dist/tdeck-agents.bin` writes the single image the web flasher
installs at offset 0.

### Serial commands (115200 baud)

| Command | Does |
|---|---|
| `show` | Wi-Fi, IP, relay, pairing state, SD card, PSRAM |
| `scan` | Wi-Fi networks the deck can see |
| `set ssid <name>` / `set pass <password>` | Wi-Fi without the keyboard |
| `set relay http://host:8790` | Relay address (blank = mDNS) |
| `set hostname <name>` | Network name (default `tdeck-agents`) |
| `mic` | 3-second level test per microphone channel |
| `reboot` | Restart |

The serial port also speaks [Improv Wi-Fi](https://www.improv-wifi.com/serial/), which is how the web
flasher sets Wi-Fi.

## Relay

```sh
cd relay && pip install -e ".[dev]" && ruff check src tests && pytest -q
```
