# tdeck-agents

**Turn a LilyGO T-Deck into a pocket chat and push-to-talk client for your own AI agents.**

Got a T-Deck in a drawer because you don't use Meshtastic? Flash it from your browser and it becomes
a little dark-mode terminal for the models you already run: type on the keyboard or hold the trackball
and talk, and replies come back as text plus speech, each agent in its own colour and voice.

[![ci](https://github.com/CavemanMakeDo/tdeck-agents/actions/workflows/ci.yml/badge.svg)](https://github.com/CavemanMakeDo/tdeck-agents/actions/workflows/ci.yml)
[![release](https://img.shields.io/github/v/release/CavemanMakeDo/tdeck-agents?sort=semver)](https://github.com/CavemanMakeDo/tdeck-agents/releases)
[![license](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)

- **Your agents, your models.** Anything with an OpenAI-compatible chat API: Ollama, LM Studio,
  llama.cpp, vLLM, OpenAI, agent frameworks that keep their own sessions. Up to six agents, one tab each.
- **Talk to it.** Hold the trackball, speak, let go. Speech-to-text over Wyoming faster-whisper (the
  one Home Assistant uses) or any OpenAI-compatible transcription API.
- **It talks back.** Replies are spoken through the deck's speaker with an OpenAI-compatible voice
  server such as Kokoro-FastAPI, wrapped in each agent's own rising and falling chime.
- **No toolchain.** Flash and set Wi-Fi from a web page, run `tdeck-agents setup`, approve the deck's
  6-digit pairing code. Done.
- **Looks the part.** A Storm Noir dark theme, rounded bubbles, a live mic meter and a "thinking"
  bubble while you wait.
- **Stays home.** The relay runs on your network; the deck never sees your API keys.

## How it fits together

```mermaid
flowchart LR
  D["T-Deck<br/>keyboard · trackball · mic · speaker"] -- "Wi-Fi (LAN)" --> R["tdeck-agents relay<br/>(your computer or server)"]
  R --> C["Chat: Ollama · LM Studio · llama.cpp<br/>OpenAI · any /v1/chat/completions"]
  R --> S["Speech-to-text: Wyoming faster-whisper<br/>or /v1/audio/transcriptions"]
  R --> T["Text-to-speech: Kokoro-FastAPI<br/>or /v1/audio/speech"]
  R -- "reply text + MP3" --> D
```

The relay keeps each agent's conversation, turns your voice into text, asks the agent, and hands the
deck the reply plus a small MP3 of it spoken (about 6 KB per second of speech) that the deck caches on
its SD card.

## Quick start

**You need:** a LilyGO T-Deck or T-Deck Plus, an SD card for spoken replies (any size; optional), a
computer on the same 2.4 GHz Wi-Fi to run the relay, and a chat model somewhere (Ollama is the easiest).

1. **Run the relay** (Linux or macOS, Python 3.10+):

   ```sh
   pipx install "tdeck-agents[all]"
   tdeck-agents setup        # pick your chat, speech-to-text and voice backends; it tests each one
   tdeck-agents run          # or `tdeck-agents service` for a systemd user service
   ```

   > Before the first PyPI release, install straight from GitHub:
   > `pipx install "tdeck-agents[all] @ git+https://github.com/CavemanMakeDo/tdeck-agents#subdirectory=relay"`

2. **Flash the deck** from **<https://cavemanmakedo.github.io/tdeck-agents/>** in Chrome or Edge.
   Plug the T-Deck in, switch it on, click Install, then enter your Wi-Fi when the page asks.
   This replaces Meshtastic or whatever else was on it.

3. **Pair it.** The deck finds the relay by itself and shows a code:

   ```sh
   tdeck-agents pair 123456
   ```

That's it. Not working? `tdeck-agents doctor` checks every backend, and the
[troubleshooting page](docs/troubleshooting.md) covers the usual suspects.

## Using the deck

| Do this | To |
|---|---|
| Roll the trackball left or right | Switch agents |
| Roll it up or down | Scroll the conversation |
| Hold the trackball | Talk (release to send) |
| Tap the trackball | Stop speech |
| Type, then Enter | Send a message |
| Enter on an empty line | Open Settings |

**Settings:** volume, voice replies (off, voice messages only, always), message chime, brightness,
screen sleep, keyboard backlight, "talk to" (this tab, or by name: "Nova, what's on my calendar?"),
new conversation, relay address, pair again, change Wi-Fi.

**Commands:** `/new`, `/mute`, `/talk`, `/vol 0-21`, `/wifi`, `/settings`.

## Configuration

`tdeck-agents setup` writes `~/.config/tdeck-agents/config.yaml`.
[`relay/config.example.yaml`](relay/config.example.yaml) shows every option, and the
[docs](docs/) have recipes for each backend:

```yaml
agents:
  - name: Assistant
    color: "#5EC8FF"
    chat: { url: http://127.0.0.1:11434/v1/chat/completions, model: llama3.2 }
    voice: af_heart
stt: { type: wyoming, host: 127.0.0.1, port: 10300 }
tts: { type: openai, url: http://127.0.0.1:8880/v1/audio/speech, model: kokoro }
```

## Docs

- [Quick start](docs/quick-start.md) · [Backends](docs/backends.md) · [Using the deck](docs/using-the-deck.md)
- [Troubleshooting](docs/troubleshooting.md) · [Security](SECURITY.md) · [Building from source](docs/building.md)
- [Roadmap](docs/roadmap.md) · [Contributing](CONTRIBUTING.md)

## Hardware notes

Made for the LilyGO T-Deck Plus (ESP32-S3, 16 MB flash, 8 MB PSRAM) and the original T-Deck. The LoRa
radio is left off. The deck needs 2.4 GHz Wi-Fi. tdeck-agents is a community project, not affiliated
with LilyGO.

## License

[GPL-3.0](LICENSE). It includes the ES7210 microphone driver from Espressif (MIT) and builds against
TFT_eSPI, ArduinoJson and ESP32-audioI2S.
