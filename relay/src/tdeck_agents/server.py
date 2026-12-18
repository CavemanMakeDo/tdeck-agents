"""The relay's HTTP API (plain HTTP on your LAN; see SECURITY.md).

Device API (Authorization: Bearer <device token>):
  GET  /v1/agents                         -> {"agents": [{"id", "name", "color"}], "theme", "stt", "tts"}
  POST /v1/send   {"agent", "text", "speak"}      -> {"seq"}
  POST /v1/voice?agent=<id|auto>&speak=1  body: s16le 16 kHz mono PCM -> {"seq", "text", "agent"}
  POST /v1/new    {"agent"}                -> a fresh conversation
  GET  /v1/events?since=N&wait=25          -> {"events": [...], "last": N}   (long poll)
  GET  /v1/history?agent=<id>&n=30         -> {"events": [...], "last": N}
  GET  /v1/audio/<seq>.mp3                 -> a reply, spoken
  GET  /v1/sound/<agent>-<in|out>.wav      -> the agent's chimes
No token:
  GET  /v1/health
  POST /v1/pair/start {"device"}           -> {"pair_id", "code"}   (the deck shows the code)
  GET  /v1/pair/status?pair_id=...         -> {"status": pending|approved|expired, "token"?}
Admin (loopback only, X-Admin-Token from <state_dir>/admin-token; the CLI uses these):
  POST /v1/admin/pair {"code", "name"}     GET /v1/admin/devices     POST /v1/admin/revoke {"device"}

Events: {"seq", "ts", "agent", "role": "user|agent|system|audio", "text", "ref"?}. When a reply's
speech is ready, an "audio" event with "ref" = the reply's seq follows it.
"""

from __future__ import annotations

import json
import logging
import queue
import re
import secrets
import socket
import sys
import threading
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from . import __version__, backends, chimes
from .config import Config
from .store import Store

log = logging.getLogger("tdeck-agents")
MAX_VOICE_BYTES = 16000 * 2 * 30
KEEP_AUDIO = 200


def route(text: str, agents: list, default: str):
    """'Nova, what's up' -> ('nova', "what's up"); no agent name first -> default."""
    names = {}
    for a in agents:
        names[a.id.lower()] = a.id
        names[a.name.lower()] = a.id
    t = re.sub(r"^\W*(hey|hi|okay|ok|yo)\W+", "", text.strip(), flags=re.I)
    m = re.match(r"\W*([A-Za-z0-9_-]+)\W*(.*)$", t, re.S)
    if m and m.group(1).lower() in names and m.group(2).strip():
        return names[m.group(1).lower()], m.group(2).strip()
    return default, text.strip()


class Relay:
    def __init__(self, cfg: Config):
        self.cfg = cfg
        self.store = Store(cfg.state_dir)
        self.agents = {a.id: a for a in cfg.agents}
        self.sounds = {}
        for i, a in enumerate(cfg.agents):
            for part, wav in chimes.chimes_for(i, a.chime).items():
                self.sounds[f"{a.id}-{part}.wav"] = wav
        self.queues = {a: queue.Queue() for a in self.agents}
        for a in self.agents:
            threading.Thread(target=self._work, args=(a,), daemon=True, name=f"agent-{a}").start()

    def submit(self, agent, text, speak):
        self.queues[agent].put((text, speak))

    def _work(self, agent_id):
        agent = self.agents[agent_id]
        while True:
            text, speak = self.queues[agent_id].get()
            session, history = self.store.conversation(agent_id)
            try:
                reply = backends.chat(agent, history, text, session) or "(no answer)"
                self.store.remember(agent_id, text, reply, keep=max(2, agent.history))
                ev = self.store.add(agent_id, "agent", reply)
            except Exception as exc:  # keep the worker alive; tell the deck what went wrong
                log.warning("%s: %s", agent_id, exc)
                self.store.add(agent_id, "system", f"{agent.name} couldn't answer: {str(exc)[:160]}")
                continue
            if speak and self.cfg.tts.type != "none":
                try:
                    audio = backends.speak(self.cfg.tts, reply, agent.voice)
                    (self.store.dir / "audio" / f"{ev['seq']}.mp3").write_bytes(audio)
                    self.store.add(agent_id, "audio", "", ref=ev["seq"])
                    self._prune()
                except Exception as exc:
                    log.warning("speech for %s failed: %s", ev["seq"], exc)

    def _prune(self):
        files = sorted((self.store.dir / "audio").glob("*.mp3"), key=lambda p: p.stat().st_mtime)
        for p in files[:-KEEP_AUDIO]:
            p.unlink(missing_ok=True)


def make_handler(relay: Relay):
    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"
        server_version = f"tdeck-agents/{__version__}"

        def log_message(self, fmt, *args):
            log.debug("%s %s", self.client_address[0], fmt % args)

        def _send(self, code, obj=None, body=None, ctype="application/json"):
            data = body if body is not None else json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def _device(self):
            got = self.headers.get("Authorization", "")
            dev = relay.store.device_for(got[7:]) if got.startswith("Bearer ") else None
            if not dev:
                self._send(401, {"error": "not paired: pair this deck with `tdeck-agents pair <code>`"})
            return dev

        def _admin(self):
            local = self.client_address[0] in ("127.0.0.1", "::1")
            tok = self.headers.get("X-Admin-Token", "")
            if local and secrets.compare_digest(tok.encode(), relay.store.admin_token.encode()):
                return True
            self._send(403, {"error": "admin API: loopback with the admin token only"})
            return False

        def _json(self, limit=16384):
            n = int(self.headers.get("Content-Length") or 0)
            if n > limit:
                raise ValueError("too big")
            return json.loads(self.rfile.read(n) or b"{}")

        # ------------------------------------------------------------ GET
        def do_GET(self):
            url = urllib.parse.urlparse(self.path)
            q = urllib.parse.parse_qs(url.query)
            arg = lambda k, d="": (q.get(k) or [d])[0]  # noqa: E731
            p = url.path
            if p == "/v1/health":
                return self._send(200, {"ok": True, "name": "tdeck-agents", "version": __version__})
            if p == "/v1/pair/status":
                return self._send(200, relay.store.pairing_status(arg("pair_id")))
            if p == "/v1/admin/devices":
                if self._admin():
                    devs = {k: {"paired": v["paired"]} for k, v in relay.store.devices.items()}
                    self._send(200, {"devices": devs})
                return
            if not self._device():
                return
            if p == "/v1/agents":
                agents = [{"id": a.id, "name": a.name, "color": a.color} for a in relay.cfg.agents]
                return self._send(
                    200,
                    {
                        "agents": agents,
                        "theme": relay.cfg.theme,
                        "stt": relay.cfg.stt.type != "none",
                        "tts": relay.cfg.tts.type != "none",
                    },
                )
            if p == "/v1/events":
                events, last = relay.store.since(int(arg("since", "0")), min(float(arg("wait", "25")), 55))
                return self._send(200, {"events": events[-50:], "last": last})
            if p == "/v1/history":
                events, last = relay.store.history(arg("agent") or None, min(int(arg("n", "30")), 200))
                return self._send(200, {"events": events, "last": last})
            if p.startswith("/v1/audio/") and p.endswith(".mp3"):
                name = p.rsplit("/", 1)[1]
                f = relay.store.dir / "audio" / name
                if name[:-4].isdigit() and f.exists():
                    return self._send(200, body=f.read_bytes(), ctype="audio/mpeg")
                return self._send(404, {"error": "no such audio"})
            if p.startswith("/v1/sound/"):
                wav = relay.sounds.get(p.rsplit("/", 1)[1])
                if wav:
                    return self._send(200, body=wav, ctype="audio/wav")
                return self._send(404, {"error": "no such sound"})
            self._send(404, {"error": "unknown path"})

        # ------------------------------------------------------------ POST
        def do_POST(self):
            url = urllib.parse.urlparse(self.path)
            q = urllib.parse.parse_qs(url.query)
            p = url.path
            try:
                if p == "/v1/pair/start":
                    doc = self._json(1024)
                    got = relay.store.start_pairing(str(doc.get("device", "")))
                    if not got:
                        return self._send(429, {"error": "too many pairing attempts; wait a few minutes"})
                    log.warning(
                        "Pairing requested by %s: run  tdeck-agents pair <code shown on the deck>",
                        self.client_address[0],
                    )
                    return self._send(200, {"pair_id": got[0], "code": got[1]})
                if p.startswith("/v1/admin/"):
                    if not self._admin():
                        return
                    doc = self._json(1024)
                    if p == "/v1/admin/pair":
                        dev = relay.store.approve(str(doc.get("code", "")).strip(), str(doc.get("name", "")))
                        return self._send(
                            200 if dev else 404, {"device": dev} if dev else {"error": "no pending deck with that code"}
                        )
                    if p == "/v1/admin/revoke":
                        ok = relay.store.revoke(str(doc.get("device", "")))
                        return self._send(200 if ok else 404, {"revoked": ok})
                    return self._send(404, {"error": "unknown path"})
                if not self._device():
                    return
                if p == "/v1/send":
                    doc = self._json()
                    agent, text = doc.get("agent"), str(doc.get("text", "")).strip()
                    if agent not in relay.agents or not text:
                        return self._send(400, {"error": "need a known agent and some text"})
                    ev = relay.store.add(agent, "user", text[:4000])
                    relay.submit(agent, text[:4000], bool(doc.get("speak", False)))
                    return self._send(200, {"seq": ev["seq"]})
                if p == "/v1/voice":
                    n = int(self.headers.get("Content-Length") or 0)
                    if n > MAX_VOICE_BYTES:
                        return self._send(413, {"error": "30 seconds at most"})
                    pcm = self.rfile.read(n)
                    if len(pcm) < 16000:
                        return self._send(400, {"error": "too short"})
                    try:
                        text = backends.transcribe(relay.cfg.stt, pcm)
                    except backends.BackendError as exc:
                        return self._send(503, {"error": str(exc)})
                    if not text:
                        return self._send(200, {"seq": None, "text": "", "agent": None})
                    want = (q.get("agent") or ["auto"])[0]
                    default = want if want in relay.agents else relay.cfg.agents[0].id
                    agent, said = route(text, relay.cfg.agents, default) if want == "auto" else (want, text)
                    if agent not in relay.agents:
                        return self._send(400, {"error": "unknown agent"})
                    ev = relay.store.add(agent, "user", said)
                    relay.submit(agent, said, (q.get("speak") or ["1"])[0] != "0")
                    return self._send(200, {"seq": ev["seq"], "text": said, "agent": agent})
                if p == "/v1/new":
                    agent = self._json(1024).get("agent")
                    if agent not in relay.agents:
                        return self._send(400, {"error": "unknown agent"})
                    relay.store.conversation(agent, fresh=True)
                    ev = relay.store.add(agent, "system", "New conversation.")
                    return self._send(200, {"seq": ev["seq"]})
            except ValueError as exc:
                return self._send(413 if "big" in str(exc) else 400, {"error": str(exc)})
            self._send(404, {"error": "unknown path"})

    return Handler


def lan_ip() -> str:
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))  # no packet is sent; this just picks the outgoing interface
        return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        s.close()


def advertise(cfg: Config):
    """mDNS: _tdeck-agents._tcp, so decks find the relay without typing an address."""
    try:
        from zeroconf import ServiceInfo, Zeroconf
    except ImportError:
        log.info("mDNS off (pip install 'tdeck-agents[mdns]' to let decks find this relay)")
        return None
    ip = lan_ip() if cfg.host in ("0.0.0.0", "") else cfg.host
    info = ServiceInfo(
        "_tdeck-agents._tcp.local.",
        f"tdeck-agents on {socket.gethostname()}._tdeck-agents._tcp.local.",
        addresses=[socket.inet_aton(ip)],
        port=cfg.port,
        properties={"version": __version__},
    )
    zc = Zeroconf()
    zc.register_service(info)
    log.info("mDNS: advertising %s:%d", ip, cfg.port)
    return zc


class _Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        # A deck that drops off Wi-Fi or reboots mid-request is normal, not a stack trace.
        exc = sys.exc_info()[1]
        if isinstance(exc, (ConnectionResetError, BrokenPipeError, TimeoutError)):
            log.debug("%s went away: %s", client_address[0], exc)
            return
        super().handle_error(request, client_address)


def serve(cfg: Config):
    relay = Relay(cfg)
    handler = make_handler(relay)
    srv = _Server((cfg.host, cfg.port), handler)
    if cfg.host not in ("0.0.0.0", "::", "", "127.0.0.1", "localhost", "::1"):
        # Bound to one LAN address: also listen on loopback so the CLI's admin commands (pair, devices,
        # revoke) can reach the relay from this machine.
        admin = _Server(("127.0.0.1", cfg.port), handler)
        threading.Thread(target=admin.serve_forever, daemon=True, name="admin-loopback").start()
    zc = advertise(cfg) if cfg.mdns else None
    log.info(
        "tdeck-agents %s on %s:%d with %d agent(s): %s",
        __version__,
        cfg.host,
        cfg.port,
        len(cfg.agents),
        ", ".join(a.name for a in cfg.agents),
    )
    try:
        srv.serve_forever()
    finally:
        if zc:
            zc.close()
