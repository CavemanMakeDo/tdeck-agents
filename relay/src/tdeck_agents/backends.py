"""Chat, speech-to-text and text-to-speech over the APIs most local AI tools already speak."""

from __future__ import annotations

import asyncio
import importlib
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import urllib.error
import urllib.request
import uuid
import wave

from .config import Agent, Stt, Tts

RATE = 16000


class BackendError(RuntimeError):
    pass


def _request(url, body, headers, timeout, method="POST"):
    req = urllib.request.Request(url, body, headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.read()
    except urllib.error.HTTPError as exc:
        detail = exc.read()[:300].decode(errors="replace")
        raise BackendError(f"HTTP {exc.code} from {url}: {detail}") from exc
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        raise BackendError(f"can't reach {url}: {exc}") from exc


# ---------------------------------------------------------------- chat
_HANDLERS: dict = {}


def load_handler(spec: str):
    """ "path/to/file.py:func" or "package.module:func" -> the function (cached)."""
    if spec in _HANDLERS:
        return _HANDLERS[spec]
    where, _, name = spec.rpartition(":")
    if not where or not name:
        raise BackendError(f"chat.handler {spec!r}: use 'file.py:function' or 'module:function'")
    try:
        if where.endswith(".py"):
            path = os.path.expanduser(where)
            mod_spec = importlib.util.spec_from_file_location(f"tdeck_agents_handler_{len(_HANDLERS)}", path)
            if mod_spec is None or mod_spec.loader is None:
                raise BackendError(f"chat.handler: can't load {path}")
            mod = importlib.util.module_from_spec(mod_spec)
            mod_spec.loader.exec_module(mod)
        else:
            mod = importlib.import_module(where)
        fn = getattr(mod, name)
    except BackendError:
        raise
    except Exception as exc:  # a broken handler file must not take the relay down
        raise BackendError(f"chat.handler {spec!r}: {type(exc).__name__}: {exc}") from exc
    if not callable(fn):
        raise BackendError(f"chat.handler {spec!r}: {name} is not a function")
    _HANDLERS[spec] = fn
    return fn


def chat(agent: Agent, history: list, text: str, session: str) -> str:
    """OpenAI-compatible /v1/chat/completions, or your own Python function (chat.handler).
    history: [{"role", "content"}, ...] (oldest first)."""
    c = agent.chat
    if c.handler:
        fn = load_handler(c.handler)
        context = {
            "agent": agent.id,
            "name": agent.name,
            "history": list(history),
            "session": session,
            "system_prompt": agent.system_prompt,
        }
        try:
            reply = fn(text, context)
        except Exception as exc:
            raise BackendError(f"{agent.name}'s handler failed: {type(exc).__name__}: {exc}") from exc
        return re.sub(r"<think>.*?</think>", "", str(reply or ""), flags=re.S).strip()
    msgs = []
    if agent.system_prompt:
        msgs.append({"role": "system", "content": agent.system_prompt})
    if c.send_history:
        msgs += history[-max(0, agent.history) :]
    msgs.append({"role": "user", "content": text})
    body = {"messages": msgs, "stream": False}
    if c.model:
        body["model"] = c.model
    headers = {"Content-Type": "application/json"}
    if c.key():
        headers["Authorization"] = "Bearer " + c.key()
    if c.session_header:
        headers[c.session_header] = session
    for k, v in (c.headers or {}).items():
        headers[k] = str(v).replace("{session}", session)
    doc = json.loads(_request(c.url, json.dumps(body).encode(), headers, c.timeout))
    try:
        content = doc["choices"][0]["message"].get("content") or ""
    except (KeyError, IndexError, TypeError) as exc:
        raise BackendError(f"unexpected chat response: {str(doc)[:200]}") from exc
    if isinstance(content, list):  # some servers return content parts
        content = "".join(p.get("text", "") for p in content if isinstance(p, dict))
    return re.sub(r"<think>.*?</think>", "", content, flags=re.S).strip()


# ---------------------------------------------------------------- speech to text
def pcm_to_wav(pcm: bytes, rate: int = RATE) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)
    return buf.getvalue()


def transcribe(stt: Stt, pcm: bytes) -> str:
    """pcm: signed 16-bit little-endian mono at 16 kHz (what the deck sends)."""
    if stt.type == "none":
        raise BackendError("speech-to-text is off (stt.type: none)")
    if stt.type == "wyoming":
        return asyncio.run(_wyoming(stt, pcm)).strip()
    boundary = "tdeck" + uuid.uuid4().hex
    parts = []
    for name, value in (("model", stt.model), ("language", stt.language), ("response_format", "json")):
        if value:
            parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="{name}"\r\n\r\n{value}\r\n'.encode())
    parts.append(
        f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="speech.wav"\r\n'
        "Content-Type: audio/wav\r\n\r\n".encode()
        + pcm_to_wav(pcm)
        + b"\r\n"
    )
    parts.append(f"--{boundary}--\r\n".encode())
    headers = {"Content-Type": f"multipart/form-data; boundary={boundary}"}
    if stt.key():
        headers["Authorization"] = "Bearer " + stt.key()
    doc = json.loads(_request(stt.url, b"".join(parts), headers, 120))
    return str(doc.get("text", "")).strip()


async def _wyoming(stt: Stt, pcm: bytes) -> str:
    try:
        from wyoming.asr import Transcribe, Transcript
        from wyoming.audio import AudioChunk, AudioStart, AudioStop
        from wyoming.client import AsyncTcpClient
    except ImportError as exc:
        raise BackendError("stt.type wyoming needs: pip install 'tdeck-agents[wyoming]'") from exc
    try:
        async with AsyncTcpClient(stt.host, stt.port) as client:
            await client.write_event(Transcribe(language=stt.language or None).event())
            await client.write_event(AudioStart(rate=RATE, width=2, channels=1).event())
            step = RATE * 2 // 5  # 200 ms chunks
            for i in range(0, len(pcm), step):
                await client.write_event(AudioChunk(rate=RATE, width=2, channels=1, audio=pcm[i : i + step]).event())
            await client.write_event(AudioStop().event())
            while True:
                ev = await asyncio.wait_for(client.read_event(), timeout=60)
                if ev is None:
                    return ""
                if Transcript.is_type(ev.type):
                    return Transcript.from_event(ev).text or ""
    except (OSError, asyncio.TimeoutError) as exc:
        raise BackendError(f"can't reach Wyoming STT at {stt.host}:{stt.port}: {exc}") from exc


# ---------------------------------------------------------------- text to speech
def speakable(text: str, max_chars: int = 900) -> str:
    """Markdown, links, code and emoji -> something worth saying out loud."""
    t = re.sub(r"```.*?```", " (code omitted) ", str(text or ""), flags=re.S)
    t = re.sub(r"`([^`]*)`", r"\1", t)
    t = re.sub(r"!\[[^\]]*\]\([^)]*\)", "", t)
    t = re.sub(r"\[([^\]]+)\]\((?:https?://)[^)]*\)", r"\1", t)
    t = re.sub(r"https?://\S+", "a link", t)
    t = re.sub(r"(?m)^\s{0,3}(#{1,6}|>|[-*+]|\d+[.)])\s+", "", t)
    t = re.sub(r"[*_~|]{1,3}", "", t)
    t = re.sub(r"[\U0001F000-\U0001FAFF☀-➿️]", "", t)
    t = re.sub(r"\s+", " ", t).strip()
    if len(t) > max_chars:
        cut = t[:max_chars]
        end = max(cut.rfind(". "), cut.rfind("! "), cut.rfind("? "))
        t = (cut[: end + 1] if end > max_chars // 3 else cut) + " The rest is on screen."
    return t


def speak(tts: Tts, text: str, voice: str = "") -> bytes:
    """-> MP3 bytes from an OpenAI-compatible /v1/audio/speech endpoint."""
    if tts.type == "none":
        raise BackendError("text-to-speech is off (tts.type: none)")
    said = speakable(text, tts.max_chars)
    if not said:
        raise BackendError("nothing to say")
    body = {"model": tts.model, "voice": voice or tts.voice, "input": said, "response_format": "mp3"}
    headers = {"Content-Type": "application/json"}
    if tts.key():
        headers["Authorization"] = "Bearer " + tts.key()
    audio = _request(tts.url, json.dumps(body).encode(), headers, 120)
    if not audio or audio[:1] == b"{":
        raise BackendError(f"TTS returned no audio: {audio[:200]!r}")
    return louder(audio) if tts.boost else audio


# Tuned on Kokoro speech for the T-Deck's tiny speaker: cut the bass it can't play (less distortion,
# more headroom), compress, and limit at -3 dBFS so the MP3 never clips. About 2 dB louder overall.
DECK_FILTER = (
    "highpass=f=170,"
    "acompressor=threshold=-26dB:ratio=5:attack=2:release=70:makeup=12,"
    "alimiter=limit=0.71:attack=1:release=30:level=false"
)


def louder(mp3: bytes) -> bytes:
    """Re-master speech for the deck with ffmpeg; returns the input unchanged if ffmpeg isn't there or fails."""
    if not shutil.which("ffmpeg"):
        return mp3
    cmd = [
        "ffmpeg",
        "-hide_banner",
        "-loglevel",
        "error",
        "-f",
        "mp3",
        "-i",
        "pipe:0",
        "-af",
        DECK_FILTER,
        "-ac",
        "1",
        "-ar",
        "24000",
        "-b:a",
        "64k",
        "-f",
        "mp3",
        "pipe:1",
    ]
    try:
        out = subprocess.run(cmd, input=mp3, capture_output=True, timeout=60, check=True).stdout
    except (OSError, subprocess.SubprocessError):
        return mp3  # louder is nice, but a reply that plays at all is nicer
    return out or mp3
