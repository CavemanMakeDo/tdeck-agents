# Architecture

Two pieces: firmware on the deck, and a Python relay on a machine you own. The deck never talks to a
model directly. That's on purpose: it keeps keys, history and the speech pipeline off a gadget that
lives in your pocket.

```mermaid
flowchart LR
  subgraph deck ["T-Deck (ESP32-S3, firmware/)"]
    direction TB
    IN["Keyboard (I2C) · trackball · ES7210 mic"] --> UI["UI task<br/>TFT_eSPI sprite, 320x240"]
    NET["Poll + send tasks<br/>HTTP, long poll"] <--> UI
    UI --> AU["Audio task<br/>MP3 → MAX98357A"]
    AU <--> SD[("SD card<br/>/tdeck-agents/")]
  end
  subgraph relay ["Relay (relay/, Python 3.10+)"]
    direction TB
    H["HTTP server :8790"] --> Q["One worker per agent<br/>(replies stay in order)"]
    H <--> S[("state_dir<br/>history.jsonl · conversations.json<br/>devices.json · admin-token · audio/")]
    Q --> S
  end
  NET <-- "JSON + MP3<br/>Authorization: Bearer" --> H
  Q --> C["Chat: /v1/chat/completions"]
  H --> STT["STT: Wyoming / OpenAI"]
  Q --> TTS["TTS: /v1/audio/speech"]
```

## The relay API

Plain HTTP on your LAN (see [SECURITY.md](../SECURITY.md)). Every device call carries
`Authorization: Bearer <device token>`.

| Call | Does |
|---|---|
| `GET /v1/agents` | The agents (`id`, `name`, `color`), the theme, and whether STT and TTS are on |
| `POST /v1/send` `{"agent", "text", "speak"}` | Queue a typed message; returns its `seq` |
| `POST /v1/voice?agent=<id\|auto>&speak=1` | Body: signed 16-bit, 16 kHz, mono PCM. Transcribes, routes, queues; returns `seq`, `text`, `agent` |
| `POST /v1/new` `{"agent"}` | Start that agent's conversation fresh |
| `GET /v1/events?since=N&wait=25` | Long poll: returns as soon as there's anything after `N` (or after `wait` seconds, max 55) |
| `GET /v1/history?agent=<id>&n=30` | The last messages, for the deck to redraw after a reboot |
| `GET /v1/audio/<seq>.mp3` | A reply, spoken, with the agent's chimes |
| `GET /v1/sound/<agent>-<in\|out>.wav` | The agent's chimes on their own |

No token needed: `GET /v1/health`, `POST /v1/pair/start`, `GET /v1/pair/status?pair_id=...`.

Admin calls (`/v1/admin/pair`, `/v1/admin/devices`, `/v1/admin/revoke`) only answer on loopback, with
`X-Admin-Token` from `<state_dir>/admin-token`. The CLI uses them; you shouldn't need to. If the
relay is bound to a single LAN address, it also listens on `127.0.0.1` so the CLI can still reach it.

**Events** look like `{"seq", "ts", "agent", "role", "text"}` where `role` is `user`, `agent`,
`system` or `audio`. An `audio` event carries `ref`, the `seq` of the reply whose speech just became
ready. That's how the deck knows to fetch the MP3.

## Pairing

```mermaid
sequenceDiagram
  participant D as Deck
  participant R as Relay
  participant U as You (on the relay machine)
  D->>R: POST /v1/pair/start {"device": "tdeck-agents"}
  R-->>D: pair_id + 6-digit code
  Note over D: shows the code
  U->>R: tdeck-agents pair 482913
  loop every few seconds
    D->>R: GET /v1/pair/status?pair_id=...
  end
  R-->>D: approved + token (handed over exactly once)
  Note over D: saves the token, loads the agents
```

Codes last 10 minutes and work once; at most 3 can be pending, so nobody can flood the relay with
pairing requests. A `401` from any call sends the deck back to pairing. That's what happens after
`tdeck-agents revoke`.

## Conversations

The relay keeps a short history per agent (`history:` in the config, 20 messages by default) and
sends it with each message. After 6 hours without a message, an agent starts a fresh conversation
on its own; `/new` or **Settings → New conversation** does it right away.

Backends that keep their own memory (agent frameworks with sessions) set `send_history: false` and a
`session_header`. The relay then sends only the new message, plus a session id that stays stable for
the conversation.

## Speech

- **In:** the deck records 16 kHz mono from the ES7210 while you hold the trackball (20 seconds
  max), then posts it raw. The relay sends it to Wyoming faster-whisper or an OpenAI-compatible
  transcription endpoint.
- **Out:** the relay strips markdown, links and emoji from the reply, asks the TTS server for speech
  in the agent's voice, adds the agent's rising chime before and falling chime after, and encodes a
  mono MP3. That's about 6 KB per second of speech. The deck caches it at `/tdeck-agents/audio/`
  on the SD card.
- **Chimes** are generated from each agent's `chime:` notes (or a default per tab) as tiny WAVs the
  deck caches in `/tdeck-agents/sounds/`.

## The firmware

One sketch, `firmware/src/main.cpp`, built with PlatformIO on arduino-esp32 2.0.9. Roughly:

- **Display:** TFT_eSPI drawing into a full-screen 16-bit sprite in PSRAM, pushed in one go, so no
  flicker. The Storm Noir background is pre-rendered once.
- **Tasks:** the main loop handles input and drawing. A poll task does the long poll and history, a
  send task posts messages and recordings so typing never waits on the network, and an audio task
  (on the other core) plays MP3s and chimes through ESP32-audioI2S.
- **Settings** live in NVS (namespace `tdeck-agents`), so they survive reflashing the same firmware.
  The web flasher's "erase" wipes them.
- **Serial** at 115200 doubles as an [Improv Wi-Fi](https://www.improv-wifi.com/serial/) endpoint and
  a small command line. See [Building from source](building.md#serial-commands-115200-baud).
