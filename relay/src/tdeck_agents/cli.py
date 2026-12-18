"""tdeck-agents: setup wizard, relay server and device pairing.

tdeck-agents setup              interactive: pick backends, add agents, test, write the config
tdeck-agents run                start the relay
tdeck-agents pair 123456        approve the deck showing that code
tdeck-agents devices            list paired decks       tdeck-agents revoke <name>
tdeck-agents doctor             check the config and every backend it points at
tdeck-agents service            install a systemd user service (Linux)
"""

from __future__ import annotations

import argparse
import json
import logging
import os
import shutil
import subprocess
import sys
import textwrap
import urllib.error
import urllib.request
from pathlib import Path

import yaml

from . import __version__, backends, config

C = {
    "cyan": "\033[38;2;94;200;255m",
    "violet": "\033[38;2;167;139;250m",
    "green": "\033[38;2;155;225;93m",
    "red": "\033[38;2;255;107;91m",
    "dim": "\033[38;2;154;164;178m",
    "bold": "\033[1m",
    "off": "\033[0m",
}
if not sys.stdout.isatty() or os.environ.get("NO_COLOR"):
    C = {k: "" for k in C}

CHAT_PRESETS = [
    ("Ollama", "http://127.0.0.1:11434/v1/chat/completions"),
    ("LM Studio", "http://127.0.0.1:1234/v1/chat/completions"),
    ("llama.cpp server", "http://127.0.0.1:8080/v1/chat/completions"),
    ("OpenAI", "https://api.openai.com/v1/chat/completions"),
    ("Something else (any OpenAI-compatible URL)", ""),
]


def say(msg="", color="", end="\n"):
    print(f"{C.get(color, '')}{msg}{C['off'] if color else ''}", end=end)


def ok(msg):
    say(f"  ✓ {msg}", "green")


def bad(msg):
    say(f"  ✗ {msg}", "red")


def ask(prompt, default=""):
    hint = f" {C['dim']}[{default}]{C['off']}" if default != "" else ""
    try:
        got = input(f"{C['cyan']}?{C['off']} {prompt}{hint}: ").strip()
    except EOFError:
        got = ""
    return got or default


def choose(prompt, options, default=0):
    say(f"{C['cyan']}?{C['off']} {prompt}")
    for i, o in enumerate(options):
        say(f"    {i + 1}) {o}", "dim" if i != default else "")
    while True:
        got = ask("  choose", str(default + 1))
        if got.isdigit() and 1 <= int(got) <= len(options):
            return int(got) - 1


def yes(prompt, default=True):
    return ask(prompt + " (y/n)", "y" if default else "n").lower().startswith("y")


def banner():
    say(
        textwrap.dedent(f"""
      {C["cyan"]}{C["bold"]}tdeck-agents{C["off"]} {C["dim"]}{__version__}{C["off"]}
      {C["dim"]}chat and talk to your AI agents from a LilyGO T-Deck{C["off"]}
    """)
    )


# ---------------------------------------------------------------- probes
def list_models(chat_url, key=""):
    base = chat_url.split("/chat/completions")[0]
    req = urllib.request.Request(base + "/models", headers={"Authorization": f"Bearer {key}"} if key else {})
    try:
        with urllib.request.urlopen(req, timeout=6) as r:
            return [m.get("id") for m in json.loads(r.read()).get("data", []) if m.get("id")]
    except (urllib.error.URLError, OSError, ValueError):
        return None


def test_agent(agent):
    try:
        reply = backends.chat(agent, [], "Reply with the single word: ready", "tdeck-agents-test")
        ok(f"{agent.name} answered: {reply[:60]!r}")
        return True
    except backends.BackendError as exc:
        bad(f"{agent.name}: {exc}")
        return False


def test_stt(stt):
    if stt.type == "none":
        say("  - speech-to-text off (typing only)", "dim")
        return True
    try:
        backends.transcribe(stt, b"\x00\x00" * 16000)  # one second of silence
        ok(f"speech-to-text ({stt.type}) answered")
        return True
    except backends.BackendError as exc:
        bad(f"speech-to-text: {exc}")
        return False


def test_tts(tts):
    if tts.type == "none":
        say("  - text-to-speech off (text replies only)", "dim")
        return True
    try:
        audio = backends.speak(tts, "Ready.")
        ok(f"text-to-speech answered ({len(audio)} bytes of audio)")
        return True
    except backends.BackendError as exc:
        bad(f"text-to-speech: {exc}")
        return False


# ---------------------------------------------------------------- setup wizard
def cmd_setup(args):
    banner()
    path = Path(args.config or config.DEFAULT_PATH).expanduser()
    if path.exists() and not yes(f"{path} exists. Replace it?", False):
        return 1
    doc = {"listen": {"host": "0.0.0.0", "port": 8790}, "agents": []}

    say("\n1. Agents", "violet")
    say("   Each agent is a chat endpoint plus a name and colour on the deck (up to 6).", "dim")
    palette = list(config.PALETTE)
    while len(doc["agents"]) < config.MAX_AGENTS:
        n = len(doc["agents"]) + 1
        name = ask(f"Agent {n} name", "Assistant" if n == 1 else "")
        if not name:
            break
        i = choose("Where does it run?", [p[0] for p in CHAT_PRESETS])
        url = CHAT_PRESETS[i][1] or ask("Chat completions URL", "http://127.0.0.1:8080/v1/chat/completions")
        chat = {"url": url}
        key = ""
        if "openai.com" in url or yes("Does it need an API key?", False):
            env = ask("Environment variable holding the key", "OPENAI_API_KEY")
            chat["api_key_env"] = env
            key = os.environ.get(env, "")
        models = list_models(url, key)
        if models:
            say(f"   models: {', '.join(models[:12])}{' ...' if len(models) > 12 else ''}", "dim")
        chat["model"] = ask("Model", models[0] if models else "")
        agent = {"name": name, "color": ask("Colour", palette[(n - 1) % len(palette)]), "chat": chat}
        doc["agents"].append(agent)
        test_agent(config.parse({"agents": [agent]}).agents[0])
        if not yes("Add another agent?", n < 2):
            break

    say("\n2. Voice in (push-to-talk on the deck)", "violet")
    i = choose(
        "Speech-to-text",
        [
            "Wyoming faster-whisper (Home Assistant's Whisper add-on or container)",
            "OpenAI-compatible /v1/audio/transcriptions",
            "None: typing only",
        ],
    )
    if i == 0:
        doc["stt"] = {
            "type": "wyoming",
            "host": ask("Wyoming host", "127.0.0.1"),
            "port": int(ask("Wyoming port", "10300")),
        }
    elif i == 1:
        doc["stt"] = {
            "type": "openai",
            "url": ask("Transcriptions URL", "https://api.openai.com/v1/audio/transcriptions"),
            "model": ask("Model", "whisper-1"),
            "api_key_env": ask("API key env var (blank if none)", ""),
        }
    else:
        doc["stt"] = {"type": "none"}

    say("\n3. Voice out (spoken replies on the deck's speaker)", "violet")
    i = choose(
        "Text-to-speech",
        ["Kokoro-FastAPI (local, great voices)", "OpenAI-compatible /v1/audio/speech", "None: text replies only"],
    )
    if i == 0:
        doc["tts"] = {
            "type": "openai",
            "url": ask("Kokoro URL", "http://127.0.0.1:8880/v1/audio/speech"),
            "model": "kokoro",
            "voice": ask("Voice", "af_heart"),
        }
    elif i == 1:
        doc["tts"] = {
            "type": "openai",
            "url": ask("Speech URL", "https://api.openai.com/v1/audio/speech"),
            "model": ask("Model", "tts-1"),
            "voice": ask("Voice", "alloy"),
            "api_key_env": ask("API key env var (blank if none)", ""),
        }
    else:
        doc["tts"] = {"type": "none"}

    cfg = config.parse(doc, path)
    say("\n4. Checking everything", "violet")
    test_stt(cfg.stt)
    test_tts(cfg.tts)

    path.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write("# tdeck-agents relay config (see config.example.yaml for every option)\n")
        yaml.safe_dump(doc, f, sort_keys=False)
    say(f"\nSaved {path}", "green")
    say(
        textwrap.dedent(f"""
      Next:
        {C["cyan"]}tdeck-agents run{C["off"]}            start the relay (or: tdeck-agents service)
        flash the deck from {C["cyan"]}https://cavemanmakedo.github.io/tdeck-agents/{C["off"]}
        {C["cyan"]}tdeck-agents pair <code>{C["off"]}    when the deck shows its pairing code
    """)
    )
    return 0


# ---------------------------------------------------------------- other commands
def cmd_run(args):
    from .server import serve

    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO, format="%(asctime)s %(levelname)s %(message)s"
    )
    serve(config.load(args.config))
    return 0


def _admin(cfg, method, path, body=None):
    tok = (cfg.state_dir / "admin-token").read_text().strip()
    req = urllib.request.Request(
        f"http://127.0.0.1:{cfg.port}{path}",
        json.dumps(body).encode() if body else None,
        {"X-Admin-Token": tok, "Content-Type": "application/json"},
        method=method,
    )
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return r.status, json.loads(r.read())
    except urllib.error.HTTPError as exc:
        return exc.code, json.loads(exc.read() or b"{}")
    except urllib.error.URLError as exc:
        bad(f"the relay isn't running on port {cfg.port} ({exc.reason}); start it with `tdeck-agents run`")
        sys.exit(1)


def cmd_pair(args):
    cfg = config.load(args.config)
    code, doc = _admin(cfg, "POST", "/v1/admin/pair", {"code": args.code, "name": args.name or ""})
    if code == 200:
        ok(f"paired {doc['device']}: the deck finishes on its own in a few seconds")
        return 0
    bad(doc.get("error", "pairing failed") + " (codes last 10 minutes)")
    return 1


def cmd_devices(args):
    cfg = config.load(args.config)
    _, doc = _admin(cfg, "GET", "/v1/admin/devices")
    for name in doc.get("devices", {}) or {}:
        say(f"  {name}")
    if not doc.get("devices"):
        say("  no paired decks yet", "dim")
    return 0


def cmd_revoke(args):
    cfg = config.load(args.config)
    code, doc = _admin(cfg, "POST", "/v1/admin/revoke", {"device": args.device})
    (ok if code == 200 else bad)(f"{args.device}: {'revoked' if code == 200 else 'not found'}")
    return 0 if code == 200 else 1


def cmd_doctor(args):
    banner()
    try:
        cfg = config.load(args.config)
    except config.ConfigError as exc:
        bad(str(exc))
        return 1
    ok(f"config {cfg.path}: {len(cfg.agents)} agent(s)")
    good = all([test_agent(a) for a in cfg.agents] + [test_stt(cfg.stt), test_tts(cfg.tts)])
    try:
        import zeroconf  # noqa: F401

        ok("mDNS available: decks can find this relay by themselves")
    except ImportError:
        say("  - mDNS not installed: decks need the relay address typed in (pip install 'tdeck-agents[mdns]')", "dim")
    return 0 if good else 1


UNIT = """[Unit]
Description=tdeck-agents relay
After=network-online.target

[Service]
ExecStart={exe} run
Restart=on-failure
RestartSec=5

[Install]
WantedBy=default.target
"""


def cmd_service(args):
    if not shutil.which("systemctl"):
        bad("systemd not found: run `tdeck-agents run` under your own supervisor (see deploy/)")
        return 1
    unit = Path("~/.config/systemd/user/tdeck-agents.service").expanduser()
    unit.parent.mkdir(parents=True, exist_ok=True)
    unit.write_text(UNIT.format(exe=shutil.which("tdeck-agents") or f"{sys.executable} -m tdeck_agents.cli"))
    subprocess.run(["systemctl", "--user", "daemon-reload"], check=False)
    subprocess.run(["systemctl", "--user", "enable", "--now", "tdeck-agents"], check=False)
    ok(f"installed {unit}; logs: journalctl --user -u tdeck-agents -f")
    say("  To keep it running after you log out: loginctl enable-linger $USER", "dim")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(prog="tdeck-agents", description="Relay for tdeck-agents.")
    ap.add_argument("--config", help=f"config file (default {config.DEFAULT_PATH})")
    ap.add_argument("--version", action="version", version=__version__)
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("setup", help="interactive setup wizard")
    r = sub.add_parser("run", help="start the relay")
    r.add_argument("-v", "--verbose", action="store_true")
    p = sub.add_parser("pair", help="approve the deck showing this code")
    p.add_argument("code")
    p.add_argument("--name", help="a name for the deck (default: its own)")
    sub.add_parser("devices", help="list paired decks")
    v = sub.add_parser("revoke", help="unpair a deck")
    v.add_argument("device")
    sub.add_parser("doctor", help="check the config and every backend")
    sub.add_parser("service", help="install a systemd user service")
    args = ap.parse_args(argv)
    cmds = {
        "setup": cmd_setup,
        "run": cmd_run,
        "pair": cmd_pair,
        "devices": cmd_devices,
        "revoke": cmd_revoke,
        "doctor": cmd_doctor,
        "service": cmd_service,
    }
    if not args.cmd:
        ap.print_help()
        return 0
    try:
        return cmds[args.cmd](args)
    except config.ConfigError as exc:
        bad(str(exc))
        return 1
    except KeyboardInterrupt:
        print()
        return 130


if __name__ == "__main__":
    sys.exit(main())
