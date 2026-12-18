# Customizing the relay

The relay is meant to be bent to your setup. There are three levels, from "edit a YAML file" to
"write your own relay", and the further down you go, the more of the safety net is yours to hold.

| Level | You change | Good for |
|---|---|---|
| 1. Config | `config.yaml` | Agents, models, prompts, colours, voices, chimes, ports |
| 2. Python agents | A `.py` file with one function | A tab that answers from your own code: scripts, APIs, Home Assistant, a database |
| 3. Your own relay | Anything that speaks the [relay API](architecture.md#the-relay-api) | A different language, a different server, a mad science experiment |

## 1. Config

Everything in [`relay/config.example.yaml`](../relay/config.example.yaml): per-agent `system_prompt`,
`history`, `voice`, `chime` notes, extra `headers`, session handling for agent frameworks, the speech
servers, and `tts.boost` (on by default: re-masters speech for the deck's small speaker with ffmpeg).
Restart the relay after editing, and run `tdeck-agents doctor` to check it.

## 2. Python agents (`chat.handler`)

Instead of a chat URL, give an agent a Python function. The relay calls it with what you typed (or
said), and whatever it returns shows up on the deck, spoken in the agent's voice like any other reply.

```yaml
agents:
  - name: House
    color: "#FBBF24"
    voice: bf_emma
    chat: { handler: "~/.config/tdeck-agents/house_agent.py:reply" }   # or "my_package.agents:reply"
```

```python
def reply(message: str, context: dict) -> str:
    # context: agent, name, session, system_prompt, history ([{"role", "content"}, ...], oldest first)
    if "time" in message.lower():
        import time
        return time.strftime("It's %-I:%M %p.")
    return f"{context['name']} here. I only know the time, sorry."
```

A fuller example, which reads Home Assistant sensors with only the standard library, is in
[`relay/examples/house_agent.py`](../relay/examples/house_agent.py). Copy it next to your config and
point an agent at it.

The rules:

- **It's called once per message**, from that agent's worker thread, so a slow function only holds
  up its own tab. Take as long as you need; the deck shows the thinking bubble.
- **Return a string.** Markdown is fine; it's cleaned up before it's spoken.
- **Raise an exception** and the deck shows "couldn't answer", with the error in the relay log.
  A file that fails to load does the same, and the relay keeps running for the other agents.
- **The relay keeps the history**, and hands you the last `history` messages in `context`.
- **Imports** come from the relay's environment. With pipx: `pipx inject tdeck-agents requests`.
- **Changes need a relay restart**: the file is loaded once and cached.

### ⚠️ Read this before you load code

- **A handler runs as the relay**, with the same user, files, network and environment variables, API
  keys included. Only point `handler` at code you wrote or have read. A handler from a stranger's gist
  is a stranger with a shell on your server.
- **Anyone who can message the agent can trigger the code.** That's your paired decks, which is why
  pairing exists. If your handler does things (flips switches, runs commands, sends messages), treat
  every message as untrusted input: allow-list actions, never `eval` or `os.system` what you're told,
  and ask for confirmation on anything destructive.
- **Voice input is fuzzy.** "Turn off the lights" and "turn off the lifts" are one bad transcription
  apart. Don't wire voice straight to anything you'd hate to have happen by accident.
- **Keep secrets in the environment** (`os.environ["HA_TOKEN"]`), not in the file, and never in
  `config.yaml` if you share it.
- **Keep the relay off the internet.** That was true before Python agents; it's more true now.

## 3. Your own relay

The deck doesn't care what's on the other end, as long as it speaks the [relay API](architecture.md#the-relay-api):
`/v1/agents`, `/v1/send`, `/v1/voice`, `/v1/events` (long poll), `/v1/history`, `/v1/audio/<seq>.mp3`,
`/v1/sound/<agent>-<in|out>.wav`, and the pairing calls. It's plain HTTP and JSON, about a dozen routes.
The Python relay in [`relay/src/tdeck_agents/server.py`](../relay/src/tdeck_agents/server.py) is the reference.

If you build one:

- **Implement pairing properly.** Per-device tokens, codes that expire and work once, a 401 for
  unknown tokens (the deck re-pairs on a 401). Don't make it "accept any token" for convenience.
- **Serve MP3** for spoken replies (mono is plenty) and small WAVs for chimes.
- **Hold `/v1/events` open** until there's news or `wait` seconds pass; that's what keeps the deck snappy.
- **Mind the tiny screen:** short replies, plain text.

Built something neat? Show it off in
[Show and tell](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/show-and-tell).
