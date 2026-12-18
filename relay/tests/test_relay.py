"""End-to-end relay tests against fake OpenAI-compatible chat, STT and TTS servers."""

import json
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import pytest

from tdeck_agents import backends, chimes, config, server
from tdeck_agents.store import Store

SEEN = {"chat": []}


class Fake(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        if self.path.endswith("/chat/completions"):
            doc = json.loads(body)
            SEEN["chat"].append({"doc": doc, "headers": dict(self.headers)})
            last = doc["messages"][-1]["content"]
            out = json.dumps({"choices": [{"message": {"content": f"<think>hmm</think>echo: {last}"}}]}).encode()
            ctype = "application/json"
        elif self.path.endswith("/audio/transcriptions"):
            assert b"RIFF" in body and b'name="model"' in body
            out, ctype = json.dumps({"text": "Bravo, what time is it"}).encode(), "application/json"
        elif self.path.endswith("/audio/speech"):
            assert json.loads(body)["input"]
            out, ctype = b"ID3fake-mp3", "audio/mpeg"
        else:
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)


@pytest.fixture(scope="module")
def fake():
    srv = ThreadingHTTPServer(("127.0.0.1", 0), Fake)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    yield f"http://127.0.0.1:{srv.server_address[1]}"
    srv.shutdown()


@pytest.fixture()
def relay(fake, tmp_path):
    cfg = config.parse(
        {
            "listen": {"host": "127.0.0.1", "port": 0},
            "mdns": False,
            "state_dir": str(tmp_path / "state"),
            "agents": [
                {"name": "Alpha", "chat": {"url": fake + "/v1/chat/completions", "model": "m1"}},
                {
                    "name": "Bravo",
                    "chat": {
                        "url": fake + "/v1/chat/completions",
                        "send_history": False,
                        "session_header": "X-Session",
                    },
                },
            ],
            "stt": {"type": "openai", "url": fake + "/v1/audio/transcriptions"},
            "tts": {"type": "openai", "url": fake + "/v1/audio/speech"},
        }
    )
    r = server.Relay(cfg)
    srv = ThreadingHTTPServer(("127.0.0.1", 0), server.make_handler(r))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    yield r, f"http://127.0.0.1:{srv.server_address[1]}"
    srv.shutdown()


def call(base, method, path, body=None, token=None, raw=None, headers=None):
    h = dict(headers or {})
    if token:
        h["Authorization"] = "Bearer " + token
    data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
    if body is not None:
        h["Content-Type"] = "application/json"
    req = urllib.request.Request(base + path, data, h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            out = r.read()
            return r.status, (json.loads(out) if r.headers.get("Content-Type") == "application/json" else out)
    except urllib.error.HTTPError as exc:
        return exc.code, json.loads(exc.read() or b"{}")


def pair(r, base):
    code, doc = call(base, "POST", "/v1/pair/start", {"device": "test-deck"})
    assert code == 200 and len(doc["code"]) == 6
    assert call(base, "GET", f"/v1/pair/status?pair_id={doc['pair_id']}")[1]["status"] == "pending"
    assert r.store.approve(doc["code"]) == "test-deck"
    st = call(base, "GET", f"/v1/pair/status?pair_id={doc['pair_id']}")[1]
    assert st["status"] == "approved"
    # the token is handed over once only
    assert call(base, "GET", f"/v1/pair/status?pair_id={doc['pair_id']}")[1]["status"] == "expired"
    return st["token"]


def wait_for(r, pred, timeout=5):
    end = time.time() + timeout
    while time.time() < end:
        hits = [e for e in r.store.events if pred(e)]
        if hits:
            return hits
        time.sleep(0.05)
    raise AssertionError("event never arrived")


# ---------------------------------------------------------------- tests
def test_config_defaults_and_errors():
    cfg = config.parse({"agents": [{"name": "My Bot", "chat": {"url": "http://x/v1/chat/completions"}}]})
    a = cfg.agents[0]
    assert a.id == "my-bot" and a.color == config.PALETTE[0] and cfg.port == 8790
    with pytest.raises(config.ConfigError, match="chat.url"):
        config.parse({"agents": [{"name": "x"}]})
    with pytest.raises(config.ConfigError, match="unknown key"):
        config.parse({"agents": [{"name": "x", "chat": {"url": "u"}, "colour": "#fff"}]})
    with pytest.raises(config.ConfigError, match="duplicate"):
        config.parse({"agents": [{"name": "x", "chat": {"url": "u"}}, {"name": "X", "chat": {"url": "u"}}]})
    with pytest.raises(config.ConfigError, match="color"):
        config.parse({"agents": [{"name": "x", "color": "blue", "chat": {"url": "u"}}]})


def test_route_by_name():
    agents = config.parse(
        {"agents": [{"name": "Atlas", "chat": {"url": "u"}}, {"name": "Nova", "chat": {"url": "u"}}]}
    ).agents
    assert server.route("Nova, what's up?", agents, "atlas") == ("nova", "what's up?")
    assert server.route("hey nova turn on the lights", agents, "atlas") == ("nova", "turn on the lights")
    assert server.route("what's the weather", agents, "atlas") == ("atlas", "what's the weather")
    assert server.route("Nova", agents, "atlas") == ("atlas", "Nova")  # a name alone is not a command


def test_unpaired_is_refused(relay):
    _, base = relay
    assert call(base, "GET", "/v1/health")[0] == 200
    assert call(base, "GET", "/v1/agents")[0] == 401
    assert call(base, "GET", "/v1/agents", token="nope")[0] == 401


def test_pair_send_reply_audio_and_history(relay):
    r, base = relay
    tok = pair(r, base)
    code, doc = call(base, "GET", "/v1/agents", token=tok)
    assert code == 200 and [a["id"] for a in doc["agents"]] == ["alpha", "bravo"] and doc["tts"]
    assert call(base, "POST", "/v1/send", {"agent": "alpha", "text": "hello", "speak": True}, token=tok)[0] == 200
    reply = wait_for(r, lambda e: e["role"] == "agent")[0]
    assert reply["text"] == "echo: hello"  # <think> is stripped
    audio = wait_for(r, lambda e: e["role"] == "audio")[0]
    assert audio["ref"] == reply["seq"]
    code, mp3 = call(base, "GET", f"/v1/audio/{reply['seq']}.mp3", token=tok)
    assert code == 200 and mp3.startswith(b"ID3")
    # second turn carries the first as history, with the system prompt first
    call(base, "POST", "/v1/send", {"agent": "alpha", "text": "again"}, token=tok)
    wait_for(r, lambda e: e["role"] == "agent" and e["text"] == "echo: again")
    msgs = SEEN["chat"][-1]["doc"]["messages"]
    assert msgs[0]["role"] == "system" and [m["content"] for m in msgs[1:]] == ["hello", "echo: hello", "again"]
    evs = call(base, "GET", "/v1/history?agent=alpha", token=tok)[1]["events"]
    assert [e["role"] for e in evs] == ["user", "agent", "user", "agent"]  # no "audio" in history


def test_session_header_backend_gets_no_history(relay):
    r, base = relay
    tok = pair(r, base)
    for t in ("one", "two"):
        call(base, "POST", "/v1/send", {"agent": "bravo", "text": t}, token=tok)
        wait_for(r, lambda e, t=t: e["role"] == "agent" and e["text"] == f"echo: {t}")
    last = SEEN["chat"][-1]
    assert [m["role"] for m in last["doc"]["messages"]] == ["system", "user"]
    assert last["headers"]["X-Session"].startswith("tdeck-bravo-")


def test_voice_routes_by_name(relay):
    r, base = relay
    tok = pair(r, base)
    code, doc = call(
        base,
        "POST",
        "/v1/voice?agent=auto&speak=0",
        token=tok,
        raw=b"\x01\x00" * 16000,
        headers={"Content-Type": "application/octet-stream"},
    )
    assert code == 200 and doc["agent"] == "bravo" and doc["text"] == "what time is it"
    wait_for(r, lambda e: e["role"] == "agent" and e["agent"] == "bravo")


def test_chimes_and_new_conversation(relay):
    r, base = relay
    tok = pair(r, base)
    code, wav = call(base, "GET", "/v1/sound/alpha-in.wav", token=tok)
    assert code == 200 and wav[:4] == b"RIFF"
    assert call(base, "GET", "/v1/sound/../../etc.wav", token=tok)[0] == 404
    s1, _ = r.store.conversation("alpha")
    assert call(base, "POST", "/v1/new", {"agent": "alpha"}, token=tok)[0] == 200
    assert r.store.conversation("alpha")[0] != s1


def test_admin_is_loopback_and_token_only(relay):
    r, base = relay
    assert call(base, "GET", "/v1/admin/devices")[0] == 403
    code, doc = call(base, "GET", "/v1/admin/devices", headers={"X-Admin-Token": r.store.admin_token})
    assert code == 200


def test_store_limits_pending_and_revoke(tmp_path):
    s = Store(tmp_path)
    codes = [s.start_pairing("d") for _ in range(4)]
    assert codes[3] is None  # at most 3 pending
    dev = s.approve(codes[0][1])
    assert dev == "d" and s.device_for(s.devices["d"]["token"]) == "d"
    assert s.approve(codes[0][1]) is None  # a code works once
    assert s.approve(codes[1][1]) == "d-2"
    assert s.revoke("d") and not s.revoke("d")
    assert (tmp_path / "devices.json").stat().st_mode & 0o077 == 0


def test_speakable_and_chimes():
    assert backends.speakable("**Hi** [docs](https://x.y) 🎉 see https://a.b") == "Hi docs see a link"
    c = chimes.chimes_for(0)
    assert c["in"][:4] == b"RIFF" and c["in"] != c["out"]


def test_louder_passthrough_and_ffmpeg(monkeypatch):
    import shutil
    import subprocess

    from tdeck_agents import backends

    monkeypatch.setattr(shutil, "which", lambda _: None)
    assert backends.louder(b"ID3-not-really") == b"ID3-not-really"  # no ffmpeg: unchanged
    monkeypatch.undo()
    if not shutil.which("ffmpeg"):
        return
    # a real second of tone, through the real filter: still MP3, and louder
    tone = subprocess.run(
        [
            "ffmpeg",
            "-loglevel",
            "error",
            "-f",
            "lavfi",
            "-i",
            "sine=f=440:d=1",
            "-af",
            "volume=-30dB",
            "-f",
            "mp3",
            "pipe:1",
        ],
        capture_output=True,
        check=True,
    ).stdout
    out = backends.louder(tone)
    assert out != tone and (out[:3] == b"ID3" or out[:1] == b"\xff")

    def peak(mp3):
        r = subprocess.run(
            ["ffmpeg", "-hide_banner", "-f", "mp3", "-i", "pipe:0", "-af", "volumedetect", "-f", "null", "-"],
            input=mp3,
            capture_output=True,
        )
        line = [x for x in r.stderr.decode().splitlines() if "mean_volume" in x][0]
        return float(line.split("mean_volume:")[1].split("dB")[0])

    assert peak(out) > peak(tone) + 10


def test_python_handler_agent(tmp_path):
    from tdeck_agents import backends

    f = tmp_path / "my_agent.py"
    f.write_text(
        "def reply(message, context):\n    return f\"{context['name']} heard: {message} ({len(context['history'])})\"\n"
    )
    cfg = config.parse({"agents": [{"name": "Butler", "chat": {"handler": f"{f}:reply"}}]})
    a = cfg.agents[0]
    assert backends.chat(a, [{"role": "user", "content": "hi"}], "lights off", "s1") == "Butler heard: lights off (1)"

    bad = tmp_path / "broken.py"
    bad.write_text("def reply(message, context):\n    raise RuntimeError('nope')\n")
    b = config.parse({"agents": [{"name": "Oops", "chat": {"handler": f"{bad}:reply"}}]}).agents[0]
    with pytest.raises(backends.BackendError, match="handler failed: RuntimeError: nope"):
        backends.chat(b, [], "x", "s")
    with pytest.raises(backends.BackendError, match="ModuleNotFoundError"):
        backends.load_handler("no_such_module_here:reply")
    with pytest.raises(config.ConfigError, match="chat.url"):
        config.parse({"agents": [{"name": "Empty", "chat": {}}]})
