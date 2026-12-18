# Quick start

## 1. The relay

The relay runs on any always-on Linux or macOS machine on the same network as the deck: a home
server, a Raspberry Pi 4/5, the box that runs your models.

```sh
pipx install "tdeck-agents[all]"     # [all] = Wyoming speech-to-text + mDNS discovery
tdeck-agents setup
```

Not on PyPI yet? Install from GitHub:
`pipx install "tdeck-agents[all] @ git+https://github.com/CavemanMakeDo/tdeck-agents#subdirectory=relay"`

The wizard asks for:

1. **Agents**: a name, a colour and where the model runs (Ollama, LM Studio, llama.cpp, OpenAI or any
   OpenAI-compatible URL). It lists the server's models and sends a test message.
2. **Speech-to-text** for push-to-talk: Wyoming faster-whisper, an OpenAI-compatible transcription
   API, or none (typing only).
3. **Text-to-speech** for spoken replies: Kokoro-FastAPI, an OpenAI-compatible speech API, or none.

Then run it:

```sh
tdeck-agents run            # in a terminal, or:
tdeck-agents service        # systemd user service; add `loginctl enable-linger $USER` to keep it up
```

Docker instead? See [`deploy/`](../deploy/).

## 2. The deck

Open **<https://cavemanmakedo.github.io/tdeck-agents/>** in Chrome or Edge on a desktop, plug the
T-Deck in over USB-C, switch it on and click **Install**. When flashing finishes, the page asks for
your Wi-Fi name and password and sends them to the deck. The deck needs 2.4 GHz Wi-Fi.

No browser flashing? Type the Wi-Fi on the deck's keyboard when it asks instead.

If the page can't see the deck, hold the trackball down while you switch it on (download mode) and
try again.

## 3. Pairing

The deck finds the relay over mDNS and shows a 6-digit code. On the relay machine:

```sh
tdeck-agents pair 123456
```

The deck gets its own token and loads your agents. If it can't find the relay (mDNS blocked between
networks), set the address in **Settings → Relay address** (for example `192.168.1.20:8790`).

`tdeck-agents devices` lists paired decks and `tdeck-agents revoke <name>` unpairs one.
