"""Chat, speech-to-text and text-to-speech over the APIs most local AI tools already speak."""

from __future__ import annotations

import asyncio
import io
import json
import re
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
def chat(agent: Agent, history: list, text: str, session: str) -> str:
    """OpenAI-compatible /v1/chat/completions. history: [{"role", "content"}, ...] (oldest first)."""
    c = agent.chat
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
    return audio
