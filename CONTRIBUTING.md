# Contributing to tdeck-agents

Thanks for wanting to help! Bug reports, backend recipes, themes, docs and code are all welcome.

## Ground rules

- Be kind: see the [Code of Conduct](CODE_OF_CONDUCT.md).
- Questions and ideas go to [Discussions](https://github.com/CavemanMakeDo/tdeck-agents/discussions);
  bugs and concrete features to [Issues](https://github.com/CavemanMakeDo/tdeck-agents/issues).
- Security problems: report them [privately](https://github.com/CavemanMakeDo/tdeck-agents/security/advisories/new).
- Never paste API keys, tokens, Wi-Fi passwords or your home addresses into issues, logs or commits.

## Conventional Commits

Releases are cut by [release-please](https://github.com/googleapis/release-please) from commit
messages, so PR titles (squash-merged) must be Conventional Commits:

```
feat(firmware): add a battery warning
fix(relay): retry Wyoming when the server restarts
docs: add an LM Studio recipe
```

Types: `feat`, `fix`, `perf`, `docs`, `refactor`, `test`, `build`, `ci`, `chore`, `revert`. Scopes:
`firmware`, `relay`, `flasher`, `docs`. A `!` after the type (or `BREAKING CHANGE:` in the body) marks a
breaking change.

## Relay (Python)

```sh
cd relay
python -m venv .venv && . .venv/bin/activate
pip install -e ".[dev]"
ruff check src tests && pytest -q
tdeck-agents --config ./my-config.yaml run -v
```

The tests run the whole relay against fake chat, speech-to-text and text-to-speech servers: no models needed.

## Firmware (PlatformIO)

```sh
pip install platformio
pio run -d firmware -e tdeck                    # build
pio run -d firmware -e tdeck -t upload          # flash over USB
pio device monitor -b 115200                    # serial: show | set <key> <value> | mic | scan | reboot
```

It targets arduino-esp32 2.0.9 (`espressif32@6.3.0`), which the T-Deck's ES7210 microphone driver needs.
`firmware/scripts/merge-bin.sh` builds the single image the web flasher installs.

## Pull requests

- Keep PRs focused; say how you tested (and on which deck: T-Deck or T-Deck Plus).
- CI must pass: relay tests on Python 3.10 to 3.13 and a firmware build.
- By contributing you agree your work is licensed under the project's [GPL-3.0](LICENSE).
