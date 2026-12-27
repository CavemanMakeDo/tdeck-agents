# Backends

Every agent needs a chat endpoint. Speech-to-text and text-to-speech are optional and shared by all
agents (each agent can pick its own TTS voice).

## Chat

Any server with an OpenAI-compatible `POST /v1/chat/completions`.

| Server | `chat.url` | Notes |
|---|---|---|
| Ollama | `http://127.0.0.1:11434/v1/chat/completions` | `model: llama3.2` (anything you've pulled) |
| LM Studio | `http://127.0.0.1:1234/v1/chat/completions` | Start the local server in LM Studio |
| llama.cpp | `http://127.0.0.1:8080/v1/chat/completions` | `llama-server -m model.gguf` |
| vLLM | `http://127.0.0.1:8000/v1/chat/completions` | |
| OpenAI | `https://api.openai.com/v1/chat/completions` | `api_key_env: OPENAI_API_KEY` |

The relay keeps each conversation and sends the last `history` messages with a short system prompt
that suits a small screen. Change it per agent with `system_prompt`.

### Agents that keep their own sessions

Some agent frameworks expose an OpenAI-compatible API but track the conversation themselves, keyed by a
header. Send only the new message, plus the session header:

```yaml
- name: Hermes
  chat:
    url: http://127.0.0.1:8642/v1/chat/completions
    api_key_env: HERMES_API_KEY
    send_history: false
    session_header: X-Hermes-Session-Id
```

`headers:` adds any other header; `{session}` in a value becomes the conversation's id.

Reasoning models' `<think>...</think>` blocks are removed before replies reach the deck.

## Speech-to-text

**Wyoming faster-whisper** (recommended, local). Home Assistant's Whisper add-on speaks it, or run the
container:

```sh
docker run -d -p 10300:10300 -v whisper:/data rhasspy/wyoming-whisper --model base-int8 --language en
```

```yaml
stt: { type: wyoming, host: 127.0.0.1, port: 10300, language: en }
```

**OpenAI-compatible** (`/v1/audio/transcriptions`: OpenAI, faster-whisper-server, LocalAI):

```yaml
stt: { type: openai, url: https://api.openai.com/v1/audio/transcriptions, model: whisper-1, api_key_env: OPENAI_API_KEY }
```

**faster-whisper-server** (local, OpenAI-compatible). Install it and give it a small config file that
names the model `whisper-1`, so the relay config below stays the same shape as OpenAI's:

```sh
pip install faster-whisper-server "av<19"
```

```yaml
# faster-whisper.yaml
models:
  - name: whisper-1
    path: tiny.en          # English-only; for other languages drop the .en (see below), or use base/small for accuracy
    model_options: { device: cpu, compute_type: int8 }
```

```sh
faster-whisper-server --config faster-whisper.yaml --host 127.0.0.1 --port 8000
```

```yaml
stt: { type: openai, url: http://127.0.0.1:8000/v1/audio/transcriptions, model: whisper-1, language: en }
```

No API key is needed. The model downloads on the first request, so the first transcription (or the
first `tdeck-agents doctor` run) takes a while; after that it's cached. The `av<19` pin matters for
now: PyAV 19 breaks faster-whisper's audio decoding, and every transcription fails with a 500.

For a language other than English, a multilingual model alone isn't enough: the relay sends
`language: en` by default, even if you leave the line out. Set `language:` in the `stt:` block to
your language code, or `language: ""` to let Whisper auto-detect.

Port 8000 is also vLLM's default (see the chat table above), so change the port in both commands
if you run both.

## Text-to-speech

**Kokoro-FastAPI** (local, natural voices):

```sh
docker run -d -p 8880:8880 ghcr.io/remsky/kokoro-fastapi-cpu:latest
```

```yaml
tts: { type: openai, url: http://127.0.0.1:8880/v1/audio/speech, model: kokoro, voice: af_heart }
```

Give each agent its own voice with `voice:` on the agent (`am_michael`, `bf_emma`, ...).

**OpenAI**: `url: https://api.openai.com/v1/audio/speech`, `model: tts-1`, `voice: alloy`,
`api_key_env: OPENAI_API_KEY`.

## Checking it all

```sh
tdeck-agents doctor
```

sends each agent a test message, transcribes a second of silence and speaks one word.
