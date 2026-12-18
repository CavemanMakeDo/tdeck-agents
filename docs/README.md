# tdeck-agents docs

Everything past the [README](../README.md). These pages are mirrored to the
[wiki](https://github.com/CavemanMakeDo/tdeck-agents/wiki) on every merge, so edit them here, in a PR.

| Page | What's in it |
|---|---|
| [Quick start](quick-start.md) | Relay, flashing and pairing, start to finish |
| [Backends](backends.md) | Recipes: Ollama, LM Studio, llama.cpp, vLLM, OpenAI, agent APIs, Whisper, Kokoro |
| [Using the deck](using-the-deck.md) | Controls, settings, commands, the SD card |
| [Customizing the relay](customizing.md) | Python agents, your own relay, and the safety notes that go with them |
| [Architecture](architecture.md) | How the pieces fit: the relay API, pairing, speech, the firmware |
| [Troubleshooting](troubleshooting.md) | Symptoms and fixes, including the weird ones |
| [Building from source](building.md) | PlatformIO, flashing over USB, serial commands, screenshots |
| [Roadmap](roadmap.md) | What's next, and where to pitch ideas |

```mermaid
flowchart TD
  A[Install the relay] --> B[tdeck-agents setup]
  B --> C[tdeck-agents run]
  C --> D[Flash the deck in the browser]
  D --> E[Wi-Fi from the web page]
  E --> F[Deck finds the relay over mDNS]
  F --> G[tdeck-agents pair CODE]
  G --> H[Chat and talk]
  F -. different VLAN .-> I[Settings → Relay address]
  I --> G
```
