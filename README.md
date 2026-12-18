<p align="center">
  <img src="docs/images/banner.png" alt="tdeck-agents: a LilyGO T-Deck showing a chat with an AI agent and the settings screen" width="100%">
</p>

<p align="center">
  <a href="https://github.com/CavemanMakeDo/tdeck-agents/actions/workflows/ci.yml"><img src="https://github.com/CavemanMakeDo/tdeck-agents/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/CavemanMakeDo/tdeck-agents/releases"><img src="https://img.shields.io/github/v/release/CavemanMakeDo/tdeck-agents?sort=semver&color=5EC8FF" alt="Latest release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-GPL--3.0-A78BFA" alt="GPL-3.0"></a>
  <img src="https://img.shields.io/badge/hardware-LilyGO%20T--Deck-9BE15D" alt="LilyGO T-Deck">
</p>

# tdeck-agents

**Turn a LilyGO T-Deck into a pocket terminal for your own AI agents.** Type on the little
keyboard, or hold the trackball and talk. Replies come back as text and, if you want, out loud
through the deck's speaker, each agent in its own colour, voice and chime.

Most T-Decks get bought for Meshtastic. Mine had Meshtastic on it, and it turns out I'd much rather
talk to my agents than to the three people within LoRa range. So I blew it away and wrote this.

It runs entirely on your network. The deck talks to a small relay on a computer you own, and the
relay talks to whatever models you already run: Ollama, LM Studio, llama.cpp, vLLM, OpenAI, or an
agent framework with an OpenAI-compatible API. Flash it from your browser, run one setup wizard,
type a 6-digit code. No toolchain, no cloud account, no API keys on the deck.

> **What this is:** an independent passion project out of the **One Man Cave**. That's me,
> [CavemanMakeDo](https://github.com/CavemanMakeDo): one man, one cave, one dev shop. No company,
> no roadmap committee, no investors asking when the blockchain integration ships. Not affiliated
> with LilyGO, just a fan of their hardware.

---

## Contents

- [What it looks like](#what-it-looks-like)
- [Features](#features)
- [What you need](#what-you-need)
- [Quick start](#quick-start) (about 10 minutes)
- [Configuration](#configuration)
- [Using the deck](#using-the-deck)
- [How it works](#how-it-works)
- [Troubleshooting](#troubleshooting)
- [Security](#security)
- [Roadmap](#roadmap)
- [FAQ](#faq)
- [Contributing](#contributing) · [License and credits](#license-and-credits)

## What it looks like

These are real screenshots, pulled off the deck's framebuffer over USB with
[`firmware/scripts/screenshot.py`](firmware/scripts/screenshot.py), so you can grab your own. The agent
names are demo names; yours come from your config.

| | | |
|:---:|:---:|:---:|
| <img src="docs/images/chat.png" width="260" alt="Chat with an agent"><br>**Chat.** One tab per agent; a red dot means an unread reply | <img src="docs/images/listen.png" width="260" alt="Push-to-talk with a live level meter"><br>**Push-to-talk.** Hold the trackball; live mic meter | <img src="docs/images/think.png" width="260" alt="Thinking bubble"><br>**Thinking.** A bubble pulses in the agent's colour |
| <img src="docs/images/atlas.png" width="260" alt="A second agent in green"><br>**Up to six agents.** Each with its own colour | <img src="docs/images/settings.png" width="260" alt="Settings screen"><br>**Settings.** Volume, voice, brightness, sleep and more | <img src="docs/images/pair.png" width="260" alt="Pairing code screen"><br>**Pairing.** A 6-digit code you approve on the relay |

## Features

**On the deck**

- **Chat with up to six agents**, one tab each, switched with the trackball. Each agent gets its own
  colour, voice and chime, so you can tell who's talking with your eyes closed.
- **Push-to-talk.** Hold the trackball, talk (up to 20 seconds), let go. The input bar shows a red dot,
  a timer and a live level meter, so you know the mic is actually hearing you.
- **Spoken replies** through the built-in speaker, wrapped in the agent's chimes. Set it to
  *Off*, *Voice msgs* (speaks only when you spoke) or *Always*.
- **Talk by name.** "Nova, what's the weather?" goes to Nova and switches to her tab.
- **A proper settings screen:** volume, voice replies, message chime, brightness, screen sleep,
  routing, new conversation, relay address, re-pairing and Wi-Fi.
- **Slash commands** for keyboard people: `/new`, `/mute`, `/talk`, `/vol 12`, `/wifi`, `/settings`.
- **Storm Noir dark theme.** Rounded bubbles, an accent bar in the agent's colour, Wi-Fi and battery
  in the corner. It looks like a tiny sci-fi prop, which is the correct way for a gadget to look.
- **History survives a reboot.** The relay keeps the conversation and the deck reloads it on boot.
  Spoken replies are cached on the SD card.

**On the relay**

- **`tdeck-agents setup`**: an interactive wizard that asks where your models live, lists the models
  on the server, sends each agent a test message, and checks speech-to-text and text-to-speech before
  it saves anything.
- **`tdeck-agents doctor`**: checks the config and every backend it points at, with error messages
  written for humans.
- **Any OpenAI-compatible chat API**, with or without an API key (read from the environment, never
  the config file). Agent frameworks that keep their own sessions work too: send only the new message
  plus a session header.
- **Speech-to-text** over Wyoming faster-whisper (the same server Home Assistant uses) or any
  OpenAI-compatible `/v1/audio/transcriptions`.
- **Text-to-speech** through any OpenAI-compatible `/v1/audio/speech` (Kokoro-FastAPI sounds great and
  runs locally). Replies go to the deck as small MP3s, about 6 KB per second of speech.
- **mDNS discovery**, so the deck finds the relay on its own.
- **Pairing with revocable per-device tokens.** Codes expire after 10 minutes and work once.
- **Runs as a systemd user service** (`tdeck-agents service`) or in Docker (see [`deploy/`](deploy/)).

## What you need

| Thing | Notes |
|---|---|
| **LilyGO T-Deck Plus** or **T-Deck** | Built and tested on the T-Deck Plus. The original T-Deck has the same ESP32-S3, screen, keyboard, trackball, mic and speaker, so it should work, but I haven't tried one. If you do, [tell me](https://github.com/CavemanMakeDo/tdeck-agents/discussions). |
| **microSD card** (optional) | Any size. It caches spoken replies and chimes; without one you get text-only replies. |
| **A USB-C data cable** | Charge-only cables are the number one reason the web flasher "can't find" the deck. |
| **A computer for the relay** | Linux or macOS with Python 3.10+, on the same network as the deck: a home server, a Raspberry Pi 4 or 5, or the box that runs your models. |
| **A chat model** | [Ollama](https://ollama.com) is the easiest start. Anything OpenAI-compatible works. |
| **2.4 GHz Wi-Fi** | The ESP32-S3 doesn't do 5 GHz. |
| *Optional:* speech servers | [wyoming-faster-whisper](https://github.com/rhasspy/wyoming-faster-whisper) so you can talk to it, [Kokoro-FastAPI](https://github.com/remsky/Kokoro-FastAPI) so it can talk back. |

## Quick start

Three steps: run the relay, flash the deck, pair them.

```mermaid
flowchart LR
  A["1. Install the relay"] --> B["tdeck-agents setup<br/>(tests every backend)"]
  B --> C["tdeck-agents run"]
  C --> D["2. Flash the deck<br/>from the browser + Wi-Fi"]
  D --> E["Deck finds the relay<br/>and shows a code"]
  E --> F["3. tdeck-agents pair 123456"]
  F --> G(["Chat and talk"])
```

### 1. Run the relay

```sh
pipx install "tdeck-agents[all] @ git+https://github.com/CavemanMakeDo/tdeck-agents#subdirectory=relay"
tdeck-agents setup      # pick backends, add agents; it tests each one before saving
tdeck-agents run        # or: tdeck-agents service   (systemd user service, Linux)
```

`[all]` pulls in Wyoming speech-to-text and mDNS discovery. No pipx? `pip install` works the same in a
virtualenv.

The wizard looks like this (your answers after the colons):

```text
$ tdeck-agents setup

tdeck-agents 0.1.0
chat and talk to your AI agents from a LilyGO T-Deck

1. Agents
   Each agent is a chat endpoint plus a name and colour on the deck (up to 6).
? Agent 1 name [Assistant]: Nova
? Where does it run?
    1) Ollama
    2) LM Studio
    3) llama.cpp server
    4) OpenAI
    5) Something else (any OpenAI-compatible URL)
?   choose [1]: 1
? Does it need an API key? (y/n) [n]:
   models: qwen3.5:9b
? Model [qwen3.5:9b]:
? Colour [#5EC8FF]:
  ✓ Nova answered: 'ready'
? Add another agent? (y/n) [y]: n

2. Voice in (push-to-talk on the deck)
...
4. Checking everything
  ✓ speech-to-text (wyoming) answered
  ✓ text-to-speech answered (15020 bytes of audio)

Saved ~/.config/tdeck-agents/config.yaml
```

### 2. Flash the deck

Open **<https://cavemanmakedo.github.io/tdeck-agents/>** in Chrome or Edge on a desktop, plug the
T-Deck in, switch it on and click **Install**. When it's done, the page asks for your Wi-Fi and
sends it straight to the deck over USB ([Improv Wi-Fi](https://www.improv-wifi.com/serial/)). No typing
passwords on a keyboard the size of a credit card, unless you're into that.

> **Heads up:** this replaces whatever is on the deck, Meshtastic included. Want Meshtastic back
> later? Their [web flasher](https://flasher.meshtastic.org) puts it right back.

If the page can't see the deck, use a data cable, then hold the trackball down while you switch the
deck on (that's download mode) and try again.

### 3. Pair it

The deck finds the relay over mDNS and shows a 6-digit code. On the relay machine:

```sh
tdeck-agents pair 482913
```

The deck gets its own token, loads your agents, and you're in. Say hi.

> **Different VLAN or subnet?** mDNS doesn't cross routers. Set the address on the deck in
> **Settings → Relay address** (for example `192.168.1.20:8790`) and pair the same way.

## Configuration

`tdeck-agents setup` writes `~/.config/tdeck-agents/config.yaml` (or wherever `--config` or
`TDECK_AGENTS_CONFIG` points). [`relay/config.example.yaml`](relay/config.example.yaml) documents
every option. Some recipes:

**The smallest useful config:** one local agent, typing only.

```yaml
agents:
  - name: Assistant
    chat: { url: http://127.0.0.1:11434/v1/chat/completions, model: llama3.2 }
```

**The full experience:** two agents with their own voices, push-to-talk and spoken replies, all local.

```yaml
listen: { host: 0.0.0.0, port: 8790 }
mdns: true

agents:
  - name: Nova
    color: "#5EC8FF"
    chat: { url: http://127.0.0.1:11434/v1/chat/completions, model: qwen3:8b }     # Ollama
    voice: af_heart
    system_prompt: "You are Nova. You're on a tiny handheld screen: two sentences, tops."

  - name: Atlas
    color: "#9BE15D"
    chat: { url: http://127.0.0.1:1234/v1/chat/completions, model: gemma-3-12b }   # LM Studio
    voice: am_michael
    chime: [392.00, 493.88, 587.33]      # G major, because Atlas is fancy

stt: { type: wyoming, host: 127.0.0.1, port: 10300, language: en }
tts: { type: openai, url: http://127.0.0.1:8880/v1/audio/speech, model: kokoro, voice: af_heart }
```

**A hosted model**, with the key in the environment where it belongs:

```yaml
agents:
  - name: Sage
    color: "#A78BFA"
    chat:
      url: https://api.openai.com/v1/chat/completions
      model: gpt-4o-mini
      api_key_env: OPENAI_API_KEY
```

**An agent framework that keeps its own memory:** send only the new message, plus a session header
it can use to find the conversation.

```yaml
agents:
  - name: Hermes
    chat:
      url: http://127.0.0.1:8642/v1/chat/completions
      api_key_env: HERMES_API_KEY
      send_history: false
      session_header: X-Hermes-Session-Id
```

**Your own Python as an agent:** point `chat.handler` at a function and that tab answers from
your code: scripts, APIs, Home Assistant, whatever. It runs with the relay's permissions, so read the
warnings in [Customizing the relay](docs/customizing.md) first.

```yaml
agents:
  - name: House
    chat: { handler: "~/.config/tdeck-agents/house_agent.py:reply" }   # def reply(message, context) -> str
```

More recipes (llama.cpp, vLLM, OpenAI speech, Home Assistant's Whisper add-on) are on the
[Backends](docs/backends.md) page.

## Using the deck

| Do this | To |
|---|---|
| Roll the trackball left or right | Switch agents |
| Roll it up or down | Scroll the conversation |
| **Hold** the trackball | Talk; let go to send (up to 20 seconds) |
| Tap the trackball | Stop the current speech |
| Type, then Enter | Send a message |
| Enter on an empty line | Open Settings |

| Setting | Values |
|---|---|
| Volume | 0 to 21; plays a chime as you change it |
| Voice replies | Off · Voice msgs (only when you talked) · Always |
| Message chime | Plays the agent's chime when a text-only reply lands |
| Brightness | 1 to 16 |
| Screen sleep | 30 s · 1 min · 5 min · Never |
| Keyboard light | **Alt+B** on the keyboard toggles it (see below) |
| Talk to | This tab · By name ("Atlas, ...") |
| New conversation · Relay address · Pair again · Change Wi-Fi | Exactly what they say |

**About the keyboard light:** the T-Deck's keyboard has its own little chip, and the firmware LilyGO
ships on it ignores brightness commands from the main board. On my T-Deck Plus and original T-Deck,
**Alt+B** is the only switch, so that's what Settings tells you.

The full tour, including the SD card layout and the USB serial commands, is in
[Using the deck](docs/using-the-deck.md).

## How it works

The deck is deliberately dumb: it draws, records and plays. The relay does the rest. It keeps each
agent's conversation, turns your voice into text, asks the agent, and turns the reply into speech.

```mermaid
flowchart LR
  subgraph deck ["T-Deck (ESP32-S3)"]
    K["Keyboard + trackball"] --> UI["Chat UI"]
    M["ES7210 mic"] --> UI
    UI --> SP["Speaker + SD cache"]
  end
  subgraph relay ["tdeck-agents relay (Python)"]
    API["HTTP API :8790"] --> ST[("History, paired decks")]
    API --> W["Workers"]
  end
  UI <-- "Wi-Fi: JSON + MP3, bearer token" --> API
  W --> C["Chat<br/>/v1/chat/completions"]
  W --> S["Speech-to-text<br/>Wyoming or /v1/audio/transcriptions"]
  W --> T["Text-to-speech<br/>/v1/audio/speech"]
```

Here's what happens when you hold the trackball and ask something:

```mermaid
sequenceDiagram
  autonumber
  participant D as T-Deck
  participant R as Relay
  participant S as Speech-to-text
  participant A as Agent (chat API)
  participant T as Text-to-speech
  D->>R: POST /v1/voice (16 kHz PCM)
  R->>S: transcribe
  S-->>R: "what's a good name for a chicken?"
  R-->>D: your words, as a chat bubble
  R->>A: history + new message
  A-->>R: reply text
  R-->>D: reply event (long-poll on /v1/events)
  R->>T: speak it in the agent's voice
  T-->>R: audio
  R-->>D: "audio ready" event
  D->>R: GET /v1/audio (MP3 with chimes)
  Note over D: plays it and caches it on the SD card
```

A few design choices, and why:

- **Long-polling instead of WebSockets.** It's boring, it survives flaky Wi-Fi, and the ESP32 doesn't
  have to babysit a socket.
- **MP3, not WAV.** A 26-second reply is about 157 KB instead of well over a megabyte. Over ESP32
  Wi-Fi, you feel that.
- **The relay owns the keys and the history.** Lose the deck and you revoke one token. Nothing of
  value lives on it.
- **One relay, many backends.** Your agents don't need to know the deck exists.

The relay API, pairing flow and on-disk state are documented in [Architecture](docs/architecture.md).

## Troubleshooting

Start with `tdeck-agents doctor` on the relay. On the deck, open the USB serial port at 115200 baud
and type `show`. The usual suspects:

| Symptom | Fix |
|---|---|
| Web flasher can't see the deck | Use a data cable, not a charge-only one. Hold the trackball while switching on (download mode). |
| Stuck on "Joining Wi-Fi..." | Wrong password or a 5 GHz-only network. **Settings → Change Wi-Fi**; `scan` over serial lists what the deck can see. |
| "Looking for the relay..." forever | Relay not running, no `[mdns]` extra, or a different VLAN. Set **Settings → Relay address**. |
| "Can't reach the relay" | A firewall between them. Allow TCP 8790 from the deck to the relay. |
| An agent "couldn't answer" | The model's down or the model name is wrong. `tdeck-agents doctor` will say which. |
| "(didn't catch that)" | Speech-to-text heard nothing useful. Talk closer, and check `stt` with `doctor`. |
| No spoken replies | Voice replies set to Off, no SD card, or `tts: none`. |

The full list is on the [Troubleshooting](docs/troubleshooting.md) page. Still stuck? Open a
[Q&A discussion](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/q-a) with your
`doctor` output, after taking any keys out of it.

## Security

The short version: **keep the relay on your LAN.** It speaks plain HTTP. Decks authenticate with
per-device bearer tokens issued at pairing. Admin commands only work from the relay machine itself,
with an admin token kept in a `0600` file. API keys stay on the relay and come from environment
variables, not the config. The deck stores its Wi-Fi password and token in flash, so treat a lost
deck like a lost key: `tdeck-agents revoke <name>`.

Found a hole? Please report it privately; see [SECURITY.md](SECURITY.md).

## Roadmap

What I want to build next, roughly in order (the full list is on the [Roadmap](docs/roadmap.md) page):

- [ ] More themes, chosen from the relay config or on the deck
- [ ] Battery warnings and a charging indicator
- [ ] Replay the last spoken reply
- [ ] Notifications pushed to the deck (Home Assistant, webhooks)
- [ ] Hands-free wake word on the relay side
- [ ] Offline message queue on the SD card
- [ ] Per-agent avatars
- [ ] A Docker image on GHCR

Got a better idea? [Pitch it](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/ideas).

## FAQ

**Does it need the internet?** No. If your models, speech-to-text and text-to-speech are local, nothing
leaves your network. The web flasher needs the internet once, to download the firmware.

**Can I still use Meshtastic?** Not at the same time; this replaces the firmware. You can flash
Meshtastic back whenever you like.

**Does it work without an SD card?** Yes. You get text replies; spoken replies need somewhere to put
the audio.

**Can I use it away from home?** The deck has to reach the relay, so a VPN back home, or a relay
somewhere both can reach, does the job. Don't expose the relay to the internet.

**Why a relay? Why not call the model straight from the deck?** Because then your API keys, history
and speech pipeline would all live on a pocket-sized gadget you'll eventually leave on a bus. Also,
speech-to-text on an ESP32 is a fun way to spend a weekend and a terrible way to have a conversation.

**Battery life?** Not measured properly yet. Screen sleep helps a lot. Numbers welcome.

## Contributing

Bug reports, ideas, themes, PRs and "it works on my original T-Deck" reports are all welcome. Start with
[CONTRIBUTING.md](CONTRIBUTING.md). Commits follow [Conventional Commits](https://www.conventionalcommits.org)
so [release-please](https://github.com/googleapis/release-please) can write the changelog. Building the
firmware yourself is covered in [Building from source](docs/building.md).

Be decent to each other: [Code of Conduct](CODE_OF_CONDUCT.md).

## License and credits

[GPL-3.0](LICENSE). Fork it, mod it, ship it. Just keep it open.

Built on [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI), [ArduinoJson](https://arduinojson.org),
[ESP32-audioI2S](https://github.com/esphome/ESP32-audioI2S), Espressif's ES7210 driver (MIT),
[ESP Web Tools](https://esphome.github.io/esp-web-tools/), [Improv Wi-Fi](https://www.improv-wifi.com),
[Wyoming](https://github.com/rhasspy/wyoming) and [python-zeroconf](https://github.com/python-zeroconf/python-zeroconf).
LilyGO made the hardware; they have nothing to do with this project.

<p align="center"><sub>Built in the One Man Cave. Caveman make do.</sub></p>
