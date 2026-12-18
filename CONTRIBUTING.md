# Contributing to tdeck-agents

First off: thanks. This is a one-man shop (hi, I'm the man, this is the cave), so every bug report,
recipe, screenshot and PR genuinely makes the project better.

You don't need to write code to help. Some of the most useful contributions are:

| You could... | Where |
|---|---|
| Report something broken | [Bug report](https://github.com/CavemanMakeDo/tdeck-agents/issues/new?template=bug_report.yml) |
| Tell me it works (or doesn't) on your deck, especially an **original T-Deck** | [Hardware report](https://github.com/CavemanMakeDo/tdeck-agents/issues/new?template=hardware_report.yml) |
| Share a backend recipe that worked: vLLM, LocalAI, some agent framework | [Show and tell](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/show-and-tell), or a PR to [`docs/backends.md`](docs/backends.md) |
| Pitch a feature | [Ideas](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/ideas) first, then a [feature request](https://github.com/CavemanMakeDo/tdeck-agents/issues/new?template=feature_request.yml) |
| Fix docs: a typo, a confusing step, a missing troubleshooting row | A PR straight to `docs/` |
| Pick up something small | [`good first issue`](https://github.com/CavemanMakeDo/tdeck-agents/labels/good%20first%20issue) and [`help wanted`](https://github.com/CavemanMakeDo/tdeck-agents/labels/help%20wanted) |

Questions about getting your setup working go to [Q&A](https://github.com/CavemanMakeDo/tdeck-agents/discussions/categories/q-a),
not issues. Security holes go to a [private report](https://github.com/CavemanMakeDo/tdeck-agents/security/advisories/new),
never a public issue (see [SECURITY.md](SECURITY.md)).

**One hard rule:** never paste API keys, tokens, Wi-Fi passwords or your home network addresses into
issues, logs, screenshots or commits. `doctor` output is great; scrub it first.

## How a change gets in

```mermaid
flowchart LR
  A["Fork, then branch<br/>off main"] --> B["Make the change<br/>+ tests or a hardware check"]
  B --> C["Open a PR<br/>title = Conventional Commit"]
  C --> D{"CI: relay tests,<br/>firmware build, PR title"}
  D -- red --> B
  D -- green --> E["Review"]
  E --> F["Squash-merge to main"]
  F --> G["release-please adds it<br/>to the next release"]
```

1. **Fork** the repo and create a branch: `feat/battery-warning`, `fix/wyoming-retry`, whatever reads well.
2. **Make the change.** Keep it focused: one PR, one idea. Big or design-y changes? Open an issue or
   an Ideas discussion first so we agree on the shape before you sink a weekend into it.
3. **Open a pull request** against `main`. The template asks what changed and how you tested it.
4. **CI has to pass.** That's the relay's lint, format check and tests on Python 3.10, 3.12 and 3.13,
   a firmware build, and a check that the PR title is a Conventional Commit.
5. **Review.** I'll look as soon as the cave allows. Conversations need to be resolved before merging.
6. **Squash-merge.** The PR title becomes the commit on `main`, and [release-please](https://github.com/googleapis/release-please)
   turns those commits into the changelog and the next version.

`main` is protected: no direct pushes, no force-pushes, linear history, and every check above must be
green.

## PR titles: Conventional Commits

Since PRs are squash-merged, **the PR title is what lands on `main`** and what release-please reads.
Individual commits on your branch can say whatever you like.

```
feat(firmware): add a battery warning
fix(relay): retry Wyoming when the server restarts
docs: add an LM Studio recipe
```

| Type | Means | Shows in the changelog |
|---|---|---|
| `feat` | Something new for users | Yes, and bumps the minor version |
| `fix` | A bug fix | Yes, and bumps the patch version |
| `perf` | Faster or lighter | Yes |
| `docs` | Docs only | Yes |
| `refactor`, `test`, `build`, `ci`, `chore` | Housekeeping | No |

Scopes: `firmware`, `relay`, `flasher`, `docs`, `ci`. Breaking change? Add `!` (`feat(relay)!: ...`)
and explain it in the PR description.

## Working on the relay (Python)

```sh
cd relay
python -m venv .venv && . .venv/bin/activate
pip install -e ".[dev]"
ruff check src tests && ruff format --check src tests && pytest -q
```

The tests spin up the whole relay against fake chat, speech-to-text and text-to-speech servers, so you
don't need a GPU, a model or a deck. To try it for real:

```sh
tdeck-agents --config ./my-config.yaml doctor
tdeck-agents --config ./my-config.yaml run -v
```

New backend type or config option? Add a test in `relay/tests/` and document it in
[`relay/config.example.yaml`](relay/config.example.yaml) and [`docs/backends.md`](docs/backends.md).

## Working on the firmware (PlatformIO)

```sh
pip install platformio
pio run -d firmware -e tdeck                    # build
pio run -d firmware -e tdeck -t upload          # flash over USB (keeps the deck's settings)
pio device monitor -b 115200                    # serial console: show, scan, mic, set ..., demo ..., reboot
```

It targets arduino-esp32 2.0.9 (`espressif32@6.3.0`) on purpose: the T-Deck's ES7210 mic uses the
legacy I2S TDM driver from that core. Please don't bump it without testing push-to-talk on a real deck.

**Changed something visible?** Include before and after screenshots. You don't need a camera:

```sh
pip install pyserial
python firmware/scripts/screenshot.py /dev/ttyACM0 after.png --demo chat --scale 2
```

Hardware PRs should say which deck you tested on (T-Deck or T-Deck Plus) and what you checked: typing,
push-to-talk, spoken replies, Wi-Fi setup, pairing. CI can build the firmware but it can't hold the
trackball down.

## Docs and the wiki

The wiki is generated: everything in [`docs/`](docs/) is copied to the
[wiki](https://github.com/CavemanMakeDo/tdeck-agents/wiki) on every merge to `main`. So edit `docs/` in
a PR; edits made directly in the wiki get overwritten.

## Releases (maintainer notes)

release-please keeps a release PR open (`chore(main): release x.y.z`) that collects merged changes.
Merging it tags the release, builds the firmware, attaches the firmware images and the relay package,
and redeploys the web flasher on GitHub Pages. PRs opened by GitHub Actions don't trigger CI on their
own, so the release PR gets merged by the maintainer once `main` is green.

## License

By contributing, you agree your work is licensed under the project's [GPL-3.0](LICENSE). Be decent to
each other: [Code of Conduct](CODE_OF_CONDUCT.md).
