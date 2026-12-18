# tdeck-agents relay

The relay that sits between a [tdeck-agents](https://github.com/CavemanMakeDo/tdeck-agents) T-Deck and
your AI: any OpenAI-compatible chat endpoint (Ollama, LM Studio, llama.cpp, vLLM, OpenAI, ...), plus
optional speech-to-text (Wyoming faster-whisper or OpenAI-compatible) and text-to-speech
(Kokoro-FastAPI or OpenAI-compatible).

```sh
pipx install "tdeck-agents[all]"
tdeck-agents setup      # pick backends, add agents, test them, write the config
tdeck-agents run        # or: tdeck-agents service
tdeck-agents pair 123456
```

Full docs: <https://github.com/CavemanMakeDo/tdeck-agents/wiki>. License: GPL-3.0-only.
