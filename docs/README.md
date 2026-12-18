# tdeck-agents docs

These pages are also published to the [wiki](https://github.com/CavemanMakeDo/tdeck-agents/wiki).

| Page | What's in it |
|---|---|
| [Quick start](quick-start.md) | Relay, flashing and pairing, start to finish |
| [Backends](backends.md) | Recipes: Ollama, LM Studio, llama.cpp, OpenAI, agent APIs, Whisper, Kokoro |
| [Using the deck](using-the-deck.md) | Controls, settings, commands, the SD card |
| [Troubleshooting](troubleshooting.md) | Symptoms and fixes |
| [Building from source](building.md) | PlatformIO, flashing over USB, serial commands |
| [Roadmap](roadmap.md) | What's next |

```mermaid
flowchart TD
  A[Install the relay] --> B[tdeck-agents setup]
  B --> C[tdeck-agents run]
  C --> D[Flash the deck in the browser]
  D --> E[Wi-Fi from the web page]
  E --> F[Deck finds the relay over mDNS]
  F --> G[tdeck-agents pair CODE]
  G --> H[Chat and talk]
```
