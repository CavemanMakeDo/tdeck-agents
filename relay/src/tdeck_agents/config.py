"""Relay configuration: one YAML file (see config.example.yaml)."""

from __future__ import annotations

import os
import re
from dataclasses import dataclass, field
from pathlib import Path

import yaml

DEFAULT_PATH = Path(os.environ.get("TDECK_AGENTS_CONFIG", "~/.config/tdeck-agents/config.yaml")).expanduser()
COLOR_RE = re.compile(r"^#[0-9A-Fa-f]{6}$")
ID_RE = re.compile(r"^[a-z0-9][a-z0-9_-]{0,23}$")
PALETTE = ["#5EC8FF", "#9BE15D", "#A78BFA", "#F6E05E", "#FF6B9D", "#FF9F43"]
MAX_AGENTS = 6


class ConfigError(ValueError):
    pass


@dataclass
class Chat:
    url: str = ""  # an OpenAI-compatible /v1/chat/completions, or leave empty and use handler
    handler: str = ""  # your own Python: "path/to/agent.py:reply" or "package.module:reply" (runs as the relay!)
    model: str = ""
    api_key: str = ""  # literal key, or leave empty and use api_key_env
    api_key_env: str = ""
    headers: dict = field(default_factory=dict)  # extra headers; "{session}" is replaced
    send_history: bool = True  # False for backends that keep their own session (see session_header)
    session_header: str = ""  # e.g. "X-Hermes-Session-Id"
    timeout: float = 240

    def key(self) -> str:
        return self.api_key or (os.environ.get(self.api_key_env, "") if self.api_key_env else "")


@dataclass
class Agent:
    id: str
    name: str
    chat: Chat
    color: str = ""
    voice: str = ""  # TTS voice name; empty = the TTS default
    system_prompt: str = (
        "You are talking to someone on a small handheld screen. Keep replies short and plain: no tables, no long lists."
    )
    history: int = 20  # messages kept per conversation (when send_history)
    chime: list = field(default_factory=list)  # chime notes in Hz, e.g. [523, 659, 784]


@dataclass
class Stt:
    type: str = "none"  # wyoming | openai | none
    host: str = "127.0.0.1"
    port: int = 10300
    url: str = ""  # openai: .../v1/audio/transcriptions
    model: str = "whisper-1"
    api_key: str = ""
    api_key_env: str = ""
    language: str = "en"

    def key(self) -> str:
        return self.api_key or (os.environ.get(self.api_key_env, "") if self.api_key_env else "")


@dataclass
class Tts:
    type: str = "none"  # openai | none
    url: str = ""  # .../v1/audio/speech (OpenAI, Kokoro-FastAPI, openedai-speech, ...)
    model: str = "tts-1"
    voice: str = "alloy"
    api_key: str = ""
    api_key_env: str = ""
    max_chars: int = 900
    boost: bool = True  # re-master speech for the deck's small speaker with ffmpeg (skipped without it)

    def key(self) -> str:
        return self.api_key or (os.environ.get(self.api_key_env, "") if self.api_key_env else "")


@dataclass
class Config:
    agents: list
    host: str = "0.0.0.0"
    port: int = 8790
    state_dir: Path = Path("~/.local/share/tdeck-agents").expanduser()
    stt: Stt = field(default_factory=Stt)
    tts: Tts = field(default_factory=Tts)
    mdns: bool = True
    theme: str = "storm-noir"
    path: Path | None = None


def _take(cls, data: dict, where: str):
    data = dict(data or {})
    known = set(cls.__dataclass_fields__)
    extra = set(data) - known
    if extra:
        raise ConfigError(f"{where}: unknown key(s) {sorted(extra)}")
    return data


def parse(doc: dict, path: Path | None = None) -> Config:
    doc = dict(doc or {})
    listen = doc.pop("listen", {}) or {}
    agents_raw = doc.pop("agents", None)
    if not agents_raw:
        raise ConfigError("agents: add at least one agent")
    if len(agents_raw) > MAX_AGENTS:
        raise ConfigError(f"agents: at most {MAX_AGENTS}")
    agents, seen = [], set()
    for i, a in enumerate(agents_raw):
        a = _take(Agent, a, f"agents[{i}]")
        if "chat" not in a or not ((a["chat"] or {}).get("url") or (a["chat"] or {}).get("handler")):
            raise ConfigError(f"agents[{i}]: chat.url (or chat.handler) is required")
        chat = Chat(**_take(Chat, a.pop("chat"), f"agents[{i}].chat"))
        aid = str(a.get("id") or a.get("name", "")).strip().lower().replace(" ", "-")
        if not ID_RE.match(aid):
            raise ConfigError(f"agents[{i}]: id {aid!r} must be lowercase letters, digits, - or _ (max 24)")
        if aid in seen:
            raise ConfigError(f"agents[{i}]: duplicate id {aid!r}")
        seen.add(aid)
        a["id"] = aid
        a.setdefault("name", aid.capitalize())
        a["color"] = a.get("color") or PALETTE[i % len(PALETTE)]
        if not COLOR_RE.match(a["color"]):
            raise ConfigError(f"agents[{i}]: color must look like #5EC8FF")
        agents.append(Agent(chat=chat, **a))
    stt = Stt(**_take(Stt, doc.pop("stt", {}), "stt"))
    tts = Tts(**_take(Tts, doc.pop("tts", {}), "tts"))
    if stt.type not in ("wyoming", "openai", "none"):
        raise ConfigError("stt.type: wyoming, openai or none")
    if tts.type not in ("openai", "none"):
        raise ConfigError("tts.type: openai or none")
    state_dir = Path(doc.pop("state_dir", "~/.local/share/tdeck-agents")).expanduser()
    cfg = Config(
        agents=agents,
        stt=stt,
        tts=tts,
        state_dir=state_dir,
        path=path,
        host=listen.get("host", "0.0.0.0"),
        port=int(listen.get("port", 8790)),
        mdns=bool(doc.pop("mdns", True)),
        theme=str(doc.pop("theme", "storm-noir")),
    )
    if doc:
        raise ConfigError(f"unknown top-level key(s) {sorted(doc)}")
    return cfg


def load(path: Path | str | None = None) -> Config:
    p = Path(path or DEFAULT_PATH).expanduser()
    if not p.exists():
        raise ConfigError(f"no config at {p}; run `tdeck-agents setup`")
    return parse(yaml.safe_load(p.read_text()) or {}, p)
